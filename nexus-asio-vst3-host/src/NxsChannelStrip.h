// =================================================================================================
// NxsChannelStrip.h
// -------------------------------------------------------------------------------------------------
// One mono channel of the mixing desk = one instance of the channel strip VST3 plugin.
//
// ORIGIN
// ------
// This is the "skeleton" class from the main project (project/src/soundengine/public/
// NxsChannelStrip.h + private/NxsChannelStrip.cpp, where every method was a stub returning false)
// filled in for real. The method and member names of the skeleton were kept where they still make
// sense (Name, Number, StartChannelStrip, ProcessAudioForChannel, ChannelStripEffect,
// FChannelStripEffect, the IComponentHandler overrides) so the code can be folded back into the main
// project later. The plugin start-up sequence is the one from the older _project tree
// (_project/src/private/Audio/Channel.cpp and _project/src/SanityVST.cpp), completed with the steps
// those versions were missing (component state -> controller, setupProcessing, setActive,
// setProcessing, real ProcessData, parameter changes).
//
// What was deliberately LEFT OUT compared with the skeleton (to keep this host light):
//   * Bus compressor and meter plugins (only the channel strip is requested).
//   * Shared-memory ring buffers (AudioMemoryPage) - audio comes straight from the ASIO input.
//   * A VISIBLE editor window. The editor's IPlugView IS created for every instance (see CreateView);
//     it is just never shown on screen. Optionally it can be attached to a hidden window.
//
// LIFETIME / THREADING SUMMARY
// ----------------------------
//   main thread : StartChannelStrip() (includes CreateView) -> AssignSendParameters()
//                 -> SetSendValue() -> (ASIO runs) -> StopChannelStrip() (includes DestroyView)
//   IPlugView / IPlugFrame calls are UI calls and only ever happen on the main thread.
//   ASIO thread : ProcessAudioForChannel() once per channel per buffer switch.
//   The only data shared between the two threads after start-up are the send "pending" slots,
//   which are std::atomic so the hand-over is lock-free and real-time safe.
// =================================================================================================
#pragma once

#include "NxsCommon.h"

#include "asio.h" // ASIOSampleType

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

using namespace Steinberg;

// -------------------------------------------------------------------------------------------------
// The plugin under test exposes 8 sends. Everything send-related is sized from this one constant.
// -------------------------------------------------------------------------------------------------
static constexpr int NXS_MAX_SENDS = 8;

// -------------------------------------------------------------------------------------------------
// Default ARGB colour reported to the plugin through IInfoListener (ChannelStripColors::Default_Blue
// in the main project's NexusSoundEngine.h).
// -------------------------------------------------------------------------------------------------
static constexpr int64_t NXS_CHANNEL_COLOR_DEFAULT_BLUE = 0xFF29A3CC;

// -------------------------------------------------------------------------------------------------
// FChannelStripEffect - the COM-style interfaces of one loaded plugin instance.
// Same struct as the skeleton, minus the PlugProvider (this host performs PlugProvider's job itself,
// which avoids compiling the SDK's 'base' library that PlugProvider depends on).
// -------------------------------------------------------------------------------------------------
struct FChannelStripEffect
{
	// The processing half of the plugin (state, buses, activation).
	IPtr<Vst::IComponent> componentPtr;
	// Same object as componentPtr, queried for the audio processing interface.
	IPtr<Vst::IAudioProcessor> audioProcessorPtr;
	// The parameter/UI half of the plugin. May be the SAME object as the component when the plugin
	// is a "single component" effect (see bSingleComponent).
	IPtr<Vst::IEditController> editControllerPtr;
	// The editor view (IEditController::createView(kEditor)). Kept alive for the whole life of the
	// instance: some plugins only finish setting up their controller-side state (meters, linked
	// controls, parameter display) once their editor view exists. Released before the controller is
	// terminated, as the VST3 spec requires.
	IPtr<IPlugView> plugViewPtr;
	// Class info (name, vendor, class ID) from the factory, used for logging.
	VST3::Hosting::ClassInfo classInfo;
	// True when the edit controller is not a separate object but the component itself. In that case
	// the controller must not be initialize()d / terminate()d a second time.
	bool bSingleComponent = false;
	// True after controller->initialize() succeeded (so StopChannelStrip knows to terminate() it).
	bool bControllerInitialized = false;
	// True after component->initialize() succeeded.
	bool bComponentInitialized = false;
};

