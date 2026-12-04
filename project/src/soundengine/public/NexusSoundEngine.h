#pragma once
#pragma region WWISE_INCLUDES
#include "AK/SoundEngine/Common/AkSoundEngine.h"
#include "AK/SoundEngine/Common/AkMemoryMgr.h"
#include "AK/SoundEngine/Common/AkMemoryMgrModule.h"
#include "AK/SoundEngine/Common/IAkStreamMgr.h"
#include "AK/SoundEngine/Common/AkStreamMgrModule.h"
#include "AK/Comm/AkCommunication.h"
#include "AK/IBytes.h"
#include "AK/SoundEngine/Common/AkQueryParameters.h"
#include "AK/SpatialAudio/Common/AkSpatialAudio.h"
#include "AK/Tools/Common/AkMonitorError.h"
#if WIN32
#include "SoundEngine/Win32/AkDefaultIOHookDeferred.h"
#else
#include "SoundEngine/POSIX/AkDefaultIOHookDeferred.h"
#endif
#pragma endregion

#pragma region VST3_SDK_INCLUDES
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "pluginterfaces/vst/vsttypes.h"
#pragma endregion

#include "common.h"

#if NEXUS_WITH_ASIO
#pragma region ASIO_INCLUDES
#include "asio.h"
#include "asiosys.h"
#include "asiodrivers.h"
#pragma endregion
#endif // NEXUS_WITH_ASIO

#include "RtMidi.h"

#include <atomic>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "common/public/NexusCommon.h"
#include "NxsChannelStrip.h"
#include "common.h"

#ifndef NEXUSSOUNDENGINE_API
#ifdef NEXUS_SOUNDENGINE_STATIC
#define NEXUSSOUNDENGINE_API
#elif defined(NEXUS_SOUNDENGINE_EXPORT)
#define NEXUSSOUNDENGINE_API __declspec(dllexport)
#else
#define NEXUSSOUNDENGINE_API __declspec(dllimport)
#endif
#endif

using namespace Steinberg;

#if NEXUS_WITH_ASIO
namespace NexusSoundEngineCallbacks
{
	void OnSampleRateChange( ASIOSampleRate SampleRate );
	size_t GetBytesPerSample( ASIOSampleType sampleType );
	ASIOTime* OnBufferSwitchTimeInfo( ASIOTime* Parameters, long DoubleBufferIndex, ASIOBool DirectProcess );
	void OnBufferSwitch( long doubleBufferIndex, ASIOBool directProcess );
	long OnAsioMessage( long Selector, long Value, void* Message, double* opt );
}
#endif // NEXUS_WITH_ASIO

#define MAX_INPUT_CHANNELS 512
#define MAX_OUTPUT_CHANNELS 512
#define MAX_MIX_GRAPH_PATH_LENGTH (MAX_INPUT_CHANNELS * MAX_INPUT_CHANNELS)
#define DEFAULT_SAMPLERATE 48000
#define ASIO_DEVICE_DEFAULT_CHANNELS 512
// Game object used when a call is not bound to a specific emitter (matches DUMMY_GAMEOBJ in the Wwise UE plugin)
#define NXS_WWISE_GLOBAL_GAMEOBJECT ((AkGameObjectID)0x2)
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif


// Owns the Wwise low-level IO hook (defined in NxsWwiseSoundEngine.cpp so the SDK sample headers stay private)
struct NxsWwiseIOHook;

// Sound Engine class that serves as the host for the VST3 plugins, controller for the ASIO device, and Wwise Sound Engine API
class NEXUSSOUNDENGINE_API NexusSoundEngine : public Vst::IHostApplication, public NexusScriptModule
{
public:
	NexusSoundEngine();
	// Stops the Wwise update thread if the engine was never shut down (a joinable std::thread would terminate the process)
	~NexusSoundEngine();
	static NexusSoundEngine globalSoundEngine;
	static NexusSoundEngine* Get() { return &NexusSoundEngine::globalSoundEngine; };

public:
	// Initialize engine and subsystems. Returns true if successful, false if failed
	bool InitializeSoundEngine();
	bool ShutdownSoundEngine();

