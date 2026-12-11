/*
Primary linear timing management system for the Nexus Mixing System. Owns the playhead, tempo map, loop/punch regions,
markers and the linear tracks. The transport converts its timeline into engine calls: audio tracks are dispatched
to the sound engine and video tracks to the video engine.
Transport jobs are run on their own thread and are not always running
*/
#pragma once
#include "common.h"
#include "common/public/NexusCommon.h"
#include "NxsTransportTypes.h"

#ifndef NEXUSTRANSPORT_API
#ifdef NEXUS_TRANSPORT_STATIC
#define NEXUSTRANSPORT_API
#elif defined(NEXUS_TRANSPORT_EXPORT)
#define NEXUSTRANSPORT_API __declspec(dllexport)
#else
#define NEXUSTRANSPORT_API __declspec(dllimport)
#endif
#endif

#define NXS_TRANSPORT_DEFAULT_SAMPLERATE 48000
#define NXS_TRANSPORT_DEFAULT_TEMPO 120.0
#define NXS_TRANSPORT_TICKS_PER_BEAT 960

class NexusSoundEngine;
class NexusVideoEngine;

using NxsTransportStateCallback = function<void( ETransportState PreviousState, ETransportState NewState )>;

class NEXUSTRANSPORT_API NexusTransport : public NexusScriptModule
{
public:
	NexusTransport();
	~NexusTransport();
	static NexusTransport globalTransport;
	static NexusTransport* Get() { return &NexusTransport::globalTransport; };

public:
	// Initialize the transport and its timing thread. Returns true if successful, false if failed
	bool InitializeTransport();
	bool ShutdownTransport();
	bool IsInitialized() const { return m_bInitialized; }

	// Initialize the script module. Returns true if successful, false if failed
	bool InitializeScriptModule() override;
	bool ShutdownScriptModule() override;

	// Engines the transport drives. Unbound engines are skipped when dispatching
	bool BindSoundEngine( NexusSoundEngine* SoundEngine );
	bool UnbindSoundEngine();
	bool BindVideoEngine( NexusVideoEngine* VideoEngine );
	bool UnbindVideoEngine();
	bool HasSoundEngine() const;
	bool HasVideoEngine() const;

	// Transport Thread and Timekeeping
public:
	bool StartTransportThread();
	bool StopTransportThread();
	bool IsTransportThreadRunning() const;
	// Advances the playhead by DeltaSeconds (scaled by the shuttle speed) and dispatches the upcoming window to the engines
	bool Tick( double DeltaSeconds );

	// Playback controls
public:
	bool Play();
	bool Stop();
	bool Pause();
	bool TogglePlayPause();
	bool Record();
	bool StopRecording();
	bool Rewind( double Speed = 2.0 );
	bool FastForward( double Speed = 2.0 );
	// Jog / scrub the playhead to a position without starting playback
	bool Scrub( int64_t SamplePosition );
	// Variable speed playback. Negative values play backwards
	bool SetShuttleSpeed( double Speed );
	double GetShuttleSpeed() const;
	// Locate to the start of the session
	bool ReturnToZero();
	// Locate to the end of the last track
	bool GoToEnd();
	// When enabled, stopping returns the playhead to where playback last started
	bool SetReturnToStartOnStop( bool bEnable );
	bool IsReturnToStartOnStopEnabled() const;

	// State
public:
	ETransportState GetState() const;
	bool IsPlaying() const;
	bool IsPaused() const;
	bool IsStopped() const;
	bool IsRecording() const;

	// Playhead position
public:
	bool SetPositionSamples( int64_t SamplePosition );
	bool SetPositionSeconds( double Seconds );
	bool SetPositionMusical( const NxsMusicalPosition& Position );
	bool SetPositionTimecode( const NxsTimecode& Timecode );
	int64_t GetPositionSamples() const;
	double GetPositionSeconds() const;
	NxsMusicalPosition GetPositionMusical() const;
	NxsTimecode GetPositionTimecode() const;
	// Moves the playhead relative to its current position
	bool Nudge( int64_t SampleOffset );
	bool NudgeBeats( double Beats );