// -------------------------------------------------------------------------------------------------
// FSendParameter - a plugin parameter that was identified as "Send N".
// Discovered once (from the first channel's controller) and then shared by every channel, because
// all instances of the same plugin have identical parameter IDs.
// -------------------------------------------------------------------------------------------------
struct FSendParameter
{
	int sendIndex = -1;                       // 0..7  (Send 1 .. Send 8)
	Vst::ParamID paramId = Vst::kNoParamId;   // the plugin's parameter ID
	std::string title;                        // the plugin's parameter title, for logging
};

// -------------------------------------------------------------------------------------------------
// FSendSlot - per-channel, per-send hand-over cell between the main thread and the audio thread.
//
// The main thread stores the new normalized value and then sets 'pending'. The audio thread, at the
// start of the next ProcessAudioForChannel(), exchanges 'pending' back to false and, if it was set,
// adds the value to the IParameterChanges passed to IAudioProcessor::process(). The release/acquire
// ordering on 'pending' guarantees the audio thread sees the value that was stored before it.
// -------------------------------------------------------------------------------------------------
struct FSendSlot
{
	Vst::ParamID paramId = Vst::kNoParamId;
	std::atomic<double> value{ 0.0 };
	std::atomic<bool> pending{ false };
};

class NxsChannelStrip;

// =================================================================================================
// NxsPlugFrame
//
// The host side of an editor view. VST3 requires the host to call IPlugView::setFrame() with an
// IPlugFrame before attaching the view; the plugin calls IPlugFrame::resizeView() when it wants its
// editor to change size. One frame per channel strip, owned by (and pointing back to) the strip.
// Like the strip's IComponentHandler, it is not reference counted.
// =================================================================================================
class NxsPlugFrame : public IPlugFrame
{
public:
	explicit NxsPlugFrame( NxsChannelStrip& inOwner ) : owner( inOwner ) {}

	// The plugin asks for a new editor size. The host resizes its (hidden) window if there is one,
	// then confirms with IPlugView::onSize(), as the spec's resize sequence describes.
	tresult PLUGIN_API resizeView( IPlugView* view, ViewRect* newSize ) override;

	tresult PLUGIN_API queryInterface( const TUID _iid, void** obj ) override;
	uint32 PLUGIN_API addRef() override { return 1000; }
	uint32 PLUGIN_API release() override { return 1000; }

private:
	NxsChannelStrip& owner;
};

// =================================================================================================
// NxsChannelStrip
//
// Implements Vst::IComponentHandler because the VST3 spec requires the host to give every edit
// controller a component handler (the controller calls it when its own UI/automation changes a
// parameter). As in the skeleton, it is not reference counted: the strip owns its own lifetime.
// =================================================================================================
class NxsChannelStrip : public Vst::IComponentHandler
{
public:
	NxsChannelStrip() = default;
	~NxsChannelStrip();

	// A strip holds raw buffer pointers into its own vectors, so it must never be copied or moved.
	NxsChannelStrip( const NxsChannelStrip& ) = delete;
	NxsChannelStrip& operator=( const NxsChannelStrip& ) = delete;

	// ---- Identity (same fields as the skeleton) -------------------------------------------------
	std::string Name = "Track";   // shown to the plugin via IInfoListener, and in logs
	int Number = -1;              // zero-based desk channel number == ASIO channel index
	int64_t Color = NXS_CHANNEL_COLOR_DEFAULT_BLUE;

	// ---- Set-up (main thread, before ASIO is started) -------------------------------------------

	// Creates, initializes, connects and activates one plugin instance for mono processing.
	//   factory      : the loaded module's factory (shared by all strips)
	//   classInfo    : which class in the module to instantiate (the "Audio Module Class")
	//   hostContext  : the IHostApplication handed to IPluginBase::initialize()
	//   sampleRate   : the ASIO device's sample rate
	//   maxBlockSize : the ASIO buffer size (every process() call will use exactly this many frames)
	// Returns false (after logging why) if any mandatory step fails; the strip then runs as a plain
	// pass-through so one misbehaving instance can't silence the whole desk.
	bool StartChannelStrip( const VST3::Hosting::PluginFactory& factory,
							const VST3::Hosting::ClassInfo& classInfo,
							FUnknown* hostContext,
							double sampleRate,
							int32 maxBlockSize );

	// Deactivates and releases the plugin instance (destroying its view first). Must be called after
	// ASIO has been stopped.
	void StopChannelStrip();