	// Initialize the script module. Returns true if successful, false if failed
	bool InitializeScriptModule() override;
	bool ShutdownScriptModule() override;

	// Initialize the Wwise Sound Engine. Returns true if successful, false if failed
	bool InitializeInteractiveSoundEngine();
	bool ShutdownInteractiveSoundEngine();

	// VST Host Interface
	tresult PLUGIN_API getName( Vst::String128 name ) override;
	tresult PLUGIN_API createInstance( TUID cid, TUID _iid, void** obj ) override;

	DECLARE_FUNKNOWN_METHODS

	// Audio Signal 
	// Always declared. Without ASIO support (non-Windows) it logs and returns false
	bool InitializeASIODevice();
	// Load the plugins but don't initialize them yet
	bool LoadSignalChainPlugins();
	// Setup the appropriate signal chain based on the loaded plugins
	bool SetupSignalChain();
	// Setups the necessary data structures to process the signal chain. Returns true if successful, false if the signal chain fails the sanity check on the buffer size.
	bool LoadMixGraph();
	// Run the signal processing through the signal paths
	void ProcessMixGraph( void* InputBuffer, void* OutputBuffer );
#if NEXUS_WITH_ASIO
	long InitializeAsioStaticData();
	ASIOError CreateAsioBuffers();
	long GetAsioBufferSize() { return mAsioBufferPreferredSize; };
	ASIOSampleRate GetAsioSampleRate() { return mSampleRate; };
	long GetAsioInputLatency() { return mInputLatency; };
	long GetAsioOutputLatency() { return mOutputLatency; };
#endif // NEXUS_WITH_ASIO

	// Sound Engine Jobs and Timekeeping
public:
	void ProcessListenerUpdates();				// Process any jobs that update listener positions and orientations	
	void ProcessMotionJobs();					// Process any jobs that have emitters that are still in motion
	void ProcessAutomationJobs();				// Process any jobs that set values on the signal chain (VST3 parameters)
	void ProcessGameParameterUpdates();			// Process any jobs that update game parameters (RTPCs, Switches, etc.)
	void IngestTransportInformation();			// Ingest any information needed to Update the transort
	void ProcessCurrentFrameJobs();				// Process any jobs that are related to the current frame (e.g. Anything that should be done at a specific time. Margin of error is the frame delta)
	void ProcessAsynchronousJobs();				// Process any jobs that are asynchronous and can be done at any time (e.g. loading banks, etc.). This is never called on the main thread

// API Controls
public:
	// Default behavior is a stero channel strip added at the end
	bool AddChannelToDesk( std::string TrackName = "", int ChannelCount = 2, int Index = -1 );
	bool AddGroupToDesk( std::string GroupName = "", int ChannelCount = 2, int Index = -1 );
	bool RemoveChannelFromDesk( int Index );
	bool SetupMasteringBus( int ChannelCount = 2 );

	// ---------------------------------------------------------------------------------------------
	// Wwise runtime API. Mirrors the runtime surface of FAkAudioDevice in the Wwise Unreal plugin,
	// with Unreal objects (AActor / UAkComponent / UAkAudioEvent...) replaced by Wwise IDs and names.
	// Functions that are void in the plugin return bool here (true = the call reached the sound engine).
	// ---------------------------------------------------------------------------------------------
public:

	// Lifecycle (FAkAudioDevice::Init / EnsureInitialized / Update / Teardown)
	bool IsInteractiveSoundEngineInitialized() const { return m_bWwiseInitialized; }
	// Sets the SoundBank base path and loads Init.bnk. Call after InitializeInteractiveSoundEngine
	bool SetupWwiseSoundEngine( const std::string& SoundBankBasePath, const std::string& Language = "English(US)" );
	// Submits queued commands to the sound engine. Called by the update thread; safe to call manually
	bool UpdateInteractiveSoundEngine( float DeltaTime );
	bool Suspend( bool bRenderAnyway = false );
	bool WakeupFromSuspend();
	bool SetLocalOutput();
	bool SetBasePath( const std::string& BasePath );
	std::string GetBasePath() const { return m_WwiseBasePath; }

