
#include "common.h"
#if NEXUS_PLATFORM_WINDOWS
#include <windows.h>
#include "resources/resource.h"
#endif
#include <cstdlib>
#include "network/public/NexusServer.h"
#include "soundengine/public/NexusSoundEngine.h"
#include "common/public/NexusCore.h"


bool CompileScripts()
{
	// Placeholder for script compilation logic
	// In a real implementation, this function would compile the necessary scripts
	// and return true if successful, or false if there was an error.
	return true;
}

// Platform independent body of the CLI
static int RunNexusCLI()
{
	printf( "Nexus Mixing Desk Command Line Interface \nalittl3ton13\nVersion: %s\n===========================================\n", NMS_VERSION_STRING );

	// Init core
	NexusCore* core = NexusCore::Get();
	if( !core )
	{
		WARNING_LOG( "Failed to get NexusCore instance\n" );
		PRINT_DELAY
		return -1;
	}
	std::string inputPath = "";
	
	std::cout << "Enter path to script file or hit enter to use the default\n";
	std::cout << "> ";
	if( !std::getline( std::cin, inputPath ) )
	{
		WARNING_LOG("No script path provided. Using Default");
	}

	if( !core->InitializeCore( inputPath ) )
	{
		WARNING_LOG( "Failed to initialize NexusCore" );
	}

	if( !core->InitializeScriptModule() )
	{
		WARNING_LOG( "Failed to initialize Core script module\n" );
		PRINT_DELAY
		return -1;
	}
	// Init other modules
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		ERROR_LOG( "Failed to get NexusSoundEngine instance\nRequired for core initialization" );
		PRINT_DELAY
		return -1;
	}
	if( !soundEngine->LoadScriptModule<NexusSoundEngine>( soundEngine ) )
	{
		ERROR_LOG( "Failed to Load SoundEngine scripting Module NexusSoundEngine\nRequired for core initialization" );
		PRINT_DELAY
		return -1;
	}
#if !NEXUS_WITH_ASIO
	// The module is linked on every platform but ASIO is compiled out here, so there is no audio device I/O
	nexus_util::PrintLog( stdout, "Note: ASIO is not supported on this platform. SoundEngine audio device I/O is disabled\n" );
#endif



	std::string message = "";
	while( message != "exit" )
	{
		std::cout << "> ";
		if( !std::getline( std::cin, message ) )
		{
			break; // stdin closed (EOF)
		}

		if( message == "hot-reload" )
		{
			PEEK_PYTHON_LOG;
			if (!core->CompileCoreScript())
			{
				WARNING_LOG( "Hot Reload failed for core module. Terminating program out of bad state" );
				PRINT_DELAY
				break;
			}
			else
				continue;
		}

		std::string host = message.substr( 0, message.find( ' ' ) ); // server or core
		if( host == "server" )
		{
			// run server command 
		}
		else if( host == "core" )
		{
			core->CallScriptFunction( message.substr( message.find( ' ' ) + 1 ) );
		}
		else if( host == "soundengine" )
		{
			soundEngine->CallScriptFunction( message.substr( message.find( ' ' ) + 1 ) );
		}
		PEEK_PYTHON_LOG
	}
	DISPLAY_LOG( "Shutting down Mixing Desk" );
	PRINT_DELAY
	return 0;
}

#if NEXUS_PLATFORM_WINDOWS
int APIENTRY wWinMain( _In_ HINSTANCE /*instance*/, _In_opt_ HINSTANCE /*prevInstance*/,
					   _In_ LPWSTR /*lpCmdLine*/, _In_ int /*nCmdShow*/ )
{
	AllocConsole();
	SetConsoleTitleW( L"Nexus Mixing System CLI" );
	FILE* fp;
	freopen_s( &fp, "CONOUT$", "w", stdout );
	freopen_s( &fp, "CONOUT$", "w", stderr );
	freopen_s( &fp, "CONIN$", "r", stdin );
	return RunNexusCLI();
}
#else
int main( int /*argc*/, char** /*argv*/ )
{
	return RunNexusCLI();
}
#endif