	// ---- Editor view (main thread) --------------------------------------------------------------
	// The skeleton's CreateView(), implemented. Called by StartChannelStrip() once the plugin is
	// active, but public so it can be retried. Creates the IPlugView with
	// IEditController::createView(ViewType::kEditor), checks the plugin supports HWND views, and
	// gives the view its IPlugFrame. No visible window is created.
	//
	// If bAttachViewToHiddenWindow is true, the view is additionally attach()ed to a never-shown
	// Win32 window (the same trick as _project's SanityVST.cpp), for plugins that only fully
	// initialize their editor on IPlugView::attached(). Off by default (NMSATTACHVIEW=1 turns it on).
	// Returns true if the view exists afterwards.
	bool CreateView();

	// removed() (if attached) -> setFrame(nullptr) -> release the view -> destroy the hidden window.
	void DestroyView();

	// True when this strip holds an IPlugView / when that view is attached to the hidden window.
	bool HasView() const { return static_cast< bool >( ChannelStripEffect.plugViewPtr ); }
	bool IsViewAttached() const { return bViewAttached; }

	// Option read by CreateView(); set before StartChannelStrip(). See CreateView().
	bool bAttachViewToHiddenWindow = false;

	// True when the plugin is running and process() is being called for this strip.
	bool IsActive() const { return bActive; }

	// ---- Parameters / sends (main thread) -------------------------------------------------------

	// Prints every parameter of this strip's plugin (ID, title, units, flags, default value).
	// Use it (via --list-params) to find out what the plugin calls its send parameters.
	void DumpParameters() const;

	// Searches this strip's edit controller for parameters that look like "Send 1".."Send 8".
	//   titlePattern     : ECMAScript regex, matched case-insensitively against each parameter title.
	//                      Capture group 1 must be the send number (1..8).
	//   excludePattern   : titles that match the pattern but ALSO match this are skipped
	//                      (e.g. "Send 1 Pan", "Send 1 Mute", "Send 1 Pre").
	//   explicitParamIds : if non-empty, these IDs are used as Send 1..N directly and the two regexes
	//                      are ignored. This is the escape hatch for plugins with unusual titles.
	// Returns the sends found, sorted by send index. At most one parameter per send index.
	std::vector<FSendParameter> DiscoverSendParameters( const std::string& titlePattern,
														const std::string& excludePattern,
														const std::vector<Vst::ParamID>& explicitParamIds ) const;

	// Tells the strip which parameter IDs are its sends (normally the result of
	// DiscoverSendParameters() on the first strip, shared with all strips).
	void AssignSendParameters( const std::vector<FSendParameter>& sends );

	// Sets the "Send value" of one send (0-based index) to a normalized value in [0, 1]:
	//   1. IEditController::setParamNormalized()  -> the controller (and its UI) shows the value.
	//   2. queues the value for the audio processor -> applied at the start of the next process().
	// Both halves are required by the VST3 model: the controller and processor are separate objects
	// and the host is responsible for keeping them in sync. Returns false if the send isn't mapped.
	bool SetSendValue( int sendIndex, double normalizedValue );

	// Reads back what the edit controller currently reports for a send (for verification logs).
	double GetSendValueFromController( int sendIndex ) const;

	// Returns the controller's display string for a send value, e.g. "-6.0 dB" (for logs).
	std::string GetSendDisplayString( int sendIndex ) const;

	// ---- Audio (ASIO thread) --------------------------------------------------------------------

	// Runs one ASIO block through the plugin:
	//   ASIO input buffer --(convert to float)--> plugin input --process()--> plugin output
	//   --(convert back to native format)--> ASIO output buffer
	// When the plugin is not active (or fails), the input is copied to the output unchanged.
	// Real-time safe: no allocation, no locks, no logging.
	void ProcessAudioForChannel( const void* asioInput, ASIOSampleType inputType,
								 void* asioOutput, ASIOSampleType outputType,
								 long frames );

	// Number of process() calls that returned an error (read by the main thread for reporting).
	uint64_t GetProcessErrorCount() const { return processErrorCount.load( std::memory_order_relaxed ); }

	// ---- Vst::IComponentHandler (called by the plugin's controller) -----------------------------
	// The skeleton returned kNotImplemented from all of these. A headless test host has no automation
	// lanes or undo, so begin/end are simply acknowledged. performEdit, however, means "the plugin
	// changed a parameter by itself" and the host must forward it to the processor; this host does
	// that for send parameters, and acknowledges the rest.
	tresult PLUGIN_API beginEdit( Vst::ParamID id ) override;
	tresult PLUGIN_API performEdit( Vst::ParamID id, Vst::ParamValue valueNormalized ) override;
	tresult PLUGIN_API endEdit( Vst::ParamID id ) override;
	tresult PLUGIN_API restartComponent( int32 flags ) override;