	// SoundBanks and media
	AKRESULT LoadBank( const std::string& BankName, AkBankID& OutBankID );
	AKRESULT LoadBank( const std::string& BankName, AkBankCallbackFunc BankCallback, void* Cookie, AkBankID& OutBankID );
	AKRESULT LoadBankFromMemory( const void* MemoryPtr, AkUInt32 MemorySize, AkBankID& OutBankID, AkBankType& OutBankType );
	AKRESULT UnloadBank( const std::string& BankName );
	AKRESULT UnloadBank( const std::string& BankName, AkBankCallbackFunc BankCallback, void* Cookie );
	AKRESULT UnloadBankFromMemory( AkBankID BankID, const void* MemoryPtr );
	AKRESULT UnloadBankFromMemoryAsync( AkBankID BankID, const void* MemoryPtr, AkBankCallbackFunc BankCallback, void* Cookie, AkUInt32 BankType );
	bool ClearSoundBanksAndMedia();
	AKRESULT SetMedia( AkSourceSettings* SourceSettings, AkUInt32 NumSourceSettings );
	AKRESULT TryUnsetMedia( AkSourceSettings* SourceSettings, AkUInt32 NumSourceSettings, AKRESULT* OutUnsetResults = nullptr );
	static AkUInt32 GetShortIDFromString( const std::string& InString );

	// Localization
	std::string GetCurrentAudioCulture() const;
	std::string GetDefaultLanguage() const;
	bool SetCurrentAudioCulture( const std::string& WwiseLanguage );

	// Events
	AkPlayingID PostEvent( const std::string& EventName, AkGameObjectID GameObjectID = NXS_WWISE_GLOBAL_GAMEOBJECT, AkUInt32 CallbackMask = 0, AkCallbackFunc Callback = nullptr, void* Cookie = nullptr );
	AkPlayingID PostEvent( AkUniqueID EventID, AkGameObjectID GameObjectID = NXS_WWISE_GLOBAL_GAMEOBJECT, AkUInt32 CallbackMask = 0, AkCallbackFunc Callback = nullptr, void* Cookie = nullptr );
	// Posts on a transient game object placed at the location. The object is unregistered when the event ends
	AkPlayingID PostEventAtLocation( const std::string& EventName, const AkSoundPosition& Position, AkUInt32 CallbackMask = 0, AkCallbackFunc Callback = nullptr, void* Cookie = nullptr );
	AkPlayingID PostEventAtLocation( AkUniqueID EventID, const AkSoundPosition& Position, AkUInt32 CallbackMask = 0, AkCallbackFunc Callback = nullptr, void* Cookie = nullptr );
	AKRESULT ExecuteActionOnEvent( AkUniqueID EventID, AK::SoundEngine::AkActionOnEventType ActionType, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT,
								   AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear, AkPlayingID PlayingID = AK_INVALID_PLAYING_ID );
	bool ExecuteActionOnPlayingID( AK::SoundEngine::AkActionOnEventType ActionType, AkPlayingID PlayingID, AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear );
	AKRESULT SeekOnEvent( const std::string& EventName, AkGameObjectID GameObjectID, AkReal32 Percent, bool bSeekToNearestMarker = false, AkPlayingID PlayingID = AK_INVALID_PLAYING_ID );
	AKRESULT SeekOnEvent( AkUniqueID EventID, AkGameObjectID GameObjectID, AkReal32 Percent, bool bSeekToNearestMarker = false, AkPlayingID PlayingID = AK_INVALID_PLAYING_ID );
	bool CancelEventCallbackCookie( void* Cookie );
	bool CancelEventCallback( AkPlayingID PlayingID );
	bool IsPlayingIDActive( AkUniqueID EventID, AkPlayingID PlayingID );
	bool IsEventIDActive( AkUniqueID EventID );
	bool StopEventID( AkUniqueID EventID );

	// Playback control
	bool StopAllSounds();
	bool StopGameObject( AkGameObjectID GameObjectID );
	bool StopPlayingID( AkPlayingID PlayingID, AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear );
	bool PausePlayingID( AkPlayingID PlayingID, AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear );
	bool ResumePlayingID( AkPlayingID PlayingID, AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear );
	bool PauseGameObject( AkGameObjectID GameObjectID, AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear );
	bool ResumeGameObject( AkGameObjectID GameObjectID, AkTimeMs TransitionDuration = 0, AkCurveInterpolation FadeCurve = AkCurveInterpolation_Linear );

