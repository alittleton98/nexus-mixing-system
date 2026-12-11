/*
Video playback counterpart to the sound engine. Loads, decodes, composites and presents video clips. The engine
does not keep its own timeline: the transport drives playback and the engine chases the transport position.
*/
#pragma once
#include "common.h"
#include "common/public/NexusCommon.h"
#include "NxsVideoEngineTypes.h"

#ifndef NEXUSVIDEOENGINE_API
#ifdef NEXUS_VIDEOENGINE_STATIC
#define NEXUSVIDEOENGINE_API
#elif defined(NEXUS_VIDEOENGINE_EXPORT)
#define NEXUSVIDEOENGINE_API __declspec(dllexport)
#else
#define NEXUSVIDEOENGINE_API __declspec(dllimport)
#endif
#endif

#define NXS_VIDEO_DEFAULT_FRAME_QUEUE_SIZE 8
#define NXS_VIDEO_DEFAULT_SYNC_TOLERANCE_SECONDS ( 1.0 / 120.0 )

// Video Engine class that decodes and presents video in sync with the transport
class NEXUSVIDEOENGINE_API NexusVideoEngine : public NexusScriptModule
{
public:
	NexusVideoEngine();
	// Stops the decode / render threads if the engine was never shut down
	~NexusVideoEngine();
	static NexusVideoEngine globalVideoEngine;
	static NexusVideoEngine* Get() { return &NexusVideoEngine::globalVideoEngine; };

public:
	// Initialize engine and subsystems. Returns true if successful, false if failed
	bool InitializeVideoEngine();
	bool ShutdownVideoEngine();
	bool IsVideoEngineInitialized() const { return m_bInitialized; }

	// Initialize the script module. Returns true if successful, false if failed
	bool InitializeScriptModule() override;
	bool ShutdownScriptModule() override;

	// Graphics device used for decoding / compositing / presenting
	bool InitializeRenderDevice();
	bool ShutdownRenderDevice();
	bool Suspend();
	bool WakeupFromSuspend();
	// Submits queued commands to the video engine. Called by the render thread; safe to call manually
	bool UpdateVideoEngine( float DeltaTime );

	// Video Engine Jobs and Timekeeping
public:
	bool IngestTransportInformation();			// Ingest the transport position / rate the engine should chase
	bool ProcessDecodeJobs();					// Keep the frame queue of every playing ID filled
	bool ProcessCurrentFrameJobs();				// Select the frame of every playing ID for the current presentation time
	bool ProcessCompositeJobs();				// Composite the selected frames by layer into the output
	bool ProcessAsynchronousJobs();				// Clip loading / unloading, thumbnail generation, etc. Never called on the main thread

	// Outputs
public:
	NxsVideoOutputID AddOutput( const NxsVideoOutputSettings& Settings );
	bool RemoveOutput( NxsVideoOutputID OutputID );
	bool SetOutputSettings( NxsVideoOutputID OutputID, const NxsVideoOutputSettings& Settings );
	bool GetOutputSettings( NxsVideoOutputID OutputID, NxsVideoOutputSettings& OutSettings ) const;
	bool SetOutputWindow( NxsVideoOutputID OutputID, void* NativeWindowHandle );
	bool SetOutputResolution( NxsVideoOutputID OutputID, int32_t Width, int32_t Height );
	bool SetScalingMode( NxsVideoOutputID OutputID, EVideoScalingMode ScalingMode );
	bool SetFullscreen( NxsVideoOutputID OutputID, bool bFullscreen );
	bool SetVSync( NxsVideoOutputID OutputID, bool bEnable );

	// Clips and media (mirrors LoadBank / UnloadBank / SetMedia in the sound engine)
public:
	bool LoadClip( const string& FilePath, NxsVideoClipID& OutClipID );
	bool LoadClipAsync( const string& FilePath, function<void( NxsVideoClipID ClipID, bool bSuccess )> Callback );
	bool UnloadClip( NxsVideoClipID ClipID );
	bool UnloadAllClips();
	bool IsClipLoaded( NxsVideoClipID ClipID ) const;
	bool GetClipStreamInfo( NxsVideoClipID ClipID, NxsVideoStreamInfo& OutInfo ) const;
	double GetClipDuration( NxsVideoClipID ClipID ) const;
	bool SetBasePath( const string& BasePath );
	string GetBasePath() const { return m_BasePath; }

	// Playback (mirrors PostEvent / ExecuteActionOnPlayingID in the sound engine)
public:
	NxsVideoPlayingID PlayClip( NxsVideoClipID ClipID, NxsVideoOutputID OutputID, double StartSeconds = 0.0, NxsVideoEndCallbackFunc EndCallback = nullptr );
	bool ExecuteActionOnPlayingID( EVideoActionType ActionType, NxsVideoPlayingID PlayingID );
	bool StopPlayingID( NxsVideoPlayingID PlayingID );
	bool PausePlayingID( NxsVideoPlayingID PlayingID );
	bool ResumePlayingID( NxsVideoPlayingID PlayingID );
	bool StopAllVideos();
	bool PauseAllVideos();
	bool ResumeAllVideos();
	bool IsPlayingIDActive( NxsVideoPlayingID PlayingID ) const;
	EVideoPlaybackState GetPlaybackState( NxsVideoPlayingID PlayingID ) const;