	// Tempo map and meter
public:
	bool SetTempo( double BeatsPerMinute );
	double GetTempo() const;
	double GetTempoAtPosition( int64_t SamplePosition ) const;
	bool SetTimeSignature( const NxsTimeSignature& TimeSignature );
	NxsTimeSignature GetTimeSignature() const;
	NxsTimeSignature GetTimeSignatureAtPosition( int64_t SamplePosition ) const;
	bool AddTempoEvent( const NxsTempoEvent& TempoEvent );
	bool RemoveTempoEvent( int64_t SamplePosition );
	bool ClearTempoMap();
	const vector<NxsTempoEvent>& GetTempoMap() const;
	bool TapTempo();

	// Loop and punch regions
public:
	bool SetLoopRegion( int64_t StartSample, int64_t EndSample );
	NxsTransportRegion GetLoopRegion() const;
	bool SetLoopEnabled( bool bEnable );
	bool IsLoopEnabled() const;
	bool SetPunchRegion( int64_t StartSample, int64_t EndSample );
	NxsTransportRegion GetPunchRegion() const;
	bool SetPunchEnabled( bool bEnable );
	bool IsPunchEnabled() const;

	// Markers
public:
	NxsMarkerID AddMarker( const string& Name, int64_t SamplePosition );
	bool RemoveMarker( NxsMarkerID MarkerID );
	bool RenameMarker( NxsMarkerID MarkerID, const string& Name );
	bool MoveMarker( NxsMarkerID MarkerID, int64_t SamplePosition );
	bool ClearMarkers();
	bool GoToMarker( NxsMarkerID MarkerID );
	bool GoToNextMarker();
	bool GoToPreviousMarker();
	const vector<NxsMarker>& GetMarkers() const;

	// Metronome, count in and pre/post roll
public:
	bool SetMetronomeEnabled( bool bEnable );
	bool IsMetronomeEnabled() const;
	bool SetCountInEnabled( bool bEnable );
	bool IsCountInEnabled() const;
	bool SetCountInBars( int32_t Bars );
	int32_t GetCountInBars() const;
	bool SetPreRollSeconds( double Seconds );
	double GetPreRollSeconds() const;
	bool SetPostRollSeconds( double Seconds );
	double GetPostRollSeconds() const;

	// Clock and synchronization
public:
	bool SetSampleRate( double SampleRate );
	double GetSampleRate() const;
	bool SetTimecodeFrameRate( ETimecodeFrameRate FrameRate );
	ETimecodeFrameRate GetTimecodeFrameRate() const;
	bool SetSyncSource( ETransportSyncSource SyncSource );
	ETransportSyncSource GetSyncSource() const;
	bool IsLockedToSyncSource() const;
	// Offset applied to the timeline when displaying / chasing timecode (e.g. a session starting at 01:00:00:00)
	bool SetTimecodeOffset( const NxsTimecode& Offset );
	NxsTimecode GetTimecodeOffset() const;

	// Tracks
public:
	NxsTrackID AddTrack( const string& Name, ETrackMediaType MediaType, const string& MediaPath = "", int64_t StartSample = 0 );
	bool RemoveTrack( NxsTrackID TrackID );
	bool ClearTracks();
	NxsTransportTrack* GetTrack( NxsTrackID TrackID );
	const vector<NxsTransportTrack>& GetTracks() const;
	size_t GetTrackCount() const;
	bool MoveTrack( NxsTrackID TrackID, int64_t StartSample );
	bool SetTrackArmed( NxsTrackID TrackID, bool bArmed );
	bool SetTrackMuted( NxsTrackID TrackID, bool bMuted );
	bool SetTrackSoloed( NxsTrackID TrackID, bool bSoloed );
	// Sample position of the end of the last track
	int64_t GetSessionLengthSamples() const;

	// Time conversion
public:
	double SamplesToSeconds( int64_t Samples ) const;
	int64_t SecondsToSamples( double Seconds ) const;
	NxsMusicalPosition SamplesToMusical( int64_t Samples ) const;
	int64_t MusicalToSamples( const NxsMusicalPosition& Position ) const;
	NxsTimecode SamplesToTimecode( int64_t Samples ) const;
	int64_t TimecodeToSamples( const NxsTimecode& Timecode ) const;
	string FormatPosition( int64_t Samples, ETimeFormat Format ) const;