	// Game parameters, states, switches and triggers
	AKRESULT SetRTPCValue( const std::string& RtpcName, AkRtpcValue Value, AkInt32 InterpolationTimeMs = 0, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT );
	AKRESULT SetRTPCValue( AkRtpcID RtpcID, AkRtpcValue Value, AkInt32 InterpolationTimeMs = 0, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT );
	AKRESULT SetRTPCValueByPlayingID( AkRtpcID RtpcID, AkRtpcValue Value, AkPlayingID PlayingID, AkInt32 InterpolationTimeMs = 0 );
	AKRESULT GetRTPCValue( const std::string& RtpcName, AkGameObjectID GameObjectID, AkPlayingID PlayingID, AkRtpcValue& OutValue, AK::SoundEngine::Query::RTPCValue_type& InOutValueType );
	AKRESULT GetRTPCValue( AkRtpcID RtpcID, AkGameObjectID GameObjectID, AkPlayingID PlayingID, AkRtpcValue& OutValue, AK::SoundEngine::Query::RTPCValue_type& InOutValueType );
	AKRESULT ResetRTPCValue( const std::string& RtpcName, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT, AkInt32 InterpolationTimeMs = 0 );
	AKRESULT ResetRTPCValue( AkRtpcID RtpcID, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT, AkInt32 InterpolationTimeMs = 0 );
	AKRESULT SetState( const std::string& StateGroup, const std::string& State );
	AKRESULT SetState( AkStateGroupID StateGroup, AkStateID State );
	AKRESULT SetSwitch( const std::string& SwitchGroup, const std::string& SwitchState, AkGameObjectID GameObjectID );
	AKRESULT SetSwitch( AkSwitchGroupID SwitchGroup, AkSwitchStateID SwitchState, AkGameObjectID GameObjectID );
	AKRESULT PostTrigger( const std::string& Trigger, AkGameObjectID GameObjectID );
	AKRESULT PostTrigger( AkTriggerID TriggerID, AkGameObjectID GameObjectID );

	// Game objects and listeners (FAkAudioDevice::RegisterComponent / SetPosition / SetListeners...)
	AKRESULT RegisterGameObject( AkGameObjectID GameObjectID, const std::string& Name = "" );
	AKRESULT UnregisterGameObject( AkGameObjectID GameObjectID );
	AKRESULT SetGameObjectPosition( AkGameObjectID GameObjectID, const AkSoundPosition& Position );
	AKRESULT SetGameObjectPosition( AkGameObjectID GameObjectID, AkReal64 X, AkReal64 Y, AkReal64 Z,
									AkReal32 FrontX = 0.f, AkReal32 FrontY = 0.f, AkReal32 FrontZ = 1.f,
									AkReal32 TopX = 0.f, AkReal32 TopY = 1.f, AkReal32 TopZ = 0.f );
	AKRESULT SetListenerPosition( AkGameObjectID ListenerID, const AkSoundPosition& Position );
	AKRESULT SetMultiplePositions( AkGameObjectID GameObjectID, const std::vector<AkSoundPosition>& Positions,
								   AK::SoundEngine::MultiPositionType MultiPositionType = AK::SoundEngine::MultiPositionType_MultiDirections );
	AKRESULT SetMultiplePositions( AkGameObjectID GameObjectID, const std::vector<AkChannelEmitter>& Emitters, AK::SoundEngine::MultiPositionType MultiPositionType = AK::SoundEngine::MultiPositionType_MultiDirections );
	AKRESULT SetListeners( AkGameObjectID EmitterID, const std::vector<AkGameObjectID>& Listeners );
	AKRESULT AddDefaultListener( AkGameObjectID ListenerID );
	AKRESULT RemoveDefaultListener( AkGameObjectID ListenerID );
	bool SetSpatialAudioListener( AkGameObjectID ListenerID );
	AKRESULT SetAuxSends( AkGameObjectID GameObjectID, const std::vector<AkAuxSendValue>& AuxSendValues );
	AKRESULT SetDistanceProbe( AkGameObjectID ListenerID, AkGameObjectID DistanceProbeID );
	AKRESULT SetAttenuationScalingFactor( AkGameObjectID GameObjectID, AkReal32 ScalingFactor );
	AKRESULT SetGameObjectRadius( AkGameObjectID GameObjectID, AkReal32 OuterRadius, AkReal32 InnerRadius );
	AKRESULT SetGameObjectOutputBusVolume( AkGameObjectID EmitterID, AkGameObjectID ListenerID, AkReal32 ControlValue );
	AKRESULT SetObjectObstructionAndOcclusion( AkGameObjectID EmitterID, AkGameObjectID ListenerID, AkReal32 Obstruction, AkReal32 Occlusion );
	AKRESULT SetMultipleObstructionAndOcclusion( AkGameObjectID EmitterID, AkGameObjectID ListenerID, AkObstructionOcclusionValues* Values, AkUInt32 NumValues );

