#include "NexusVideoEngine.h"
#include "NxsFFmpeg.h"

#if NEXUS_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

NexusVideoEngine NexusVideoEngine::globalVideoEngine;
#if NEXUS_PLATFORM_WINDOWS
BOOL APIENTRY DllMain( HMODULE /*module*/, DWORD reason, LPVOID /*reserved*/ )
{
	NexusVideoEngine* videoEngine = NexusVideoEngine::Get();
	if( !videoEngine )
	{
		return FALSE;
	}

	switch( reason )
	{
		case DLL_PROCESS_ATTACH:
		case DLL_THREAD_ATTACH:
		case DLL_THREAD_DETACH:
		case DLL_PROCESS_DETACH:
			break;
	}
	return TRUE;
}
#endif // NEXUS_PLATFORM_WINDOWS

NexusVideoEngine::NexusVideoEngine()
{}

NexusVideoEngine::~NexusVideoEngine()
{}

#pragma region LIFECYCLE
bool NexusVideoEngine::InitializeVideoEngine()
{
	return false;
}

bool NexusVideoEngine::ShutdownVideoEngine()
{
	return false;
}

bool NexusVideoEngine::InitializeScriptModule()
{
	return false;
}

bool NexusVideoEngine::ShutdownScriptModule()
{
	return false;
}

bool NexusVideoEngine::InitializeRenderDevice()
{
	return false;
}

bool NexusVideoEngine::ShutdownRenderDevice()
{
	return false;
}

bool NexusVideoEngine::Suspend()
{
	return false;
}

bool NexusVideoEngine::WakeupFromSuspend()
{
	return false;
}

bool NexusVideoEngine::UpdateVideoEngine( float DeltaTime )
{
	return false;
}
#pragma endregion

#pragma region JOBS
bool NexusVideoEngine::IngestTransportInformation()
{
	return false;
}

bool NexusVideoEngine::ProcessDecodeJobs()
{
	return false;
}

bool NexusVideoEngine::ProcessCurrentFrameJobs()
{
	return false;
}

bool NexusVideoEngine::ProcessCompositeJobs()
{
	return false;
}

bool NexusVideoEngine::ProcessAsynchronousJobs()
{
	return false;
}
#pragma endregion

#pragma region OUTPUTS
NxsVideoOutputID NexusVideoEngine::AddOutput( const NxsVideoOutputSettings& Settings )
{
	return NXS_INVALID_VIDEO_OUTPUT_ID;
}

bool NexusVideoEngine::RemoveOutput( NxsVideoOutputID OutputID )
{
	return false;
}

bool NexusVideoEngine::SetOutputSettings( NxsVideoOutputID OutputID, const NxsVideoOutputSettings& Settings )
{
	return false;
}

bool NexusVideoEngine::GetOutputSettings( NxsVideoOutputID OutputID, NxsVideoOutputSettings& OutSettings ) const
{
	return false;
}

bool NexusVideoEngine::SetOutputWindow( NxsVideoOutputID OutputID, void* NativeWindowHandle )
{
	return false;
}

bool NexusVideoEngine::SetOutputResolution( NxsVideoOutputID OutputID, int32_t Width, int32_t Height )
{
	return false;
}

bool NexusVideoEngine::SetScalingMode( NxsVideoOutputID OutputID, EVideoScalingMode ScalingMode )
{
	return false;
}

bool NexusVideoEngine::SetFullscreen( NxsVideoOutputID OutputID, bool bFullscreen )
{
	return false;
}

bool NexusVideoEngine::SetVSync( NxsVideoOutputID OutputID, bool bEnable )
{
	return false;
}
#pragma endregion

#pragma region CLIPS
bool NexusVideoEngine::LoadClip( const string& FilePath, NxsVideoClipID& OutClipID )
{
	OutClipID = NXS_INVALID_VIDEO_CLIP_ID;
	return false;
}

bool NexusVideoEngine::LoadClipAsync( const string& FilePath, function<void( NxsVideoClipID ClipID, bool bSuccess )> Callback )
{
	return false;
}

bool NexusVideoEngine::UnloadClip( NxsVideoClipID ClipID )
{
	return false;
}

bool NexusVideoEngine::UnloadAllClips()
{
	return false;
}

bool NexusVideoEngine::IsClipLoaded( NxsVideoClipID ClipID ) const
{
	return false;
}

bool NexusVideoEngine::GetClipStreamInfo( NxsVideoClipID ClipID, NxsVideoStreamInfo& OutInfo ) const
{
	return false;
}

double NexusVideoEngine::GetClipDuration( NxsVideoClipID ClipID ) const
{
	return 0.0;
}

