#pragma once
#include <cstdint>
#include "common.h"

/*--- ENUMS ---*/
enum class EVideoPixelFormat : uint8_t
{
	UNKNOWN = 0,
	RGBA8 = 1,
	BGRA8 = 2,
	NV12 = 3,
	YUV420P = 4,
	YUV422P10 = 5,
	RGBA16F = 6
};

enum class EVideoScalingMode : uint8_t
{
	FIT = 0,			// Letterbox / pillarbox to preserve the aspect ratio
	FILL = 1,			// Crop to fill the output while preserving the aspect ratio
	STRETCH = 2,		// Ignore the aspect ratio
	NATIVE = 3			// 1:1 pixels, centered
};

enum class EVideoPlaybackState : uint8_t
{
	STOPPED = 0,
	PLAYING = 1,
	PAUSED = 2,
	BUFFERING = 3,		// Waiting on the decoder to fill the frame queue
	FINISHED = 4
};

enum class EVideoActionType : uint8_t
{
	STOP = 0,
	PAUSE = 1,
	RESUME = 2
};

/*--- TYPES ---*/
using NxsVideoClipID = uint32_t;		// A loaded video file (analogous to a SoundBank / media in the sound engine)
using NxsVideoPlayingID = uint32_t;		// A playing instance of a clip (analogous to AkPlayingID)
using NxsVideoOutputID = uint32_t;		// A render target / display (analogous to AkOutputDeviceID)
#define NXS_INVALID_VIDEO_CLIP_ID ((NxsVideoClipID)0)
#define NXS_INVALID_VIDEO_PLAYING_ID ((NxsVideoPlayingID)0)
#define NXS_INVALID_VIDEO_OUTPUT_ID ((NxsVideoOutputID)0)

struct NxsVideoStreamInfo
{
	int32_t Width = 0;
	int32_t Height = 0;
	double FrameRate = 0.0;
	int64_t FrameCount = 0;
	double DurationSeconds = 0.0;
	EVideoPixelFormat PixelFormat = EVideoPixelFormat::UNKNOWN;
	string Codec = "";
	bool bHasAudio = false;		// Embedded audio is routed to the sound engine, never played by the video engine
};

// A decoded frame. Data is owned by the video engine and is only valid until the next frame is presented
struct NxsVideoFrame
{
	int32_t Width = 0;
	int32_t Height = 0;
	int32_t Stride = 0;
	EVideoPixelFormat PixelFormat = EVideoPixelFormat::UNKNOWN;
	int64_t FrameIndex = 0;
	double PresentationTimeSeconds = 0.0;
	const void* Data = nullptr;
};

struct NxsVideoOutputSettings
{
	int32_t Width = 1920;
	int32_t Height = 1080;
	double RefreshRate = 60.0;
	EVideoPixelFormat PixelFormat = EVideoPixelFormat::BGRA8;
	EVideoScalingMode ScalingMode = EVideoScalingMode::FIT;
	bool bVSync = true;
	bool bFullscreen = false;
	void* NativeWindowHandle = nullptr;	// HWND on Windows, X11 Window / wl_surface on Linux
};

// Per playing ID compositing state. Higher layers are drawn on top
struct NxsVideoLayerSettings
{
	int32_t Layer = 0;
	float Opacity = 1.0f;
	bool bVisible = true;
	float PositionX = 0.0f;
	float PositionY = 0.0f;
	float ScaleX = 1.0f;
	float ScaleY = 1.0f;
	float Rotation = 0.0f;
};

using NxsVideoFrameCallbackFunc = function<void( NxsVideoPlayingID PlayingID, const NxsVideoFrame& Frame )>;
using NxsVideoEndCallbackFunc = function<void( NxsVideoPlayingID PlayingID )>;
