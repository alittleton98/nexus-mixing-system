// =================================================================================================
// NxsCommon.h
// -------------------------------------------------------------------------------------------------
// Small shared helpers for the standalone ASIO / VST3 host:
//
//   * Timestamped logging (same "[HH:MM:SS.mmm] " format as nexus_util::PrintLog in the main
//     project's src/common.h, so logs from both programs look alike).
//   * Environment variable helpers used to read the host's configuration at run time.
//
// This header deliberately does NOT include the main project's common.h: that header drags in
// pybind/script-module concepts that this lightweight host does not use.
// =================================================================================================
#pragma once

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <optional>
#include <string>

// DEBUG_CONFIG is defined to 1 for Debug builds and 0 for Release builds by CMakeLists.txt.
// Fall back to 0 if this header is ever compiled outside of that build.
#ifndef DEBUG_CONFIG
#define DEBUG_CONFIG 0
#endif

namespace nxs
{
	// ---------------------------------------------------------------------------------------------
	// Returns the local wall-clock time formatted for the start of a log line, e.g. "[14:03:27.512] ".
	// ---------------------------------------------------------------------------------------------
	inline std::string LogTimestamp()
	{
		const auto now = std::chrono::system_clock::now();
		const std::time_t time = std::chrono::system_clock::to_time_t( now );
		const long long milliseconds =
			std::chrono::duration_cast< std::chrono::milliseconds >( now.time_since_epoch() ).count() % 1000;

		std::tm localTime{};
		localtime_s( &localTime, &time ); // Windows-only project, so the MS-secure variant is fine.

		char buffer[ 32 ];
		std::snprintf( buffer, sizeof( buffer ), "[%02d:%02d:%02d.%03lld] ",
					   localTime.tm_hour, localTime.tm_min, localTime.tm_sec, milliseconds );
		return buffer;
	}

	// ---------------------------------------------------------------------------------------------
	// printf-style logging with a timestamp prefix and a trailing newline.
	//
	// The whole line is formatted into one string first and written with a single fputs() call, so
	// lines written from different threads (main thread vs. ASIO callback thread) do not interleave
	// character-by-character.
	//
	// IMPORTANT: this allocates memory, so it must NOT be called from inside the ASIO buffer switch
	// (the real-time audio thread). The audio path only sets counters/flags; the main thread reports.
	// ---------------------------------------------------------------------------------------------
	inline void Log( FILE* stream, const char* level, const char* format, ... )
	{
		std::string line = LogTimestamp();
		line += level;

		va_list args;
		va_start( args, format );
		va_list argsCopy;
		va_copy( argsCopy, args );
		const int length = std::vsnprintf( nullptr, 0, format, argsCopy ); // measure first
		va_end( argsCopy );
		if( length > 0 )
		{
			const std::size_t prefixLength = line.size();
			line.resize( prefixLength + static_cast< std::size_t >( length ) + 1 );
			std::vsnprintf( line.data() + prefixLength, static_cast< std::size_t >( length ) + 1, format, args );
			line.resize( prefixLength + static_cast< std::size_t >( length ) ); // drop the '\0'
		}
		va_end( args );

		line += '\n';
		std::fputs( line.c_str(), stream );
		std::fflush( stream );
	}

	// ---------------------------------------------------------------------------------------------
	// Reads an environment variable. Returns std::nullopt when it is unset OR set to an empty string,
	// so callers can treat "empty" the same as "not provided".
	// ---------------------------------------------------------------------------------------------
	inline std::optional<std::string> GetEnv( const char* name )
	{
		// Plain std::getenv: works on MSVC and MinGW alike (MSVC's "unsafe" warning for it is silenced
		// by _CRT_SECURE_NO_WARNINGS in CMakeLists.txt). The value is copied immediately, and this is
		// only called from the main thread during start-up, so getenv's static buffer is not an issue.
		const char* value = std::getenv( name );
		if( value == nullptr || value[ 0 ] == '\0' )
			return std::nullopt;
		return std::string( value );
	}
}

// -------------------------------------------------------------------------------------------------
// Logging macros.
//   NXS_LOG    - always printed (stdout). Used for the important milestones of start-up/shut-down.
//   NXS_VERBOSE- printed only in Debug builds (DEBUG_CONFIG=1). Used for per-channel detail.
//   NXS_WARN   - always printed (stdout), prefixed with WARNING.
//   NXS_ERROR  - always printed (stderr), prefixed with ERROR. Never asserts: this is a test tool
//                and it is more useful to report and keep going/exit cleanly than to abort.
// -------------------------------------------------------------------------------------------------
#define NXS_LOG( ... )     ::nxs::Log( stdout, "", __VA_ARGS__ )
#define NXS_WARN( ... )    ::nxs::Log( stdout, "WARNING | ", __VA_ARGS__ )
#define NXS_ERROR( ... )   ::nxs::Log( stderr, "ERROR | ", __VA_ARGS__ )
#if DEBUG_CONFIG
#define NXS_VERBOSE( ... ) ::nxs::Log( stdout, "", __VA_ARGS__ )
#else
#define NXS_VERBOSE( ... ) ( ( void )0 )
#endif