bool NexusVideoEngine::SetBasePath( const string& BasePath )
{
	return false;
}
#pragma endregion

#pragma region PLAYBACK
NxsVideoPlayingID NexusVideoEngine::PlayClip( NxsVideoClipID ClipID, NxsVideoOutputID OutputID, double StartSeconds, NxsVideoEndCallbackFunc EndCallback )
{
	return NXS_INVALID_VIDEO_PLAYING_ID;
}

bool NexusVideoEngine::ExecuteActionOnPlayingID( EVideoActionType ActionType, NxsVideoPlayingID PlayingID )
{
	return false;
}

bool NexusVideoEngine::StopPlayingID( NxsVideoPlayingID PlayingID )
{
	return false;
}

bool NexusVideoEngine::PausePlayingID( NxsVideoPlayingID PlayingID )
{
	return false;
}

bool NexusVideoEngine::ResumePlayingID( NxsVideoPlayingID PlayingID )
{
	return false;
}

bool NexusVideoEngine::StopAllVideos()
{
	return false;
}

bool NexusVideoEngine::PauseAllVideos()
{
	return false;
}

bool NexusVideoEngine::ResumeAllVideos()
{
	return false;
}

bool NexusVideoEngine::IsPlayingIDActive( NxsVideoPlayingID PlayingID ) const
{
	return false;
}

EVideoPlaybackState NexusVideoEngine::GetPlaybackState( NxsVideoPlayingID PlayingID ) const
{
	return EVideoPlaybackState::STOPPED;
}
#pragma endregion

#pragma region SEEKING_AND_RATE
bool NexusVideoEngine::SeekPlayingID( NxsVideoPlayingID PlayingID, double Seconds, bool bSeekToNearestKeyframe )
{
	return false;
}

bool NexusVideoEngine::SeekPlayingIDToFrame( NxsVideoPlayingID PlayingID, int64_t FrameIndex )
{
	return false;
}

bool NexusVideoEngine::StepFrame( NxsVideoPlayingID PlayingID, int32_t FrameCount )
{
	return false;
}

bool NexusVideoEngine::SetPlaybackRate( NxsVideoPlayingID PlayingID, double Rate )
{
	return false;
}

double NexusVideoEngine::GetPlaybackRate( NxsVideoPlayingID PlayingID ) const
{
	return 0.0;
}

bool NexusVideoEngine::SetLooping( NxsVideoPlayingID PlayingID, bool bLoop )
{
	return false;
}

double NexusVideoEngine::GetPlaybackPositionSeconds( NxsVideoPlayingID PlayingID ) const
{
	return 0.0;
}

int64_t NexusVideoEngine::GetCurrentFrameIndex( NxsVideoPlayingID PlayingID ) const
{
	return 0;
}
#pragma endregion

#pragma region TRANSPORT_SYNC
bool NexusVideoEngine::SyncToTransport( int64_t TransportSamplePosition, double SampleRate, double TransportRate )
{
	return false;
}

bool NexusVideoEngine::SetTransportOffset( NxsVideoPlayingID PlayingID, double OffsetSeconds )
{
	return false;
}

bool NexusVideoEngine::SetSyncTolerance( double ToleranceSeconds )
{
	return false;
}

double NexusVideoEngine::GetSyncTolerance() const
{
	return 0.0;
}

bool NexusVideoEngine::IsInSync( NxsVideoPlayingID PlayingID ) const
{
	return false;
}
#pragma endregion

#pragma region COMPOSITING
bool NexusVideoEngine::SetLayerSettings( NxsVideoPlayingID PlayingID, const NxsVideoLayerSettings& Settings )
{
	return false;
}

bool NexusVideoEngine::GetLayerSettings( NxsVideoPlayingID PlayingID, NxsVideoLayerSettings& OutSettings ) const
{
	return false;
}

bool NexusVideoEngine::SetLayer( NxsVideoPlayingID PlayingID, int32_t Layer )
{
	return false;
}

bool NexusVideoEngine::SetOpacity( NxsVideoPlayingID PlayingID, float Opacity, float FadeSeconds )
{
	return false;
}

bool NexusVideoEngine::SetVisible( NxsVideoPlayingID PlayingID, bool bVisible )
{
	return false;
}

bool NexusVideoEngine::SetTimecodeOverlayEnabled( bool bEnable )
{
	return false;
}

bool NexusVideoEngine::IsTimecodeOverlayEnabled() const
{
	return false;
}
#pragma endregion

#pragma region FRAMES_AND_RENDERING
bool NexusVideoEngine::GetCurrentFrame( NxsVideoPlayingID PlayingID, NxsVideoFrame& OutFrame ) const
{
	return false;
}

