#include "NexusCore.h"
#include <filesystem>
#include <cstdio>
#include <iostream>
#include "NexusPythonRuntime.h"


NexusCore NexusCore::globalCore;

// Initialize the core
bool NexusCore::InitializeCore( std::string CoreScriptPath )
{
	if( !std::filesystem::exists( CoreScriptPath ) )
	{
		WARNING_LOG( "No user core script provided. Loading default" );

		if( !std::filesystem::exists( DEFAULT_SCRIPT_PATH ) )
		{
			ERROR_LOG( "No default script available. Cannot initialize" );
			return false;
		}
		else
		{
			CoreScriptPath = DEFAULT_SCRIPT_PATH;
		}
	}
	m_CoreScriptPath = CoreScriptPath;
	NexusInitializePythonInterpreter();
#if NEXUS_PLATFORM_WINDOWS
	// A GUI-subsystem executable has no std handles when Python starts, so sys.stdout/stderr come up as None.
	// Point them at the console so print() and flush() work.
	try
	{
		python::module_ pySys = python::module_::import( "sys" );
		python::module_ pyBuiltins = python::module_::import( "builtins" );
		for( const char* streamName : { "stdout", "stderr" } )
		{
			if( pySys.attr( streamName ).is_none() )
			{
				pySys.attr( streamName ) = pyBuiltins.attr( "open" )( "CONOUT$", "w", python::arg( "buffering" ) = 1, python::arg( "encoding" ) = "utf-8" );
			}
		}
	}
	catch( std::exception& e )
	{
		nexus_util::PrintLog( stderr, "Failed to attach Python stdout/stderr to the console: %s\n", e.what() );
	}
#endif // NEXUS_PLATFORM_WINDOWS
	return true;
}
bool NexusCore::ShutdownCore()
{
	python::finalize_interpreter();

	return true;
}
// Load the user's script module that defines how the core behaves and its setup configuration
bool NexusCore::InitializeScriptModule()
{
	if( m_CoreScriptPath.length() < 1 )
	{
		ERROR_LOG( "No Core script provided. This should at least be the default path" );
		return false;
	}

	START_PYTHON;
	python::module_ machinery;
	python::module_ util;
	python::module_ sys;
	try
	{
		machinery = python::module_::import( "importlib.machinery" );
		util = python::module_::import( "importlib.util" );
		sys = python::module_::import( "sys" );
	}
	catch( std::exception& exception )
	{
		ERROR_LOG( "Failed to load import python modules. Cannot Initialize Script module for Core" );
		return false;
	}

	if( machinery.is_none() || util.is_none() || sys.is_none() )
	{
		ERROR_LOG( "Failed to load import python modules. Cannot Initialize Script module for Core" );
		return false;
	}
	std::string moduleName = nexus_util::GetFileNameWithoutExtension( m_CoreScriptPath );
	std::string adjusted = nexus_util::to_lower( moduleName );
	const char* adjustedModuleName = adjusted.c_str();

	try
	{

		python::object loader = machinery.attr( "SourceFileLoader" )( adjustedModuleName, m_CoreScriptPath );
		python::object spec = util.attr( "spec_from_loader" )( adjustedModuleName, loader );
		m_SelfPythonModule = util.attr( "module_from_spec" )( spec );
		loader.attr( "exec_module" )( m_SelfPythonModule );
	}
	catch( std::exception& exception )
	{
		ERROR_LOG( exception.what() );
		return false;
	}

	if( !SCRIPT_EVENT_RET_VALUE(bool, "OnSanityCheck", m_SelfPythonModule ) )
	{
		WARNING_LOG( "Core python module failed the Sanity Check. Every user script is required to have an OnSanityCheck function that returns true" );
		return false;
	}
	PEEK_PYTHON_LOG;
	END_PYTHON;
	return true;
}
bool NexusCore::ShutdownScriptModule()
{
	return true;
}
// compile the for the core
bool NexusCore::CompileCoreScript()
{
	DISPLAY_LOG( "Hot-Compiling Core Script" );
	if( m_CoreScriptPath.length() < 1 )
	{
		ERROR_LOG( "No Core script provided. This should at least be the default path" );
		return false;
	}

	START_PYTHON;
	python::module_ machinery;
	python::module_ util;
	python::module_ sys;
	try
	{
		machinery = python::module_::import( "importlib.machinery" );
		util = python::module_::import( "importlib.util" );
		sys = python::module_::import( "sys" );
	}
	catch( std::exception& exception )
	{
		ERROR_LOG( "Failed to load import python modules. Cannot Initialize Script module for Core" );
		return false;
	}

	if( machinery.is_none() || util.is_none() || sys.is_none() )
	{
		ERROR_LOG( "Failed to load import python modules. Cannot Initialize Script module for Core" );
		return false;
	}
	std::string moduleName = nexus_util::GetFileNameWithoutExtension( m_CoreScriptPath );
	std::string adjusted = nexus_util::to_lower( moduleName );
	const char* adjustedModuleName = adjusted.c_str();

	try
	{

		python::object loader = machinery.attr( "SourceFileLoader" )( adjustedModuleName, m_CoreScriptPath );
		python::object spec = util.attr( "spec_from_loader" )( adjustedModuleName, loader );
		m_SelfPythonModule = util.attr( "module_from_spec" )( spec );
		loader.attr( "exec_module" )( m_SelfPythonModule );
	}
	catch( std::exception& exception )
	{
		ERROR_LOG( exception.what() );
		return false;
	}

	if (!SCRIPT_EVENT_RET_VALUE(bool, "OnSanityCheck", m_SelfPythonModule ))
	{
		WARNING_LOG("Core python module failed the Sanity Check. Every user script is required to have an OnSanityCheck function that returns true");
		return false;
	}

	END_PYTHON
	PEEK_PYTHON_LOG
	DISPLAY_LOG( "Core script module reloaded compiled successfully" );

	return true;
}

APPLICATION_API_START
bool NexusCore_InitializeCore( const char* pathName )
{
#if DEBUG_CONFIG
	DISPLAY_LOG( "Inititializing core" );
#endif

	NexusCore* core = NexusCore::Get();
	if( !core )
	{
		WARNING_LOG( "NexusCore::Get returned null!" );
		return false;
	}

	if( !core->InitializeCore( pathName ) )
	{
		WARNING_LOG( "NexusCore failed base initialization" );
		return false;
	}

	if( !core->InitializeScriptModule() )
	{
		WARNING_LOG( "NexusCore failed to initialize its script module" );
		return false;
	}
	return true;
}
bool NexusCore_ShutdownCore()
{
	return true;
}
bool NexusCore_CompileCoreScript()
{
	NexusCore* core = NexusCore::Get();
	if( !core )
	{
		WARNING_LOG( "NexusCore::Get returned null!" );
		return false;
	}

	core->CompileCoreScript();
	return true;
}
void NexusCore_AttachConsoleOutput()
{
#if NEXUS_PLATFORM_WINDOWS
	FILE* f;
	freopen_s( &f, "CONOUT$", "w", stdout );
	freopen_s( &f, "CONOUT$", "w", stderr );
#endif

	// Without this, native output can show up late or out of order relative to C# output
	setvbuf( stdout, nullptr, _IONBF, 0 );
	setvbuf( stderr, nullptr, _IONBF, 0 );

	// Reset iostreams in case they were used before the console existed
	std::cout.clear();
	std::cerr.clear();
}
APPLICATION_API_END
SCRIPTING_API_START( nexuscore, "Embedded Python module for the Nexus Core" )

SCRIPTING_API_END