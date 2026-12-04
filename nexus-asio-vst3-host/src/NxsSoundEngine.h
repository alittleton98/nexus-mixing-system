// =================================================================================================
// NxsSoundEngine.h
// -------------------------------------------------------------------------------------------------
// The sound engine of the test host. Like the main project's NexusSoundEngine (and its predecessor,
// _project1's ReactionSoundEngine) it has two jobs:
//
//   1. It IS the VST3 host application. The class derives from Vst::IHostApplication, and the one
//      global instance (NxsSoundEngine::Get()) is the host context handed to the plugin factory and
//      to every IComponent / IEditController in initialize(). Plugins call back into it for the
//      host name and to have the host create IMessage / IAttributeList objects.
//   2. It owns the ASIO device: loads the driver by name, queries its configuration, creates the
//      double buffers for the channels the desk uses, and runs the buffer switch callback that drives
//      every channel strip.
//
// (This class was called NxsAsioHost in the first version of this project, when the SDK's
// Vst::HostApplication was used as a separate host context. It now follows the NexusSoundEngine
// pattern where the sound engine itself is the host application.)
//
// HOST APPLICATION PATTERN (identical to NexusSoundEngine / ReactionSoundEngine)
// -----------------------------------------------------------------------------
//   * class NxsSoundEngine : public Vst::IHostApplication
//   * static NxsSoundEngine globalSoundEngine;  static NxsSoundEngine* Get();
//   * getName()        -> "Nexus Mixing Desk"
//   * createInstance() -> new Vst::HostMessage for IMessage, Vst::HostAttributeList for IAttributeList
//   * DECLARE_FUNKNOWN_METHODS with queryInterface answering FUnknown / IHostApplication, and
//     addRef()/release() returning 1: the engine is a static object that plugins must never delete.
// One addition over NexusSoundEngine: queryInterface also answers Vst::IPlugInterfaceSupport (via a
// Vst::PlugInterfaceSupport member), which is what the SDK's own Vst::HostApplication does. Plugins
// use it to ask "does this host support interface X?"; without it they assume the worst.
//
// ASIO ORIGIN
// -----------
// The ASIO half is the ASIO code of NexusSoundEngine (project/src/soundengine/... NexusSoundEngine
// .h/.cpp: InitializeASIODevice, InitializeAsioStaticData, CreateAsioBuffers and the
// NexusSoundEngineCallbacks namespace), without Wwise/Python/script modules.
// Changes compared with that code (each also explained where it happens in the .cpp):
//
//   * The driver name comes from the NMSASIODEVICENAME environment variable at run time (passed in
//     by main.cpp) instead of the ASIO_DEVICE_NAME compile-time define.
//   * BOTH bufferSwitch and bufferSwitchTimeInfo are provided. The original only set the time-info
//     variant, which crashes on drivers that call the plain bufferSwitch.
//   * Buffers are created only for the channels actually used (one input + one output per channel
//     strip), not for every channel the device exposes (VB-Matrix exposes up to 512 per side).
//   * Initialization and ASIOStart() are separate steps, so the plugins can be loaded with the
//     final sample rate / buffer size in between, before any audio callback can fire.
//   * The per-channel loop calls NxsChannelStrip::ProcessAudioForChannel (input -> plugin -> output)
//     instead of memcpy(input -> output). The original also indexed input buffers with the channel
//     count instead of the channel index in OnBufferSwitch; that is fixed here.
//
// THREADING
// ---------
// Everything except OnBufferSwitch*/ProcessBlock runs on the main thread. The ASIO driver calls the
// buffer switch on its own high-priority thread. ASIO callbacks are plain C function pointers with
// no user-data argument, so they reach the engine through s_ActiveHost, which InitializeASIODevice
// points at the global instance (the same thing NexusSoundEngineCallbacks does with
// NexusSoundEngine::Get()). s_ActiveHost is null whenever no driver is loaded, so a stray callback
// after shutdown does nothing.
// =================================================================================================
#pragma once

#include "NxsCommon.h"

