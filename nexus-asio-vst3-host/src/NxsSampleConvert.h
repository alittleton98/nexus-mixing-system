// =================================================================================================
// NxsSampleConvert.h
// -------------------------------------------------------------------------------------------------
// Converts between an ASIO channel buffer (whatever native sample format the driver uses) and the
// 32-bit float buffers that VST3 plugins process (ProcessSetup::symbolicSampleSize = kSample32).
//
// WHY THIS EXISTS
// ---------------
// The main project's buffer switch simply memcpy()s input -> output, which works for a pass-through
// no matter what the sample format is. A plugin, however, must receive float samples in [-1, +1].
// Many ASIO drivers (including VB-Audio's VASIO devices) deliver ASIOSTInt32LSB rather than float,
// so the samples have to be converted on the way into and out of the plugin.
//
// SUPPORTED FORMATS
// -----------------
// Only the little-endian ("LSB") formats are handled. Windows only runs on little-endian CPUs and no
// Windows ASIO driver in practice reports big-endian ("MSB") buffers. IsSupportedSampleType() lets
// the caller detect anything else up front and fall back to a raw pass-through for that channel.
//
// REAL-TIME SAFETY
// ----------------
// Every function here is called from the ASIO buffer switch (the real-time audio thread). They do
// no allocation, no locking, no logging and no system calls: just a loop over the samples.
// =================================================================================================
#pragma once

