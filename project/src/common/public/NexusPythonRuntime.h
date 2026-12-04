#pragma once
// Starts the embedded interpreter from the Python bundled in <exe dir>/python (see nms_python in CMakeLists.txt).
// Include this last in a .cpp: it pulls in <windows.h> on Windows.
#include "NexusCommon.h"
#include <filesystem>
#if NEXUS_PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifndef NMS_PYTHON_HOME_REL
#define NMS_PYTHON_HOME_REL "python"
#endif

inline filesystem::path NexusExecutableDirectory()
{
#if NEXUS_PLATFORM_WINDOWS
	wchar_t buffer[ MAX_PATH ];
	const DWORD length = GetModuleFileNameW( nullptr, buffer, MAX_PATH );
	return filesystem::path( wstring( buffer, length ) ).parent_path();
#else
	return filesystem::canonical( "/proc/self/exe" ).parent_path();
#endif
}

inline void NexusInitializePythonInterpreter()
{
	PyConfig config;
	// Isolated: ignore PYTHONHOME/PYTHONPATH and the user's site-packages on this machine
	PyConfig_InitIsolatedConfig( &config );
	const filesystem::path home = NexusExecutableDirectory() / NMS_PYTHON_HOME_REL;
	if( filesystem::exists( home ) )
	{
#if NEXUS_PLATFORM_WINDOWS
		PyConfig_SetString( &config, &config.home, home.wstring().c_str() );
#else
		PyConfig_SetBytesString( &config, &config.home, home.string().c_str() );
#endif
	}
	python::initialize_interpreter( &config ); // takes ownership of config, throws on failure
}