#include "asiosys.h"  // must come before asio.h: platform switches for the ASIO SDK
#include "asio.h"

#pragma region VST3_SDK_INCLUDES
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/vst/hosting/pluginterfacesupport.h"
#pragma endregion

#include <atomic>
#include <string>
#include <vector>

using namespace Steinberg;

class NxsChannelStrip;

// Sample rate to request if the driver reports an invalid one (same value as DEFAULT_SAMPLERATE in
// the main project).
static constexpr double NXS_DEFAULT_SAMPLERATE = 48000.0;

// Name the host reports to plugins (IHostApplication::getName), same as NexusSoundEngine.
static constexpr const char* NXS_HOST_NAME = "Nexus Mixing Desk";

// Sound engine: VST3 host application + ASIO device owner.
class NxsSoundEngine : public Vst::IHostApplication
{
public:
	NxsSoundEngine();
	// Shuts ASIO down if the program forgot to (the global instance is destroyed at process exit).
	virtual ~NxsSoundEngine();

	// The single global engine, exactly like NexusSoundEngine::globalSoundEngine / Get(). ASIO only
	// supports one loaded driver per process and the host context must outlive every plugin, so a
	// process-lifetime static object fits both requirements.
	static NxsSoundEngine globalSoundEngine;
	static NxsSoundEngine* Get() { return &NxsSoundEngine::globalSoundEngine; }

	NxsSoundEngine( const NxsSoundEngine& ) = delete;
	NxsSoundEngine& operator=( const NxsSoundEngine& ) = delete;

	// ---- VST Host Interface (Vst::IHostApplication) ---------------------------------------------
	// Host name shown by plugins ("Nexus Mixing Desk").
	tresult PLUGIN_API getName( Vst::String128 name ) override;
	// Lets a plugin ask the host to create an IMessage or IAttributeList (used for component <->
	// controller messaging). Anything else is refused.
	tresult PLUGIN_API createInstance( TUID cid, TUID _iid, void** obj ) override;

	// queryInterface / addRef / release, implemented by hand in the .cpp (not reference counted).
	DECLARE_FUNKNOWN_METHODS

	// The FUnknown* to pass as host context (IPluginFactory3::setHostContext, IPluginBase::initialize).
	FUnknown* GetHostContext() { return static_cast< Vst::IHostApplication* >( this ); }

	// ---- Driver discovery -----------------------------------------------------------------------

	// Returns the names of every ASIO driver registered on this machine (HKLM\SOFTWARE\ASIO).
	// These are the valid values for NMSASIODEVICENAME.
	static std::vector<std::string> GetInstalledDriverNames();

	// ---- Life cycle (main thread), in call order ------------------------------------------------

	// Loads the named driver, calls ASIOInit and reads the channel counts, buffer sizes, sample rate,
	// and whether ASIOOutputReady is supported. Does not create buffers or start streaming.
	bool InitializeASIODevice( const std::string& driverName );

	// Creates ASIO double buffers for channels [0, channelCount) on both the input and output side,
	// and reads their sample formats. channelCount is clamped to what the device has.
	// Returns the ASIO error code (ASE_OK on success), like NexusSoundEngine::CreateAsioBuffers.
	ASIOError CreateAsioBuffers( long channelCount );

	// The strip for channel i must be strips[i]. Must be set before Start(); the vector is not
	// copied, so the caller must keep it alive (and unchanged) until after Stop().
	void SetChannelStrips( const std::vector<NxsChannelStrip*>* strips ) { m_Strips = strips; }

	// ASIOStart(): from here on the driver calls the buffer switch.
	bool Start();

	// ASIOStop(): after this returns, no further buffer switch callbacks are made.
	bool Stop();

	// ASIODisposeBuffers() + ASIOExit() + unloads the driver. Safe to call more than once.
	void Shutdown();