	// Spatial Audio environment (geometry, rooms, portals, image sources)
	AKRESULT SetGeometry( AkGeometrySetID GeometrySetID, const AkGeometryParams& Params );
	AKRESULT SetGeometryInstance( AkGeometryInstanceID GeometryInstanceID, const AkGeometryInstanceParams& Params );
	AKRESULT RemoveGeometrySet( AkGeometrySetID GeometrySetID );
	AKRESULT RemoveGeometryInstance( AkGeometryInstanceID GeometryInstanceID );
	AKRESULT AddRoom( AkRoomID RoomID, const AkRoomParams& RoomParams, const std::string& RoomName = "" );
	AKRESULT UpdateRoom( AkRoomID RoomID, const AkRoomParams& RoomParams, const std::string& RoomName = "" );
	AKRESULT RemoveRoom( AkRoomID RoomID );
	AKRESULT SetInSpatialAudioRoom( AkGameObjectID GameObjectID, AkRoomID RoomID );
	AKRESULT SetSpatialAudioPortal( AkPortalID PortalID, const AkPortalParams& PortalParams, const std::string& PortalName = "" );
	AKRESULT RemoveSpatialAudioPortal( AkPortalID PortalID );
	AKRESULT SetPortalObstructionAndOcclusion( AkPortalID PortalID, AkReal32 Obstruction, AkReal32 Occlusion );
	AKRESULT SetGameObjectToPortalObstruction( AkGameObjectID GameObjectID, AkPortalID PortalID, AkReal32 Obstruction );
	AKRESULT SetPortalToPortalObstruction( AkPortalID PortalID0, AkPortalID PortalID1, AkReal32 Obstruction );
	AKRESULT SetImageSource( AkImageSourceID ImageSourceID, const AkImageSourceSettings& ImageSourceInfo, const std::string& Name,
							 AkUniqueID AuxBusID = AK_INVALID_AUX_ID, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT );
	AKRESULT RemoveImageSource( AkImageSourceID ImageSourceID, AkUniqueID AuxBusID = AK_INVALID_AUX_ID, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT );
	AKRESULT ClearImageSources( AkUniqueID AuxBusID = AK_INVALID_AUX_ID, AkGameObjectID GameObjectID = AK_INVALID_GAME_OBJECT );
	AKRESULT SetEarlyReflectionsAuxBus( AkGameObjectID GameObjectID, AkAuxBusID AuxBusID );
	AKRESULT SetEarlyReflectionsVolume( AkGameObjectID GameObjectID, AkReal32 SendVolume );
	AKRESULT SetReflectionsOrder( AkUInt32 Order, bool bRefreshPaths );