	// Callbacks
public:
	NxsTransportCallbackID RegisterStateCallback( NxsTransportStateCallback Callback );
	bool UnregisterStateCallback( NxsTransportCallbackID CallbackID );

	// Engine dispatch. The transport translates its timeline into sound / video engine calls
private:
	bool DispatchPlayToEngines();
	bool DispatchStopToEngines();
	bool DispatchPauseToEngines();
	bool DispatchResumeToEngines();
	bool DispatchLocateToEngines( int64_t SamplePosition );
	bool DispatchTempoToEngines( double BeatsPerMinute );
	bool DispatchPlaybackRateToEngines( double Speed );
	// Starts / stops the media of every track that intersects [StartSample, EndSample)
	bool ScheduleTrackEvents( int64_t StartSample, int64_t EndSample );
	bool ScheduleAudioTrack( const NxsTransportTrack& Track, int64_t StartSample, int64_t EndSample );
	bool ScheduleVideoTrack( const NxsTransportTrack& Track, int64_t StartSample, int64_t EndSample );
	bool HandleLoopWrap();
	bool SetState( ETransportState NewState );
	bool NotifyStateChanged( ETransportState PreviousState, ETransportState NewState );

private:
	atomic<bool> m_bInitialized = false;
	atomic<ETransportState> m_State = ETransportState::STOPPED;
	atomic<int64_t> m_PositionSamples = 0;
	int64_t m_PlayStartSamples = 0;
	double m_ShuttleSpeed = 1.0;
	double m_SampleRate = NXS_TRANSPORT_DEFAULT_SAMPLERATE;
	bool m_bReturnToStartOnStop = false;

	double m_Tempo = NXS_TRANSPORT_DEFAULT_TEMPO;
	NxsTimeSignature m_TimeSignature;
	vector<NxsTempoEvent> m_TempoMap;

	NxsTransportRegion m_LoopRegion;
	NxsTransportRegion m_PunchRegion;

	vector<NxsMarker> m_Markers;
	NxsMarkerID m_NextMarkerID = 1;

	bool m_bMetronomeEnabled = false;
	bool m_bCountInEnabled = false;
	int32_t m_CountInBars = 1;
	double m_PreRollSeconds = 0.0;
	double m_PostRollSeconds = 0.0;

	ETimecodeFrameRate m_TimecodeFrameRate = ETimecodeFrameRate::FPS_24;
	ETransportSyncSource m_SyncSource = ETransportSyncSource::INTERNAL;
	NxsTimecode m_TimecodeOffset;

	vector<NxsTransportTrack> m_Tracks;
	NxsTrackID m_NextTrackID = 1;

	NexusSoundEngine* m_SoundEngine = nullptr;
	NexusVideoEngine* m_VideoEngine = nullptr;

	mutex m_CallbackMutex;
	map<NxsTransportCallbackID, NxsTransportStateCallback> m_StateCallbacks;
	NxsTransportCallbackID m_NextCallbackID = 1;

	// Threads
	mutex m_TransportMutex;
	thread m_TransportThread;
	atomic<bool> m_bTransportThreadRunning = false;
};

MODULE_API_START( NexusTransportAPI );
APPLICATION_API_START;
// Application will init the transport
bool NEXUSTRANSPORT_API NexusTransport_InitializeTransport();
// Application will tear down the transport
bool NEXUSTRANSPORT_API NexusTransport_FinalizeTransport();
bool NEXUSTRANSPORT_API NexusTransport_Play();
bool NEXUSTRANSPORT_API NexusTransport_Stop();
bool NEXUSTRANSPORT_API NexusTransport_Pause();
bool NEXUSTRANSPORT_API NexusTransport_Record();
bool NEXUSTRANSPORT_API NexusTransport_ReturnToZero();
bool NEXUSTRANSPORT_API NexusTransport_SetPositionSeconds( double Seconds );
double NEXUSTRANSPORT_API NexusTransport_GetPositionSeconds();
bool NEXUSTRANSPORT_API NexusTransport_SetTempo( double BeatsPerMinute );
double NEXUSTRANSPORT_API NexusTransport_GetTempo();
bool NEXUSTRANSPORT_API NexusTransport_SetLoopEnabled( bool bEnable );
uint8_t NEXUSTRANSPORT_API NexusTransport_GetState();
APPLICATION_API_END;
MODULE_API_END;