	// Seeking and rate
public:
	bool SeekPlayingID( NxsVideoPlayingID PlayingID, double Seconds, bool bSeekToNearestKeyframe = false );
	bool SeekPlayingIDToFrame( NxsVideoPlayingID PlayingID, int64_t FrameIndex );
	bool StepFrame( NxsVideoPlayingID PlayingID, int32_t FrameCount = 1 );
	bool SetPlaybackRate( NxsVideoPlayingID PlayingID, double Rate );
	double GetPlaybackRate( NxsVideoPlayingID PlayingID ) const;
	bool SetLooping( NxsVideoPlayingID PlayingID, bool bLoop );
	double GetPlaybackPositionSeconds( NxsVideoPlayingID PlayingID ) const;
	int64_t GetCurrentFrameIndex( NxsVideoPlayingID PlayingID ) const;

	// Transport synchronization
public:
	// Chase the transport. Every playing ID is resolved against the transport position
	bool SyncToTransport( int64_t TransportSamplePosition, double SampleRate, double TransportRate );
	bool SetTransportOffset( NxsVideoPlayingID PlayingID, double OffsetSeconds );
	bool SetSyncTolerance( double ToleranceSeconds );
	double GetSyncTolerance() const;
	bool IsInSync( NxsVideoPlayingID PlayingID ) const;

	// Compositing
public:
	bool SetLayerSettings( NxsVideoPlayingID PlayingID, const NxsVideoLayerSettings& Settings );
	bool GetLayerSettings( NxsVideoPlayingID PlayingID, NxsVideoLayerSettings& OutSettings ) const;
	bool SetLayer( NxsVideoPlayingID PlayingID, int32_t Layer );
	bool SetOpacity( NxsVideoPlayingID PlayingID, float Opacity, float FadeSeconds = 0.0f );
	bool SetVisible( NxsVideoPlayingID PlayingID, bool bVisible );
	bool SetTimecodeOverlayEnabled( bool bEnable );
	bool IsTimecodeOverlayEnabled() const;

	// Frames and rendering
public:
	bool GetCurrentFrame( NxsVideoPlayingID PlayingID, NxsVideoFrame& OutFrame ) const;
	bool RenderFrame();
	bool PresentFrame();
	bool SetFrameQueueSize( int32_t FrameCount );
	int32_t GetFrameQueueSize() const;
	double GetOutputFrameRate() const;

	// Callbacks
public:
	bool RegisterFrameCallback( NxsVideoPlayingID PlayingID, NxsVideoFrameCallbackFunc Callback );
	bool UnregisterFrameCallback( NxsVideoPlayingID PlayingID );

	// Capture and profiling
public:
	bool CaptureFrame( NxsVideoOutputID OutputID, const string& Filename );
	bool StartOutputCapture( NxsVideoOutputID OutputID, const string& Filename );
	bool StopOutputCapture();
	bool SetOfflineRendering( bool bEnable );
	bool SetOfflineRenderingFrameTime( double FrameTimeInSeconds );
	bool SendVideoEngineMessage( const string& Message );

private:
	NxsVideoPlayingID GeneratePlayingID();
	bool AddPlayingID( NxsVideoClipID ClipID, NxsVideoPlayingID PlayingID );
	bool RemovePlayingID( NxsVideoClipID ClipID, NxsVideoPlayingID PlayingID );

private:
	atomic<bool> m_bInitialized = false;
	atomic<bool> m_bRenderDeviceInitialized = false;
	bool m_bSuspended = false;
	bool m_bTimecodeOverlayEnabled = false;
	string m_BasePath = "";
	int32_t m_FrameQueueSize = NXS_VIDEO_DEFAULT_FRAME_QUEUE_SIZE;
	double m_SyncToleranceSeconds = NXS_VIDEO_DEFAULT_SYNC_TOLERANCE_SECONDS;

	mutex m_ClipMutex;
	unordered_map<NxsVideoClipID, NxsVideoStreamInfo> m_LoadedClips;
	unordered_map<NxsVideoClipID, unordered_set<NxsVideoPlayingID>> m_ClipToPlayingIDMap;
	unordered_map<NxsVideoPlayingID, NxsVideoLayerSettings> m_LayerSettings;
	unordered_map<NxsVideoOutputID, NxsVideoOutputSettings> m_Outputs;
	atomic<NxsVideoPlayingID> m_NextPlayingID = 1;

	// Threads
	thread m_DecodeThread;
	thread m_RenderThread;
	atomic<bool> m_bDecodeThreadRunning = false;
	atomic<bool> m_bRenderThreadRunning = false;
	chrono::time_point<chrono::steady_clock, chrono::milliseconds> m_LastFrameStartTime;
};

MODULE_API_START( NexusVideoEngineAPI );
APPLICATION_API_START;
// Application will init the video engine
bool NEXUSVIDEOENGINE_API NexusVideoEngine_InitializeVideoEngine();
// Application will tear down the video engine
bool NEXUSVIDEOENGINE_API NexusVideoEngine_FinalizeVideoEngine();
uint32_t NEXUSVIDEOENGINE_API NexusVideoEngine_LoadClip( string FilePath );
bool NEXUSVIDEOENGINE_API NexusVideoEngine_UnloadClip( uint32_t ClipID );
uint32_t NEXUSVIDEOENGINE_API NexusVideoEngine_PlayClip( uint32_t ClipID, uint32_t OutputID );
bool NEXUSVIDEOENGINE_API NexusVideoEngine_StopPlayingID( uint32_t PlayingID );
bool NEXUSVIDEOENGINE_API NexusVideoEngine_StopAllVideos();
bool NEXUSVIDEOENGINE_API NexusVideoEngine_SetOutputWindow( uint32_t OutputID, void* NativeWindowHandle );
APPLICATION_API_END;
MODULE_API_END;