	// Output, busses and effects
	AKRESULT SetBusConfig( const std::string& BusName, AkChannelConfig Config );
	AKRESULT SetPanningRule( AkPanningRule PanningRule, AkOutputDeviceID OutputID = 0 );
	AkOutputDeviceID GetOutputID( const std::string& ShareSet, AkUInt32 DeviceID = 0 );
	AKRESULT ReplaceMainOutput( const AkOutputSettings& MainOutputSettings );
	AKRESULT GetSpeakerAngles( std::vector<AkReal32>& OutSpeakerAngles, AkReal32& OutHeightAngle, AkOutputDeviceID OutputID = 0 );
	AKRESULT SetSpeakerAngles( const std::vector<AkReal32>& SpeakerAngles, AkReal32 HeightAngle, AkOutputDeviceID OutputID = 0 );
	AKRESULT SetOutputDeviceEffect( AkOutputDeviceID DeviceID, AkUInt32 FXIndex, AkUniqueID FXShareSetID );
	AKRESULT SetBusEffect( const std::string& BusName, AkUInt32 FXIndex, AkUniqueID FXShareSetID );
	AKRESULT SetBusEffect( AkUniqueID BusID, AkUInt32 FXIndex, AkUniqueID FXShareSetID );
	AKRESULT SetActorMixerEffect( AkUniqueID AudioNodeID, AkUInt32 FXIndex, AkUniqueID FXShareSetID );
	AkUInt32 GetSampleRate();
	AKRESULT SetOfflineRendering( bool bEnable );
	AKRESULT SetOfflineRenderingFrameTime( AkReal32 FrameTimeInSeconds );

	// Callbacks
	AKRESULT RegisterGlobalCallback( AkGlobalCallbackFunc Callback, AkUInt32 Location, void* Cookie = nullptr );
	AKRESULT UnregisterGlobalCallback( AkGlobalCallbackFunc Callback, AkUInt32 Location );
	AKRESULT RegisterOutputDeviceMeteringCallback( AkOutputDeviceID OutputID, AkOutputDeviceMeteringCallbackFunc Callback, AkMeteringFlags MeteringFlags, void* Cookie );
	AKRESULT UnregisterOutputDeviceMeteringCallback( AkOutputDeviceID OutputID );
	AKRESULT RegisterCaptureCallback( AkCaptureCallbackFunc Callback, AkOutputDeviceID OutputID = AK_INVALID_OUTPUT_DEVICE_ID, void* Cookie = nullptr );
	AKRESULT UnregisterCaptureCallback( AkCaptureCallbackFunc Callback, AkOutputDeviceID OutputID = AK_INVALID_OUTPUT_DEVICE_ID, void* Cookie = nullptr );

	// Capture, profiling, plug-ins and comms
	bool StartOutputCapture( const std::string& Filename );
	bool AddOutputCaptureMarker( const std::string& MarkerText );
	bool StopOutputCapture();
	bool StartProfilerCapture( const std::string& Filename );
	bool StopProfilerCapture();
	AKRESULT RegisterPluginDLL( const std::string& DllName, const std::string& DllPath = "" );
	// Posts a message to the Wwise profiler / local output (AK::Monitor::PostString)
	bool SendSoundEngineMessage( const std::string& Message, AK::Monitor::ErrorLevel Level = AK::Monitor::ErrorLevel_Message );

public:
	bool bAsioDeviceInitialized = false;
	bool bSignalChainInitialized = false;

#if NEXUS_WITH_ASIO
	// ASIO - Primary hardware I/O
	ASIODriverInfo mDriverInfo;
	ASIOCallbacks mAsioCallbacks;
	AsioDrivers* mAsioDriver = 0;
	long mInputChannels = 0;
	long mOutputChannels = 0;
	// ASIOGetBufferSize()
	long mAsioBufferMinSize = 0;
	long mAsioBufferMaxSize = 0;
	long mAsioBufferPreferredSize = 0;
	long mAsioBufferGranularity = 0;
	// ASIOGetSampleRate()
	ASIOSampleRate mSampleRate;
	// ASIOOutputReady()
	bool mOutputReady = false;
	// ASIOGetLatencies ()
	long mInputLatency = 0;
	long mOutputLatency = 0;
	// ASIOCreateBuffers ()
	long mInputBuffers = 0;	// becomes number of actual created input buffers
	long mOutputBuffers = 0;	// becomes number of actual created output buffers
	ASIOBufferInfo mBufferInfos[ MAX_INPUT_CHANNELS + MAX_OUTPUT_CHANNELS ]; // buffer info's
	// ASIOGetChannelInfo()
	ASIOChannelInfo mChannelInfos[ MAX_INPUT_CHANNELS + MAX_OUTPUT_CHANNELS ]; // channel info's
	// The above two arrays share the same indexing, as the data in them are linked together
	// Information from ASIOGetSamplePosition()
	// data is converted to double floats for easier use, however 64 bit integer can be used, too
	double nanoSeconds = 0;
	double samples = 0;
	double tcSamples = 0;	// time code samples

