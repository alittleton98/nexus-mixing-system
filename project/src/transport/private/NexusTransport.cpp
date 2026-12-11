#include "NexusTransport.h"

#if NEXUS_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

NexusTransport NexusTransport::globalTransport;
#if NEXUS_PLATFORM_WINDOWS
BOOL APIENTRY DllMain( HMODULE /*module*/, DWORD reason, LPVOID /*reserved*/ )
{
	NexusTransport* transport = NexusTransport::Get();
	if( !transport )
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

NexusTransport::NexusTransport()
{}

NexusTransport::~NexusTransport()
{}

#pragma region LIFECYCLE
bool NexusTransport::InitializeTransport()
{
	return false;
}

bool NexusTransport::ShutdownTransport()
{
	return false;
}

bool NexusTransport::InitializeScriptModule()
{
	return false;
}

bool NexusTransport::ShutdownScriptModule()
{
	return false;
}

bool NexusTransport::BindSoundEngine( NexusSoundEngine* SoundEngine )
{
	return false;
}

bool NexusTransport::UnbindSoundEngine()
{
	return false;
}

bool NexusTransport::BindVideoEngine( NexusVideoEngine* VideoEngine )
{
	return false;
}

bool NexusTransport::UnbindVideoEngine()
{
	return false;
}

bool NexusTransport::HasSoundEngine() const
{
	return false;
}

bool NexusTransport::HasVideoEngine() const
{
	return false;
}
#pragma endregion

#pragma region THREAD_AND_TIMEKEEPING
bool NexusTransport::StartTransportThread()
{
	return false;
}

bool NexusTransport::StopTransportThread()
{
	return false;
}

bool NexusTransport::IsTransportThreadRunning() const
{
	return false;
}

bool NexusTransport::Tick( double DeltaSeconds )
{
	return false;
}
#pragma endregion

#pragma region PLAYBACK_CONTROLS
bool NexusTransport::Play()
{
	return false;
}

bool NexusTransport::Stop()
{
	return false;
}

bool NexusTransport::Pause()
{
	return false;
}

bool NexusTransport::TogglePlayPause()
{
	return false;
}

bool NexusTransport::Record()
{
	return false;
}

bool NexusTransport::StopRecording()
{
	return false;
}

bool NexusTransport::Rewind( double Speed )
{
	return false;
}

bool NexusTransport::FastForward( double Speed )
{
	return false;
}

bool NexusTransport::Scrub( int64_t SamplePosition )
{
	return false;
}

bool NexusTransport::SetShuttleSpeed( double Speed )
{
	return false;
}

double NexusTransport::GetShuttleSpeed() const
{
	return 0.0;
}

bool NexusTransport::ReturnToZero()
{
	return false;
}

bool NexusTransport::GoToEnd()
{
	return false;
}

bool NexusTransport::SetReturnToStartOnStop( bool bEnable )
{
	return false;
}

bool NexusTransport::IsReturnToStartOnStopEnabled() const
{
	return false;
}
#pragma endregion

#pragma region STATE
ETransportState NexusTransport::GetState() const
{
	return ETransportState::STOPPED;
}

bool NexusTransport::IsPlaying() const
{
	return false;
}

bool NexusTransport::IsPaused() const
{
	return false;
}

bool NexusTransport::IsStopped() const
{
	return false;
}

bool NexusTransport::IsRecording() const
{
	return false;
}
#pragma endregion

#pragma region POSITION
bool NexusTransport::SetPositionSamples( int64_t SamplePosition )
{
	return false;
}

bool NexusTransport::SetPositionSeconds( double Seconds )
{
	return false;
}

bool NexusTransport::SetPositionMusical( const NxsMusicalPosition& Position )
{
	return false;
}

bool NexusTransport::SetPositionTimecode( const NxsTimecode& Timecode )
{
	return false;
}

int64_t NexusTransport::GetPositionSamples() const
{
	return 0;
}

double NexusTransport::GetPositionSeconds() const
{
	return 0.0;
}

NxsMusicalPosition NexusTransport::GetPositionMusical() const
{
	return NxsMusicalPosition();
}

NxsTimecode NexusTransport::GetPositionTimecode() const
{
	return NxsTimecode();
}

bool NexusTransport::Nudge( int64_t SampleOffset )
{
	return false;
}

bool NexusTransport::NudgeBeats( double Beats )
{
	return false;
}
#pragma endregion

#pragma region TEMPO_AND_METER
bool NexusTransport::SetTempo( double BeatsPerMinute )
{
	return false;
}

double NexusTransport::GetTempo() const
{
	return 0.0;
}

double NexusTransport::GetTempoAtPosition( int64_t SamplePosition ) const
{
	return 0.0;
}

bool NexusTransport::SetTimeSignature( const NxsTimeSignature& TimeSignature )
{
	return false;
}

NxsTimeSignature NexusTransport::GetTimeSignature() const
{
	return NxsTimeSignature();
}

NxsTimeSignature NexusTransport::GetTimeSignatureAtPosition( int64_t SamplePosition ) const
{
	return NxsTimeSignature();
}

bool NexusTransport::AddTempoEvent( const NxsTempoEvent& TempoEvent )
{
	return false;
}

bool NexusTransport::RemoveTempoEvent( int64_t SamplePosition )
{
	return false;
}

bool NexusTransport::ClearTempoMap()
{
	return false;
}

const vector<NxsTempoEvent>& NexusTransport::GetTempoMap() const
{
	return m_TempoMap;
}

bool NexusTransport::TapTempo()
{
	return false;
}
#pragma endregion

#pragma region LOOP_AND_PUNCH
bool NexusTransport::SetLoopRegion( int64_t StartSample, int64_t EndSample )
{
	return false;
}

NxsTransportRegion NexusTransport::GetLoopRegion() const
{
	return NxsTransportRegion();
}

bool NexusTransport::SetLoopEnabled( bool bEnable )
{
	return false;
}

bool NexusTransport::IsLoopEnabled() const
{
	return false;
}

bool NexusTransport::SetPunchRegion( int64_t StartSample, int64_t EndSample )
{
	return false;
}

NxsTransportRegion NexusTransport::GetPunchRegion() const
{
	return NxsTransportRegion();
}

bool NexusTransport::SetPunchEnabled( bool bEnable )
{
	return false;
}

bool NexusTransport::IsPunchEnabled() const
{
	return false;
}
#pragma endregion

#pragma region MARKERS
NxsMarkerID NexusTransport::AddMarker( const string& Name, int64_t SamplePosition )
{
	return NXS_INVALID_MARKER_ID;
}

bool NexusTransport::RemoveMarker( NxsMarkerID MarkerID )
{
	return false;
}

bool NexusTransport::RenameMarker( NxsMarkerID MarkerID, const string& Name )
{
	return false;
}

bool NexusTransport::MoveMarker( NxsMarkerID MarkerID, int64_t SamplePosition )
{
	return false;
}

bool NexusTransport::ClearMarkers()
{
	return false;
}

bool NexusTransport::GoToMarker( NxsMarkerID MarkerID )
{
	return false;
}

bool NexusTransport::GoToNextMarker()
{
	return false;
}

bool NexusTransport::GoToPreviousMarker()
{
	return false;
}

const vector<NxsMarker>& NexusTransport::GetMarkers() const
{
	return m_Markers;
}
#pragma endregion

#pragma region METRONOME_AND_ROLL
bool NexusTransport::SetMetronomeEnabled( bool bEnable )
{
	return false;
}

bool NexusTransport::IsMetronomeEnabled() const
{
	return false;
}

bool NexusTransport::SetCountInEnabled( bool bEnable )
{
	return false;
}

bool NexusTransport::IsCountInEnabled() const
{
	return false;
}

bool NexusTransport::SetCountInBars( int32_t Bars )
{
	return false;
}

int32_t NexusTransport::GetCountInBars() const
{
	return 0;
}

bool NexusTransport::SetPreRollSeconds( double Seconds )
{
	return false;
}

double NexusTransport::GetPreRollSeconds() const
{
	return 0.0;
}

bool NexusTransport::SetPostRollSeconds( double Seconds )
{
	return false;
}

double NexusTransport::GetPostRollSeconds() const
{
	return 0.0;
}
#pragma endregion

#pragma region CLOCK_AND_SYNC
bool NexusTransport::SetSampleRate( double SampleRate )
{
	return false;
}

double NexusTransport::GetSampleRate() const
{
	return 0.0;
}

bool NexusTransport::SetTimecodeFrameRate( ETimecodeFrameRate FrameRate )
{
	return false;
}

ETimecodeFrameRate NexusTransport::GetTimecodeFrameRate() const
{
	return ETimecodeFrameRate::FPS_24;
}

bool NexusTransport::SetSyncSource( ETransportSyncSource SyncSource )
{
	return false;
}

ETransportSyncSource NexusTransport::GetSyncSource() const
{
	return ETransportSyncSource::INTERNAL;
}

bool NexusTransport::IsLockedToSyncSource() const
{
	return false;
}

bool NexusTransport::SetTimecodeOffset( const NxsTimecode& Offset )
{
	return false;
}

NxsTimecode NexusTransport::GetTimecodeOffset() const
{
	return NxsTimecode();
}
#pragma endregion

#pragma region TRACKS
NxsTrackID NexusTransport::AddTrack( const string& Name, ETrackMediaType MediaType, const string& MediaPath, int64_t StartSample )
{
	return NXS_INVALID_TRACK_ID;
}

bool NexusTransport::RemoveTrack( NxsTrackID TrackID )
{
	return false;
}

bool NexusTransport::ClearTracks()
{
	return false;
}

NxsTransportTrack* NexusTransport::GetTrack( NxsTrackID TrackID )
{
	return nullptr;
}

const vector<NxsTransportTrack>& NexusTransport::GetTracks() const
{
	return m_Tracks;
}

size_t NexusTransport::GetTrackCount() const
{
	return 0;
}

bool NexusTransport::MoveTrack( NxsTrackID TrackID, int64_t StartSample )
{
	return false;
}

bool NexusTransport::SetTrackArmed( NxsTrackID TrackID, bool bArmed )
{
	return false;
}

bool NexusTransport::SetTrackMuted( NxsTrackID TrackID, bool bMuted )
{
	return false;
}

bool NexusTransport::SetTrackSoloed( NxsTrackID TrackID, bool bSoloed )
{
	return false;
}

int64_t NexusTransport::GetSessionLengthSamples() const
{
	return 0;
}
#pragma endregion

#pragma region TIME_CONVERSION
double NexusTransport::SamplesToSeconds( int64_t Samples ) const
{
	return 0.0;
}

int64_t NexusTransport::SecondsToSamples( double Seconds ) const
{
	return 0;
}

NxsMusicalPosition NexusTransport::SamplesToMusical( int64_t Samples ) const
{
	return NxsMusicalPosition();
}

int64_t NexusTransport::MusicalToSamples( const NxsMusicalPosition& Position ) const
{
	return 0;
}

NxsTimecode NexusTransport::SamplesToTimecode( int64_t Samples ) const
{
	return NxsTimecode();
}

int64_t NexusTransport::TimecodeToSamples( const NxsTimecode& Timecode ) const
{
	return 0;
}

string NexusTransport::FormatPosition( int64_t Samples, ETimeFormat Format ) const
{
	return "";
}
#pragma endregion

#pragma region CALLBACKS
NxsTransportCallbackID NexusTransport::RegisterStateCallback( NxsTransportStateCallback Callback )
{
	return NXS_INVALID_TRANSPORT_CALLBACK_ID;
}

bool NexusTransport::UnregisterStateCallback( NxsTransportCallbackID CallbackID )
{
	return false;
}
#pragma endregion

#pragma region ENGINE_DISPATCH
bool NexusTransport::DispatchPlayToEngines()
{
	return false;
}

bool NexusTransport::DispatchStopToEngines()
{
	return false;
}

bool NexusTransport::DispatchPauseToEngines()
{
	return false;
}

bool NexusTransport::DispatchResumeToEngines()
{
	return false;
}

bool NexusTransport::DispatchLocateToEngines( int64_t SamplePosition )
{
	return false;
}

bool NexusTransport::DispatchTempoToEngines( double BeatsPerMinute )
{
	return false;
}

bool NexusTransport::DispatchPlaybackRateToEngines( double Speed )
{
	return false;
}

bool NexusTransport::ScheduleTrackEvents( int64_t StartSample, int64_t EndSample )
{
	return false;
}

bool NexusTransport::ScheduleAudioTrack( const NxsTransportTrack& Track, int64_t StartSample, int64_t EndSample )
{
	return false;
}

bool NexusTransport::ScheduleVideoTrack( const NxsTransportTrack& Track, int64_t StartSample, int64_t EndSample )
{
	return false;
}

bool NexusTransport::HandleLoopWrap()
{
	return false;
}

bool NexusTransport::SetState( ETransportState NewState )
{
	return false;
}

bool NexusTransport::NotifyStateChanged( ETransportState PreviousState, ETransportState NewState )
{
	return false;
}
#pragma endregion

APPLICATION_API_START
bool NEXUSTRANSPORT_API NexusTransport_InitializeTransport()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_FinalizeTransport()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_Play()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_Stop()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_Pause()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_Record()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_ReturnToZero()
{
	return false;
}
bool NEXUSTRANSPORT_API NexusTransport_SetPositionSeconds( double Seconds )
{
	return false;
}
double NEXUSTRANSPORT_API NexusTransport_GetPositionSeconds()
{
	return 0.0;
}
bool NEXUSTRANSPORT_API NexusTransport_SetTempo( double BeatsPerMinute )
{
	return false;
}
double NEXUSTRANSPORT_API NexusTransport_GetTempo()
{
	return 0.0;
}
bool NEXUSTRANSPORT_API NexusTransport_SetLoopEnabled( bool bEnable )
{
	return false;
}
uint8_t NEXUSTRANSPORT_API NexusTransport_GetState()
{
	return ( uint8_t )ETransportState::STOPPED;
}
APPLICATION_API_END
SCRIPTING_API_START( nexustransport, "API for the Transport module of the Nexus Mixing System" )
pythonModule.def( "initialize_transport", &NexusTransportAPI::NexusTransport_InitializeTransport );
pythonModule.def( "finalize_transport", &NexusTransportAPI::NexusTransport_FinalizeTransport );
pythonModule.def( "play", &NexusTransportAPI::NexusTransport_Play );
pythonModule.def( "stop", &NexusTransportAPI::NexusTransport_Stop );
pythonModule.def( "pause", &NexusTransportAPI::NexusTransport_Pause );
pythonModule.def( "record", &NexusTransportAPI::NexusTransport_Record );
pythonModule.def( "return_to_zero", &NexusTransportAPI::NexusTransport_ReturnToZero );
pythonModule.def( "set_position_seconds", &NexusTransportAPI::NexusTransport_SetPositionSeconds, python::arg( "seconds" ) );
pythonModule.def( "get_position_seconds", &NexusTransportAPI::NexusTransport_GetPositionSeconds );
pythonModule.def( "set_tempo", &NexusTransportAPI::NexusTransport_SetTempo, python::arg( "bpm" ) );
pythonModule.def( "get_tempo", &NexusTransportAPI::NexusTransport_GetTempo );
pythonModule.def( "set_loop_enabled", &NexusTransportAPI::NexusTransport_SetLoopEnabled, python::arg( "enable" ) );
pythonModule.def( "get_state", &NexusTransportAPI::NexusTransport_GetState );
SCRIPTING_API_END
