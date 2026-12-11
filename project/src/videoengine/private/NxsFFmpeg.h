/*
FFmpeg is the decoding foundation of the video engine. Kept private to the module so FFmpeg never appears in its public headers.
	libavformat		- container demuxing (mp4, mov, mkv, mxf...) and seeking
	libavcodec		- video decoding, including hardware decoders (D3D11VA / DXVA2 on Windows, VAAPI / VDPAU on Linux)
	libswscale		- pixel format conversion and scaling into EVideoPixelFormat
	libswresample	- embedded audio resampling before it is handed to the sound engine
	libavutil		- frames, rational time bases, hardware device contexts
*/
#pragma once

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/hwcontext.h>
}