	// bufferSwitchTimeInfo()
	ASIOTime tInfo;			// time info state
	unsigned long sysRefTime = 0;      // system reference time, when bufferSwitch() was called
#endif // NEXUS_WITH_ASIO



	// Signal Chain - intermediate signal processing
	VST3::Hosting::Module::Ptr vstModule_ChannelStrip;
	VST3::Hosting::Module::Ptr vstModule_Mastering;
	VST3::Hosting::Module::Ptr vstModule_Meter;
	std::string ChannelStripVSTPath = "";
	std::string MasteringVSTPath = "";
	std::string MeterVSTPath = "";

	Vst::HostApplication context;
	std::vector<NxsChannelStrip*> Channels;
	NxsChannelStrip* MasteringBus = nullptr;

private:
	// Wwise runtime state (mirrors the bookkeeping FAkAudioDevice keeps)
	struct NxsEventCallbackPackage;
	static void OnWwiseEventCallback( AkCallbackType in_eType, AkCallbackInfo* in_pCallbackInfo );
	AkPlayingID PostEventInternal( AkUniqueID EventID, const char* EventName, AkGameObjectID GameObjectID, AkUInt32 CallbackMask,
								   AkCallbackFunc Callback, void* Cookie, bool bUnregisterGameObjectOnEnd );
	bool AddPlayingID( AkUniqueID EventID, AkPlayingID PlayingID );
	bool RemovePlayingID( AkUniqueID EventID, AkPlayingID PlayingID );

	NxsWwiseIOHook* m_pWwiseIOHook = nullptr;
	std::atomic<bool> m_bWwiseInitialized = false;
	bool m_bWwiseSuspended = false;
	std::string m_WwiseBasePath = "";

	std::mutex m_WwiseEventMutex;
	std::unordered_map<AkUniqueID, std::unordered_set<AkPlayingID>> m_EventToPlayingIDMap;
	std::unordered_map<AkPlayingID, NxsEventCallbackPackage*> m_PlayingIDToCallbackPackage;

	std::mutex m_WwiseListenerMutex;
	std::unordered_set<AkGameObjectID> m_DefaultListeners;
	AkGameObjectID m_SpatialAudioListener = AK_INVALID_GAME_OBJECT;
	std::unordered_set<AkGameObjectID> m_RegisteredGameObjects;
	std::atomic<AkGameObjectID> m_NextTransientGameObjectID = ( AkGameObjectID )0x100000000ULL;

	// Threads
	std::thread m_WwiseUpdateThread;
	std::map<std::atomic<bool>, std::thread*> m_SoundEngineAsyncThreads;
	//m_SoundEngineTransportThread = ;
	std::atomic<bool> m_bWwiseUpdateThreadRunning = false;
	std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> m_LastFrameStartTime;

	std::vector<NxsChannelStrip*> m_ChannelStrips;

};

MODULE_API_START( NexusSoundEngineAPI );
APPLICATION_API_START;
// Application will init the sound engine
bool NEXUSSOUNDENGINE_API NexusSoundEngine_InitializeSoundEngine();
// Application will tear down the sound engine
bool NEXUSSOUNDENGINE_API NexusSoundEngine_FinalizeSoundEngine();
void NEXUSSOUNDENGINE_API NexusSoundEngine_SetChannelStripPlugin( std::string PluginPath );
void NEXUSSOUNDENGINE_API NexusSoundEngine_SetMasteringPlugin( std::string PluginPath );
void NEXUSSOUNDENGINE_API NexusSoundEngine_SetMeterPlugin( std::string PluginPath );
APPLICATION_API_END;
MODULE_API_END;