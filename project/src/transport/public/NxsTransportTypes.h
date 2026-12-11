#pragma once
#include <cstdint>
#include "common.h"

/*--- ENUMS ---*/
enum class ETransportState : uint8_t
{
	STOPPED = 0,		// Playhead is parked. Engines are idle
	PLAYING = 1,		// Playhead is advancing at the shuttle speed (1.0 by default)
	PAUSED = 2,			// Playhead is held at its current position. Engines keep their voices/frames ready
	RECORDING = 3,		// Playing with one or more armed tracks capturing input
	FAST_FORWARDING = 4,// Playhead is advancing faster than real time
	REWINDING = 5,		// Playhead is moving backwards
	SCRUBBING = 6		// Playhead is being dragged by the user / a control surface jog wheel
};

enum class ETimeFormat : uint8_t
{
	SAMPLES = 0,
	SECONDS = 1,
	BARS_BEATS = 2,
	TIMECODE = 3
};

enum class ETimecodeFrameRate : uint8_t
{
	FPS_23_976 = 0,
	FPS_24 = 1,
	FPS_25 = 2,
	FPS_29_97_DF = 3,	// Drop frame
	FPS_29_97_NDF = 4,	// Non drop frame
	FPS_30 = 5,
	FPS_50 = 6,
	FPS_59_94 = 7,
	FPS_60 = 8
};

enum class ETransportSyncSource : uint8_t
{
	INTERNAL = 0,		// Transport is the clock master
	MIDI_CLOCK = 1,
	MTC = 2,			// MIDI Time Code
	LTC = 3,			// Linear Time Code
	NETWORK = 4			// Slaved to a remote Nexus server / client clock
};

enum class ETrackMediaType : uint8_t
{
	AUDIO = 0,			// Dispatched to the sound engine
	VIDEO = 1,			// Dispatched to the video engine
	MIDI = 2,
	AUTOMATION = 3
};

/*--- TYPES ---*/
using NxsTrackID = uint32_t;
using NxsMarkerID = uint32_t;
using NxsTransportCallbackID = uint32_t;
#define NXS_INVALID_TRACK_ID ((NxsTrackID)0)
#define NXS_INVALID_MARKER_ID ((NxsMarkerID)0)
#define NXS_INVALID_TRANSPORT_CALLBACK_ID ((NxsTransportCallbackID)0)

struct NxsTimeSignature
{
	uint16_t Numerator = 4;
	uint16_t Denominator = 4;
};

// Musical position. Bars and beats are 1 based, ticks are 0 based
struct NxsMusicalPosition
{
	int32_t Bar = 1;
	int32_t Beat = 1;
	int32_t Tick = 0;
};

struct NxsTimecode
{
	int32_t Hours = 0;
	int32_t Minutes = 0;
	int32_t Seconds = 0;
	int32_t Frames = 0;
	int32_t SubFrames = 0;
	ETimecodeFrameRate FrameRate = ETimecodeFrameRate::FPS_24;
};

// A tempo / meter change that takes effect at SamplePosition
struct NxsTempoEvent
{
	int64_t SamplePosition = 0;
	double BeatsPerMinute = 120.0;
	NxsTimeSignature TimeSignature;
};

struct NxsMarker
{
	NxsMarkerID MarkerID = NXS_INVALID_MARKER_ID;
	string Name = "";
	int64_t SamplePosition = 0;
	int64_t Color = 0xFF29A3CC;
};

// Used for both the loop and the punch in/out range. End is exclusive
struct NxsTransportRegion
{
	int64_t StartSample = 0;
	int64_t EndSample = 0;
	bool bEnabled = false;
};

// A linear track the transport plays back. Media is resolved by the engine the track type dispatches to
struct NxsTransportTrack
{
	NxsTrackID TrackID = NXS_INVALID_TRACK_ID;
	string Name = "";
	ETrackMediaType MediaType = ETrackMediaType::AUDIO;
	string MediaPath = "";
	int64_t StartSample = 0;		// Timeline position the media starts at
	int64_t MediaOffsetSample = 0;	// Offset into the media the playback starts from
	int64_t LengthSamples = 0;
	bool bArmed = false;
	bool bMuted = false;
	bool bSoloed = false;
};