	// ---- Device information (valid after InitializeASIODevice) ----------------------------------
	const ASIODriverInfo& GetDriverInfo() const { return mDriverInfo; }
	long GetInputChannelCount() const { return mInputChannels; }
	long GetOutputChannelCount() const { return mOutputChannels; }
	long GetAsioBufferSize() const { return mAsioBufferPreferredSize; }
	ASIOSampleRate GetAsioSampleRate() const { return mSampleRate; }
	long GetAsioInputLatency() const { return mInputLatency; }
	long GetAsioOutputLatency() const { return mOutputLatency; }

	// Number of channels that have buffers (== number of channel strips). Valid after CreateAsioBuffers.
	long GetActiveChannelCount() const { return mActiveChannels; }

	// Sample format and name of an active input/output channel (for start-up logging).
	ASIOSampleType GetInputSampleType( long channel ) const;
	ASIOSampleType GetOutputSampleType( long channel ) const;
	std::string GetInputChannelName( long channel ) const;
	std::string GetOutputChannelName( long channel ) const;

	// ---- Run-time statistics (read by the main thread while running) ----------------------------
	uint64_t GetBufferSwitchCount() const { return mBufferSwitchCount.load( std::memory_order_relaxed ); }
	bool WasResetRequested() const { return mResetRequested.load( std::memory_order_relaxed ); }

private:
	// ---- ASIO callbacks (static, because ASIO only accepts plain function pointers) -------------
	static void OnBufferSwitch( long doubleBufferIndex, ASIOBool directProcess );
	static ASIOTime* OnBufferSwitchTimeInfo( ASIOTime* timeInfo, long doubleBufferIndex, ASIOBool directProcess );
	static void OnSampleRateChange( ASIOSampleRate sampleRate );
	static long OnAsioMessage( long selector, long value, void* message, double* opt );

	// The actual per-block work, shared by both buffer switch variants.
	void ProcessBlock( long doubleBufferIndex );

	// Reads channel counts, buffer sizes, sample rate (same as NexusSoundEngine::InitializeAsioStaticData).
	long InitializeAsioStaticData();

	// The engine whose callbacks are currently registered with the driver (always the global instance
	// while a driver is loaded, null otherwise).
	static NxsSoundEngine* s_ActiveHost;

	// ---- VST host ---------------------------------------------------------------------------------
	// Answers IPlugInterfaceSupport queries from plugins (see the header comment). Reference counted
	// SDK object, held for the engine's whole lifetime.
	IPtr<Vst::PlugInterfaceSupport> mPlugInterfaceSupport;

	// ---- State flags ----------------------------------------------------------------------------
	bool mDriverLoaded = false;
	bool mAsioInitialized = false;
	bool mBuffersCreated = false;
	bool mStarted = false;

	// ---- ASIO driver data (same members as NexusSoundEngine, std::vector instead of 1024-entry arrays)
	ASIODriverInfo mDriverInfo {};
	ASIOCallbacks mAsioCallbacks {};
	long mInputChannels = 0;
	long mOutputChannels = 0;
	long mAsioBufferMinSize = 0;
	long mAsioBufferMaxSize = 0;
	long mAsioBufferPreferredSize = 0;
	long mAsioBufferGranularity = 0;
	ASIOSampleRate mSampleRate = 0.0;
	bool mOutputReady = false;           // driver supports the ASIOOutputReady() optimization
	long mInputLatency = 0;
	long mOutputLatency = 0;
	long mActiveChannels = 0;            // channels with buffers (inputs == outputs == this)

	// Layout (same convention as NexusSoundEngine::mBufferInfos):
	//   [0, mActiveChannels)                    -> input  channel i
	//   [mActiveChannels, 2 * mActiveChannels)  -> output channel i
	// mChannelInfos uses the same indexing.
	std::vector<ASIOBufferInfo> mBufferInfos;
	std::vector<ASIOChannelInfo> mChannelInfos;

	// The channel strips driven by the buffer switch (owned by main.cpp).
	const std::vector<NxsChannelStrip*>* m_Strips = nullptr;

	// ---- Statistics / signals written on the ASIO thread -----------------------------------------
	std::atomic<uint64_t> mBufferSwitchCount { 0 };
	std::atomic<bool> mResetRequested { false };
};