#include "asio.h" // ASIOSampleType and the ASIOST* constants

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace nxs
{
	// ---------------------------------------------------------------------------------------------
	// Size in bytes of ONE sample of the given ASIO format, or 0 if the format is not supported here.
	// (Same table as NexusSoundEngineCallbacks::GetBytesPerSample in the main project, restricted to
	// the formats this host can convert.)
	// ---------------------------------------------------------------------------------------------
	inline std::size_t BytesPerSample( ASIOSampleType type )
	{
		switch( type )
		{
			case ASIOSTInt16LSB:   return 2;
			case ASIOSTInt24LSB:   return 3; // packed 3-byte samples
			case ASIOSTInt32LSB:   return 4;
			case ASIOSTInt32LSB16: return 4; // 32-bit container, 16 significant bits (right aligned)
			case ASIOSTInt32LSB18: return 4; // 32-bit container, 18 significant bits
			case ASIOSTInt32LSB20: return 4; // 32-bit container, 20 significant bits
			case ASIOSTInt32LSB24: return 4; // 32-bit container, 24 significant bits
			case ASIOSTFloat32LSB: return 4;
			case ASIOSTFloat64LSB: return 8;
			default:               return 0;
		}
	}

	// True when ToFloat/FromFloat can handle this format.
	inline bool IsSupportedSampleType( ASIOSampleType type ) { return BytesPerSample( type ) != 0; }

	// Human readable name of a format, for start-up logging only.
	inline const char* SampleTypeName( ASIOSampleType type )
	{
		switch( type )
		{
			case ASIOSTInt16LSB:   return "Int16LSB";
			case ASIOSTInt24LSB:   return "Int24LSB";
			case ASIOSTInt32LSB:   return "Int32LSB";
			case ASIOSTInt32LSB16: return "Int32LSB16";
			case ASIOSTInt32LSB18: return "Int32LSB18";
			case ASIOSTInt32LSB20: return "Int32LSB20";
			case ASIOSTInt32LSB24: return "Int32LSB24";
			case ASIOSTFloat32LSB: return "Float32LSB";
			case ASIOSTFloat64LSB: return "Float64LSB";
			default:               return "Unsupported (MSB/DSD/other)";
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Number of significant bits of an integer format. Used to compute the integer <-> float scale.
	// e.g. Int32LSB24 stores a 24-bit value in a 32-bit word, so full scale is 2^23, not 2^31.
	// ---------------------------------------------------------------------------------------------
	inline int SignificantBits( ASIOSampleType type )
	{
		switch( type )
		{
			case ASIOSTInt16LSB:   return 16;
			case ASIOSTInt24LSB:   return 24;
			case ASIOSTInt32LSB:   return 32;
			case ASIOSTInt32LSB16: return 16;
			case ASIOSTInt32LSB18: return 18;
			case ASIOSTInt32LSB20: return 20;
			case ASIOSTInt32LSB24: return 24;
			default:               return 0; // float formats: not applicable
		}
	}

	// ---------------------------------------------------------------------------------------------
	// ASIO buffer (native format)  ->  float buffer in [-1, +1]
	//
	//   source     : the ASIO channel buffer (bufferInfos[i].buffers[doubleBufferIndex])
	//   type       : that channel's ASIOChannelInfo::type
	//   destination: 'frames' floats owned by the channel strip
	//   frames     : the ASIO buffer size in samples
	//
	// Returns false (and writes silence) for unsupported formats.
	// ---------------------------------------------------------------------------------------------
	inline bool ToFloat( const void* source, ASIOSampleType type, float* destination, long frames )
	{
		switch( type )
		{
			case ASIOSTFloat32LSB:
			{
				// Already the right format: a straight copy.
				std::memcpy( destination, source, static_cast< std::size_t >( frames ) * sizeof( float ) );
				return true;
			}
			case ASIOSTFloat64LSB:
			{
				const double* in = static_cast< const double* >( source );
				for( long i = 0; i < frames; ++i )
					destination[ i ] = static_cast< float >( in[ i ] );
				return true;
			}
			case ASIOSTInt16LSB:
			{
				const int16_t* in = static_cast< const int16_t* >( source );
				constexpr float scale = 1.0f / 32768.0f; // 2^15
				for( long i = 0; i < frames; ++i )
					destination[ i ] = static_cast< float >( in[ i ] ) * scale;
				return true;
			}
			case ASIOSTInt24LSB:
			{
				// Packed little-endian 3-byte samples: assemble into the top 24 bits of an int32 so the
				// sign bit lands in bit 31, then scale by 2^31 (equivalent to value/2^23).
				const uint8_t* in = static_cast< const uint8_t* >( source );
				constexpr float scale = 1.0f / 2147483648.0f; // 2^31
				for( long i = 0; i < frames; ++i, in += 3 )
				{
					const int32_t value = static_cast< int32_t >(
						( static_cast< uint32_t >( in[ 0 ] ) << 8 ) |
						( static_cast< uint32_t >( in[ 1 ] ) << 16 ) |
						( static_cast< uint32_t >( in[ 2 ] ) << 24 ) );
					destination[ i ] = static_cast< float >( value ) * scale;
				}
				return true;
			}
			case ASIOSTInt32LSB:
			case ASIOSTInt32LSB16:
			case ASIOSTInt32LSB18:
			case ASIOSTInt32LSB20:
			case ASIOSTInt32LSB24:
			{
				// 32-bit containers. For the "LSBnn" variants the value is right aligned (and sign
				// extended), so full scale is 2^(bits-1). Computed in double for exactness at 32 bits.
				const int32_t* in = static_cast< const int32_t* >( source );
				const double scale = 1.0 / static_cast< double >( 1ull << ( SignificantBits( type ) - 1 ) );
				for( long i = 0; i < frames; ++i )
					destination[ i ] = static_cast< float >( static_cast< double >( in[ i ] ) * scale );
				return true;
			}
			default:
				std::fill( destination, destination + frames, 0.0f );
				return false;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// float buffer  ->  ASIO buffer (native format)
	//
	// Values are clamped to [-1, +1] before conversion to an integer format, so a plugin that
	// overshoots (e.g. heavy EQ boost) clips cleanly instead of wrapping around to the opposite sign.
	// Float formats are written unclamped, as float ASIO devices accept > 0 dBFS values.
	//
	// Returns false (and leaves the destination untouched) for unsupported formats.
	// ---------------------------------------------------------------------------------------------
	inline bool FromFloat( const float* source, void* destination, ASIOSampleType type, long frames )
	{
		switch( type )
		{
			case ASIOSTFloat32LSB:
			{
				std::memcpy( destination, source, static_cast< std::size_t >( frames ) * sizeof( float ) );
				return true;
			}
			case ASIOSTFloat64LSB:
			{
				double* out = static_cast< double* >( destination );
				for( long i = 0; i < frames; ++i )
					out[ i ] = static_cast< double >( source[ i ] );
				return true;
			}
			case ASIOSTInt16LSB:
			{
				int16_t* out = static_cast< int16_t* >( destination );
				for( long i = 0; i < frames; ++i )
				{
					const float clamped = std::clamp( source[ i ], -1.0f, 1.0f );
					// 32767 (not 32768) so +1.0 maps to the max positive value without overflowing.
					out[ i ] = static_cast< int16_t >( clamped * 32767.0f );
				}
				return true;
			}
			case ASIOSTInt24LSB:
			{
				uint8_t* out = static_cast< uint8_t* >( destination );
				for( long i = 0; i < frames; ++i, out += 3 )
				{
					const double clamped = std::clamp( static_cast< double >( source[ i ] ), -1.0, 1.0 );
					const int32_t value = static_cast< int32_t >( clamped * 8388607.0 ); // 2^23 - 1
					out[ 0 ] = static_cast< uint8_t >( value & 0xFF );
					out[ 1 ] = static_cast< uint8_t >( ( value >> 8 ) & 0xFF );
					out[ 2 ] = static_cast< uint8_t >( ( value >> 16 ) & 0xFF );
				}
				return true;
			}
			case ASIOSTInt32LSB:
			case ASIOSTInt32LSB16:
			case ASIOSTInt32LSB18:
			case ASIOSTInt32LSB20:
			case ASIOSTInt32LSB24:
			{
				int32_t* out = static_cast< int32_t* >( destination );
				// Max positive value for the significant bit count, e.g. 2^31-1 for Int32LSB.
				const double maxValue = static_cast< double >( ( 1ull << ( SignificantBits( type ) - 1 ) ) - 1 );
				for( long i = 0; i < frames; ++i )
				{
					const double clamped = std::clamp( static_cast< double >( source[ i ] ), -1.0, 1.0 );
					out[ i ] = static_cast< int32_t >( clamped * maxValue );
				}
				return true;
			}
			default:
				return false;
		}
	}
}