	// FUnknown: answer for IComponentHandler / FUnknown so the plugin can query us properly.
	tresult PLUGIN_API queryInterface( const TUID _iid, void** obj ) override;
	// Not reference counted (same as the skeleton): a plugin calling release() must not destroy a
	// strip that the host owns. Returning a large constant makes that explicit.
	uint32 PLUGIN_API addRef() override { return 1000; }
	uint32 PLUGIN_API release() override { return 1000; }

	// The loaded plugin's interfaces (public, like in the skeleton, so tests can poke at them).
	FChannelStripEffect ChannelStripEffect;

private:
	// ---- Set-up helpers (each one is one documented step of the VST3 host call sequence) --------
	bool CreateComponentAndController( const VST3::Hosting::PluginFactory& factory, FUnknown* hostContext );
	void ConnectComponentAndController();
	void DisconnectComponentAndController();
	void SyncControllerWithComponentState();
	bool ConfigureMonoBuses();
	void SendChannelContextInfo();
	bool PrepareProcessBuffers( int32 maxBlockSize );

	// Index of a send slot by parameter ID, or -1.
	int FindSendSlotByParamId( Vst::ParamID id ) const;

	// Copies input to output unchanged (used when the plugin is inactive or failed).
	static void PassThrough( const void* asioInput, ASIOSampleType inputType,
							 void* asioOutput, ASIOSampleType outputType, long frames,
							 float* scratch );

	// ---- Editor view state ----------------------------------------------------------------------
	friend class NxsPlugFrame;          // resizeView() resizes hiddenViewWindow
	NxsPlugFrame plugFrame{ *this };   // the IPlugFrame given to the view
	void* hiddenViewWindow = nullptr;   // HWND (kept as void* so this header needs no <windows.h>)
	bool bViewAttached = false;         // IPlugView::attached() succeeded (needs removed())

	// ---- State ----------------------------------------------------------------------------------
	bool bActive = false;            // setActive(true)+setProcessing(true) succeeded
	bool bProcessingStarted = false; // setProcessing(true) succeeded (needs setProcessing(false))
	bool bComponentActive = false;   // setActive(true) succeeded (needs setActive(false))
	bool bConnected = false;         // IConnectionPoints were connected

	// Kept so DisconnectComponentAndController() can undo exactly what was connected.
	IPtr<Vst::IConnectionPoint> componentConnection;
	IPtr<Vst::IConnectionPoint> controllerConnection;

	// ---- Audio buffers --------------------------------------------------------------------------
	// One entry per bus of the plugin (index 0 = main bus). Each bus has N channel buffers of
	// maxBlockSize floats. Non-main buses (e.g. a side-chain input) get silent buffers so the plugin
	// never sees a null pointer, even though they are deactivated.
	std::vector<std::vector<std::vector<float>>> inputStorage;   // [bus][channel][sample]
	std::vector<std::vector<std::vector<float>>> outputStorage;  // [bus][channel][sample]
	std::vector<std::vector<Vst::Sample32*>> inputChannelPointers;  // [bus][channel] -> storage
	std::vector<std::vector<Vst::Sample32*>> outputChannelPointers; // [bus][channel] -> storage
	std::vector<Vst::AudioBusBuffers> inputBuses;   // handed to ProcessData::inputs
	std::vector<Vst::AudioBusBuffers> outputBuses;  // handed to ProcessData::outputs
	std::vector<float> passThroughScratch;          // float scratch for format-changing pass-through
	int32 maxFrames = 0;

	// ---- Process call data ----------------------------------------------------------------------
	Vst::ProcessData processData{};            // reused every block
	Vst::ProcessContext processContext{};      // transport info given to the plugin
	Vst::ParameterChanges inputParameterChanges;  // host -> plugin parameter changes per block
	Vst::ParameterChanges outputParameterChanges; // plugin -> host (provided, read but ignored)

	// ---- Sends ----------------------------------------------------------------------------------
	std::array<FSendSlot, NXS_MAX_SENDS> sendSlots;
	std::vector<FSendParameter> sendParameters;

	// ---- Diagnostics ----------------------------------------------------------------------------
	std::atomic<uint64_t> processErrorCount{ 0 };
};