bool NexusVideoEngine::RenderFrame()
{
	return false;
}

bool NexusVideoEngine::PresentFrame()
{
	return false;
}

bool NexusVideoEngine::SetFrameQueueSize( int32_t FrameCount )
{
	return false;
}

int32_t NexusVideoEngine::GetFrameQueueSize() const
{
	return 0;
}

double NexusVideoEngine::GetOutputFrameRate() const
{
	return 0.0;
}
#pragma endregion

#pragma region CALLBACKS
bool NexusVideoEngine::RegisterFrameCallback( NxsVideoPlayingID PlayingID, NxsVideoFrameCallbackFunc Callback )
{
	return false;
}

bool NexusVideoEngine::UnregisterFrameCallback( NxsVideoPlayingID PlayingID )
{
	return false;
}
#pragma endregion

#pragma region CAPTURE_AND_PROFILING
bool NexusVideoEngine::CaptureFrame( NxsVideoOutputID OutputID, const string& Filename )
{
	return false;
}

bool NexusVideoEngine::StartOutputCapture( NxsVideoOutputID OutputID, const string& Filename )
{
	return false;
}

bool NexusVideoEngine::StopOutputCapture()
{
	return false;
}

bool NexusVideoEngine::SetOfflineRendering( bool bEnable )
{
	return false;
}

bool NexusVideoEngine::SetOfflineRenderingFrameTime( double FrameTimeInSeconds )
{
	return false;
}

bool NexusVideoEngine::SendVideoEngineMessage( const string& Message )
{
	return false;
}
#pragma endregion

#pragma region INTERNAL
NxsVideoPlayingID NexusVideoEngine::GeneratePlayingID()
{
	return NXS_INVALID_VIDEO_PLAYING_ID;
}

bool NexusVideoEngine::AddPlayingID( NxsVideoClipID ClipID, NxsVideoPlayingID PlayingID )
{
	return false;
}

bool NexusVideoEngine::RemovePlayingID( NxsVideoClipID ClipID, NxsVideoPlayingID PlayingID )
{
	return false;
}
#pragma endregion

APPLICATION_API_START
bool NEXUSVIDEOENGINE_API NexusVideoEngine_InitializeVideoEngine()
{
	return false;
}
bool NEXUSVIDEOENGINE_API NexusVideoEngine_FinalizeVideoEngine()
{
	return false;
}
uint32_t NEXUSVIDEOENGINE_API NexusVideoEngine_LoadClip( string FilePath )
{
	return NXS_INVALID_VIDEO_CLIP_ID;
}
bool NEXUSVIDEOENGINE_API NexusVideoEngine_UnloadClip( uint32_t ClipID )
{
	return false;
}
uint32_t NEXUSVIDEOENGINE_API NexusVideoEngine_PlayClip( uint32_t ClipID, uint32_t OutputID )
{
	return NXS_INVALID_VIDEO_PLAYING_ID;
}
bool NEXUSVIDEOENGINE_API NexusVideoEngine_StopPlayingID( uint32_t PlayingID )
{
	return false;
}
bool NEXUSVIDEOENGINE_API NexusVideoEngine_StopAllVideos()
{
	return false;
}
bool NEXUSVIDEOENGINE_API NexusVideoEngine_SetOutputWindow( uint32_t OutputID, void* NativeWindowHandle )
{
	return false;
}
APPLICATION_API_END
SCRIPTING_API_START( nexusvideoengine, "API for the VideoEngine module of the Nexus Mixing System" )
pythonModule.def( "initialize_video_engine", &NexusVideoEngineAPI::NexusVideoEngine_InitializeVideoEngine );
pythonModule.def( "finalize_video_engine", &NexusVideoEngineAPI::NexusVideoEngine_FinalizeVideoEngine );
pythonModule.def( "load_clip", &NexusVideoEngineAPI::NexusVideoEngine_LoadClip, python::arg( "file-path" ) );
pythonModule.def( "unload_clip", &NexusVideoEngineAPI::NexusVideoEngine_UnloadClip, python::arg( "clip-id" ) );
pythonModule.def( "play_clip", &NexusVideoEngineAPI::NexusVideoEngine_PlayClip, python::arg( "clip-id" ), python::arg( "output-id" ) );
pythonModule.def( "stop_playing_id", &NexusVideoEngineAPI::NexusVideoEngine_StopPlayingID, python::arg( "playing-id" ) );
pythonModule.def( "stop_all_videos", &NexusVideoEngineAPI::NexusVideoEngine_StopAllVideos );
SCRIPTING_API_END
