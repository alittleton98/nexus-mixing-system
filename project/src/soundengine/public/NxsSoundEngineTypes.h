#pragma once
#include "common.h"

/*--- ENUMS ---*/
enum class TickPhase : uint8_t
{
	NONE = 0,			// No tick; the sound engine is not updated

	PRE_DSP = 1,		// The sound engine is updated before the DSP processing (bufferSwitchTimeInfo() / bufferSwitch()).
	POST_DSP = 2,		// The sound engine is updated after the DSP processing (bufferSwitchTimeInfo() / bufferSwitch()).

	PRE_RENDER = 4,		// Runs Tick jobs 
	POST_RENDER = 8,	// The sound engine is updated after the interactive sound engine has done its work

};

enum class EChannelConfiguration : unsigned short
{
	MONO = 1,
	STEREO = 2,
	QUAD = 4,
	SURROUND = 6,
	SURROUND_REAR = 8,
	ATMOS = 12
};

namespace ChannelStripColors
{
	const int64_t Default_Blue = 0xFF29A3CC;
	const int64_t Default_Green = 0xFF29CC29;
	const int64_t Default_Red = 0xFFCC2929;
	const int64_t Default_Yellow = 0xFFCCC729;
	const int64_t Default_Orange = 0xFFCC6D29;
	const int64_t Default_Purple = 0xFF8E29CC;
}