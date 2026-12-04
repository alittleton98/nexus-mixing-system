// =================================================================================================
// main.cpp  -  NexusAsioVst3Host entry point
// -------------------------------------------------------------------------------------------------
// A console test host that wires an ASIO device to one VST3 channel strip per channel:
//
//     for every mono channel i of the ASIO device:
//         ASIO input i  ->  channel strip plugin instance i  ->  ASIO output i
//
// and sets the plugin's 8 "Send" parameters on every instance.
//
// START-UP ORDER (and why)
// ------------------------
//   1. Parse configuration (environment variables + command line).
//   2. Initialize the ASIO device named by NMSASIODEVICENAME. This gives the sample rate and buffer
//      size that every plugin must be prepared with.
//   3. Create ASIO buffers for the channels in use (this registers the callbacks but does NOT start
//      streaming, so no callback can fire while the plugins are still loading).
//   4. Load the channel strip .vst3 module once, and create one plugin instance per channel. The
//      sound engine (NxsSoundEngine::Get()) is the IHostApplication every plugin is given, and each
//      instance gets its editor IPlugView created (no visible window).
//   5. Find the send parameters and set their values (queued for the first audio block).
//   6. ASIOStart(): audio flows, the buffer switch runs every strip.
//   7. Wait for Enter / Ctrl+C / --seconds timeout / a driver reset request, printing status.
//   8. Tear down in reverse: ASIOStop -> plugins -> ASIO buffers/driver -> module.
//
// CONFIGURATION (run NexusAsioVst3Host --help for the same list)
// --------------------------------------------------------------
//   NMSASIODEVICENAME      (required) ASIO driver name, e.g. "VB-Matrix VASIO-512".
//   NMSCHANNELSTRIPVST3    path to the channel strip .vst3 (or pass it as the first argument).
//   NMSCHANNELCOUNT        max number of channels to run (default: every channel the device has).
//   NMSSENDVALUES          normalized send values 0..1: one value for all sends, or a comma
//                          separated list for Send 1..8 (default: 0.5 for every send).
//   NMSSENDPARAMIDS        comma separated parameter IDs to use as Send 1..8 (skips title search).
//   NMSSENDPARAMPATTERN    regex used to recognise send parameter titles (group 1 = send number).
//   NMSSENDEXCLUDEPATTERN  regex of titles to skip even if they match (pan/mute/pre/...).
//   NMSATTACHVIEW          1 = attach each plugin's IPlugView to a hidden window (view is always
//                          created; no window is ever shown).
// =================================================================================================
#include "NxsSoundEngine.h"
#include "NxsChannelStrip.h"
#include "NxsCommon.h"
#include "NxsSampleConvert.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h" // kVstAudioEffectClass
#include "public.sdk/source/vst/hosting/module.h"

#include <windows.h>
#include <objbase.h>
#include <conio.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace Steinberg;

// The default plugin path is injected by CMake (NMS_DEFAULT_CHANNEL_STRIP_VST3 cache variable).
#ifndef NMS_DEFAULT_CHANNEL_STRIP_VST3_PATH
#define NMS_DEFAULT_CHANNEL_STRIP_VST3_PATH R"(C:\Program Files\Common Files\VST3\SSL Native Channel Strip 2.vst3)"
#endif

namespace
{
	// ---------------------------------------------------------------------------------------------
	// Default regexes for recognising the 8 sends by parameter title (case-insensitive).
	//
	// Include: the word "send", optional spaces, an optional leading zero, then the send number 1-8
	//          as capture group 1, not followed by another digit. Matches "Send 1", "Send1",
	//          "SEND 01", "Send 3 Level", "Aux Send 8".
	// Exclude: titles that are about something other than the send's level, e.g. "Send 1 Pan",
	//          "Send 2 Mute", "Send 3 Pre", "Send 4 On". These parameters often share the prefix.
	// Both can be replaced with NMSSENDPARAMPATTERN / NMSSENDEXCLUDEPATTERN; run --list-params to see
	// the real titles of the plugin under test.
	// ---------------------------------------------------------------------------------------------
	constexpr const char* kDefaultSendPattern = R"(\bsend\s*0?([1-8])(?![0-9]))";
	constexpr const char* kDefaultSendExcludePattern = R"(\b(pan|bal|balance|width|mute|solo|on|off|pre|post|pfl|afl|link|select|sel|mode|route|routing|dest|destination)\b)";

	// Default normalized send value when NMSSENDVALUES is not set.
	constexpr double kDefaultSendValue = 0.5;

	// Set by the console control handler (Ctrl+C / closing the window) to request a clean shutdown.
	std::atomic<bool> g_QuitRequested{ false };

	BOOL WINAPI ConsoleCtrlHandler( DWORD controlType )
	{
		switch( controlType )
		{
			case CTRL_C_EVENT:
			case CTRL_BREAK_EVENT:
			case CTRL_CLOSE_EVENT:
				g_QuitRequested.store( true );
				return TRUE; // handled: do not let Windows kill the process before we clean up
			default:
				return FALSE;
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Dispatches every pending Windows message for this (the main/UI) thread. Needed because plugin
	// views and their timers are driven by the thread's message queue.
	// ---------------------------------------------------------------------------------------------
	void PumpWindowsMessages()
	{
		MSG message{};
		while( PeekMessageW( &message, nullptr, 0, 0, PM_REMOVE ) )
		{
			TranslateMessage( &message );
			DispatchMessageW( &message );
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Everything the host can be told, gathered in one place.
	// ---------------------------------------------------------------------------------------------
	struct FHostConfig
	{
		std::string asioDeviceName;                   // NMSASIODEVICENAME
		std::string pluginPath;                       // argv / NMSCHANNELSTRIPVST3 / default
		long maxChannels = 0;                         // NMSCHANNELCOUNT (0 = all)
		std::vector<double> sendValues;               // NMSSENDVALUES, expanded to NXS_MAX_SENDS
		std::vector<Vst::ParamID> sendParamIds;       // NMSSENDPARAMIDS
		std::string sendPattern = kDefaultSendPattern;               // NMSSENDPARAMPATTERN
		std::string sendExcludePattern = kDefaultSendExcludePattern; // NMSSENDEXCLUDEPATTERN
		bool listParametersOnly = false;              // --list-params
		bool listDriversOnly = false;                 // --list-drivers
		bool attachViewToHiddenWindow = false;        // NMSATTACHVIEW=1
		double runSeconds = 0.0;                      // --seconds N (0 = until Enter / Ctrl+C)
	};

	// Splits "a, b,c" into {"a","b","c"} (whitespace around items is trimmed).
	std::vector<std::string> SplitList( const std::string& text )
	{
		std::vector<std::string> items;
		std::stringstream stream( text );
		std::string item;
		while( std::getline( stream, item, ',' ) )
		{
			const auto first = item.find_first_not_of( " \t" );
			const auto last = item.find_last_not_of( " \t" );
			if( first != std::string::npos )
				items.push_back( item.substr( first, last - first + 1 ) );
		}
		return items;
	}

	void PrintUsage()
	{
		std::printf(
			"Usage: NexusAsioVst3Host [options] [path\\to\\ChannelStrip.vst3]\n"
			"\n"
			"Runs one instance of a VST3 channel strip per mono channel of an ASIO device:\n"
			"ASIO input N -> plugin N -> ASIO output N, and sets the plugin's 8 send values.\n"
			"\n"
			"Options:\n"
			"  --list-drivers   Print the installed ASIO driver names and exit.\n"
			"  --list-params    Load one plugin instance (no ASIO) and print all its parameters.\n"
			"  --seconds N      Run for N seconds, then shut down (default: until Enter or Ctrl+C).\n"
			"  --help           This text.\n"
			"\n"
			"Environment variables:\n"
			"  NMSASIODEVICENAME      (required) ASIO driver name, e.g. \"VB-Matrix VASIO-512\"\n"
			"  NMSCHANNELSTRIPVST3    channel strip .vst3 path (default: %s)\n"
			"  NMSCHANNELCOUNT        max channels to run (default: all device channels)\n"
			"  NMSSENDVALUES          send values 0..1: one value for all, or \"v1,v2,...,v8\" (default: 0.5)\n"
			"  NMSSENDPARAMIDS        parameter IDs to use as Send 1..8, comma separated\n"
			"  NMSSENDPARAMPATTERN    send title regex, group 1 = send number (default: %s)\n"
			"  NMSSENDEXCLUDEPATTERN  titles to ignore (default: %s)\n"
			"  NMSATTACHVIEW          1 = also attach each plugin's IPlugView to a hidden window (default: 0;\n"
			"                         the IPlugView itself is always created, no window is ever shown)\n",
			NMS_DEFAULT_CHANNEL_STRIP_VST3_PATH, kDefaultSendPattern, kDefaultSendExcludePattern );
	}

	// ---------------------------------------------------------------------------------------------
	// Reads the environment and command line into an FHostConfig.
	// Returns std::nullopt (after printing why) if the configuration is unusable or --help was given.
	// ---------------------------------------------------------------------------------------------
	std::optional<FHostConfig> ParseConfiguration( int argc, char** argv )
	{
		FHostConfig config;

		// ---- Command line ---------------------------------------------------------------------
		std::optional<std::string> pluginPathArgument;
		for( int i = 1; i < argc; ++i )
		{
			const std::string argument = argv[ i ];
			if( argument == "--help" || argument == "-h" || argument == "/?" )
			{
				PrintUsage();
				return std::nullopt;
			}
			else if( argument == "--list-params" )
				config.listParametersOnly = true;
			else if( argument == "--list-drivers" )
				config.listDriversOnly = true;
			else if( argument == "--seconds" && i + 1 < argc )
				config.runSeconds = std::atof( argv[ ++i ] );
			else if( !argument.empty() && argument[ 0 ] != '-' )
				pluginPathArgument = argument;
			else
			{
				NXS_ERROR( "Unknown argument '%s' (see --help)", argument.c_str() );
				return std::nullopt;
			}
		}

		// ---- ASIO device (required unless only listing parameters/drivers) ---------------------
		if( auto device = nxs::GetEnv( "NMSASIODEVICENAME" ) )
			config.asioDeviceName = *device;
		else if( !config.listParametersOnly && !config.listDriversOnly )
		{
			NXS_ERROR( "Environment variable NMSASIODEVICENAME is not set. Set it to the ASIO driver name, e.g.:" );
			NXS_ERROR( "    set NMSASIODEVICENAME=VB-Matrix VASIO-512" );
			NXS_LOG( "Installed ASIO drivers:" );
			for( const std::string& name : NxsSoundEngine::GetInstalledDriverNames() )
				NXS_LOG( "  '%s'", name.c_str() );
			return std::nullopt;
		}

		// ---- Plugin path: command line > environment > CMake default --------------------------
		if( pluginPathArgument )
			config.pluginPath = *pluginPathArgument;
		else if( auto path = nxs::GetEnv( "NMSCHANNELSTRIPVST3" ) )
			config.pluginPath = *path;
		else
			config.pluginPath = NMS_DEFAULT_CHANNEL_STRIP_VST3_PATH;

		// ---- Channel cap ------------------------------------------------------------------------
		if( auto count = nxs::GetEnv( "NMSCHANNELCOUNT" ) )
			config.maxChannels = std::strtol( count->c_str(), nullptr, 10 );

		// ---- Send values: one value -> all sends; a list -> Send 1..N (rest keep the default) ---
		config.sendValues.assign( NXS_MAX_SENDS, kDefaultSendValue );
		if( auto values = nxs::GetEnv( "NMSSENDVALUES" ) )
		{
			const std::vector<std::string> items = SplitList( *values );
			if( items.size() == 1 )
				config.sendValues.assign( NXS_MAX_SENDS, std::atof( items[ 0 ].c_str() ) );
			else
				for( std::size_t i = 0; i < items.size() && i < NXS_MAX_SENDS; ++i )
					config.sendValues[ i ] = std::atof( items[ i ].c_str() );
		}

		// ---- Send parameter selection -----------------------------------------------------------
		if( auto ids = nxs::GetEnv( "NMSSENDPARAMIDS" ) )
			for( const std::string& item : SplitList( *ids ) )
				config.sendParamIds.push_back( static_cast< Vst::ParamID >( std::strtoul( item.c_str(), nullptr, 10 ) ) );
		if( auto pattern = nxs::GetEnv( "NMSSENDPARAMPATTERN" ) )
			config.sendPattern = *pattern;
		if( auto pattern = nxs::GetEnv( "NMSSENDEXCLUDEPATTERN" ) )
			config.sendExcludePattern = *pattern;

		// ---- Editor view: always created; attached to a hidden window only when asked ------------
		if( auto attach = nxs::GetEnv( "NMSATTACHVIEW" ) )
			config.attachViewToHiddenWindow = ( *attach == "1" || *attach == "true" || *attach == "TRUE" );

		return config;
	}

	// ---------------------------------------------------------------------------------------------
	// Loads the .vst3 module and picks the first "Audio Module Class" (the effect itself; a module
	// may also contain controller classes or other plugins). Returns false after logging on failure.
	// ---------------------------------------------------------------------------------------------
	bool LoadChannelStripModule( const std::string& path, FUnknown* hostContext,
								 VST3::Hosting::Module::Ptr& outModule, VST3::Hosting::ClassInfo& outClassInfo )
	{
		NXS_LOG( "Loading channel strip VST3: %s", path.c_str() );
		std::string error;
		outModule = VST3::Hosting::Module::create( path, error );
		if( !outModule )
		{
			NXS_ERROR( "Could not load VST3 module: %s", error.c_str() );
			return false;
		}

		const VST3::Hosting::PluginFactory& factory = outModule->getFactory();
		// Give the factory our host context (IPluginFactory3); some plugins need it before creating instances.
		factory.setHostContext( hostContext );

		for( const VST3::Hosting::ClassInfo& classInfo : factory.classInfos() )
		{
			if( classInfo.category() == kVstAudioEffectClass )
			{
				outClassInfo = classInfo;
				NXS_LOG( "Plugin class: '%s' by '%s' (version %s, SDK %s)",
						 classInfo.name().c_str(), classInfo.vendor().c_str(),
						 classInfo.version().c_str(), classInfo.sdkVersion().c_str() );
				return true;
			}
		}
		NXS_ERROR( "The module contains no audio effect class ('%s')", kVstAudioEffectClass );
		return false;
	}

	// ---------------------------------------------------------------------------------------------
	// Prints which plugin parameters were mapped to which send.
	// ---------------------------------------------------------------------------------------------
	void ReportSends( const std::vector<FSendParameter>& sends )
	{
		if( sends.empty() )
		{
			NXS_WARN( "No send parameters were found. Run with --list-params and set NMSSENDPARAMIDS or NMSSENDPARAMPATTERN." );
			return;
		}
		NXS_LOG( "Send parameters (%zu of %d):", sends.size(), NXS_MAX_SENDS );
		for( const FSendParameter& send : sends )
			NXS_LOG( "  Send %d -> parameter id %u '%s'", send.sendIndex + 1, send.paramId, send.title.c_str() );
		if( static_cast< int >( sends.size() ) < NXS_MAX_SENDS )
			NXS_WARN( "Expected %d sends but mapped %zu", NXS_MAX_SENDS, sends.size() );
	}
}

// =================================================================================================
// main
// =================================================================================================
int main( int argc, char** argv )
{
	std::optional<FHostConfig> parsed = ParseConfiguration( argc, argv );
	if( !parsed )
		return 1;
	const FHostConfig& config = *parsed;

	if( config.listDriversOnly )
	{
		for( const std::string& name : NxsSoundEngine::GetInstalledDriverNames() )
			std::printf( "%s\n", name.c_str() );
		return 0;
	}

	// COM on the main thread: ASIO drivers are COM objects and many plugins use COM internally.
	// (asiolist.cpp also calls CoInitialize; COM initialization is reference counted, so this is fine.)
	const HRESULT comResult = CoInitializeEx( nullptr, COINIT_APARTMENTTHREADED );
	SetConsoleCtrlHandler( ConsoleCtrlHandler, TRUE );

	// The sound engine: owns ASIO and IS the VST3 host application (Vst::IHostApplication), exactly
	// like NexusSoundEngine in the main project. It is a process-lifetime global, so it outlives every
	// plugin that holds it as host context.
	NxsSoundEngine& engine = *NxsSoundEngine::Get();
	FUnknown* hostContext = engine.GetHostContext();

	// NOTE ON DESTRUCTION ORDER: 'module' is declared before 'strips', so it is destroyed after them.
	// Plugin objects must be released before their DLL is unloaded.
	VST3::Hosting::Module::Ptr module;
	VST3::Hosting::ClassInfo classInfo;
	std::vector<std::unique_ptr<NxsChannelStrip>> strips;
	std::vector<NxsChannelStrip*> stripPointers; // what the ASIO callback iterates
	int exitCode = 0;

	// =============================================================================================
	// --list-params: inspect the plugin's parameters without touching the ASIO device.
	// Uses a nominal 48 kHz / 512 frame setup, which is enough to create the controller.
	// =============================================================================================
	if( true )
	{
		if( !LoadChannelStripModule( config.pluginPath, hostContext, module, classInfo ) )
			return 1;
		auto probe = std::make_unique<NxsChannelStrip>();
		probe->Name = "Probe";
		probe->Number = 0;
		probe->bAttachViewToHiddenWindow = config.attachViewToHiddenWindow;
		probe->StartChannelStrip( module->getFactory(), classInfo, hostContext, NXS_DEFAULT_SAMPLERATE, 512 );
		NXS_LOG( "IPlugView: %s%s", probe->HasView() ? "created" : "NOT created",
				 probe->IsViewAttached() ? " (attached to hidden window)" : "" );
		probe->DumpParameters();
		ReportSends( probe->DiscoverSendParameters( config.sendPattern, config.sendExcludePattern, config.sendParamIds ) );
		probe->StopChannelStrip();
		probe.reset();
		module.reset();
		if( SUCCEEDED( comResult ) )
			CoUninitialize();
		return 0;
	}

	// =============================================================================================
	// 1. ASIO device (from NMSASIODEVICENAME)
	// =============================================================================================
	if( !engine.InitializeASIODevice( config.asioDeviceName ) )
	{
		exitCode = 2;
		goto cleanup;
	}
	{
		const long deviceChannels = std::min( engine.GetInputChannelCount(), engine.GetOutputChannelCount() );
		const long channelCount = ( config.maxChannels > 0 ) ? std::min( config.maxChannels, deviceChannels ) : deviceChannels;
		NXS_LOG( "Device '%s': %.0f Hz, %ld-frame buffers, running %ld mono channel strip(s)",
				 engine.GetDriverInfo().name, engine.GetAsioSampleRate(), engine.GetAsioBufferSize(), channelCount );
		if( channelCount > 32 && config.maxChannels <= 0 )
			NXS_WARN( "%ld plugin instances will be created. Set NMSCHANNELCOUNT to test with fewer.", channelCount );

		if( engine.CreateAsioBuffers( channelCount ) != ASE_OK )
		{
			exitCode = 3;
			goto cleanup;
		}

		// Report formats; unsupported formats fall back to raw pass-through for that channel.
		for( long channel = 0; channel < engine.GetActiveChannelCount(); ++channel )
		{
			const ASIOSampleType inputType = engine.GetInputSampleType( channel );
			const ASIOSampleType outputType = engine.GetOutputSampleType( channel );
			NXS_VERBOSE( "Channel %ld: in '%s' (%s), out '%s' (%s)", channel + 1,
						 engine.GetInputChannelName( channel ).c_str(), nxs::SampleTypeName( inputType ),
						 engine.GetOutputChannelName( channel ).c_str(), nxs::SampleTypeName( outputType ) );
			if( !nxs::IsSupportedSampleType( inputType ) || !nxs::IsSupportedSampleType( outputType ) )
				NXS_WARN( "Channel %ld uses an unsupported sample format; it will not be processed", channel + 1 );
		}
	}

	// =============================================================================================
	// 2. Channel strip plugin: one instance per ASIO channel
	// =============================================================================================
	if( !LoadChannelStripModule( config.pluginPath, hostContext, module, classInfo ) )
	{
		exitCode = 4;
		goto cleanup;
	}
	{
		const long channelCount = engine.GetActiveChannelCount();
		long startedCount = 0;
		strips.reserve( static_cast< std::size_t >( channelCount ) );
		for( long channel = 0; channel < channelCount; ++channel )
		{
			auto strip = std::make_unique<NxsChannelStrip>();
			strip->Number = static_cast< int >( channel );
			strip->Name = "Channel " + std::to_string( channel + 1 );
			strip->bAttachViewToHiddenWindow = config.attachViewToHiddenWindow;
			if( strip->StartChannelStrip( module->getFactory(), classInfo, hostContext,
				engine.GetAsioSampleRate(), static_cast< int32 >( engine.GetAsioBufferSize() ) ) )
				++startedCount;
			else
				NXS_WARN( "%s: plugin failed to start; this channel will pass audio through unprocessed", strip->Name.c_str() );
			stripPointers.push_back( strip.get() );
			strips.push_back( std::move( strip ) );
		}
		NXS_LOG( "Started %ld of %ld channel strip instance(s)", startedCount, channelCount );

		// Every running instance should now own an editor IPlugView (see NxsChannelStrip::CreateView).
		long viewCount = 0;
		long attachedCount = 0;
		for( NxsChannelStrip* strip : stripPointers )
		{
			viewCount += strip->HasView() ? 1 : 0;
			attachedCount += strip->IsViewAttached() ? 1 : 0;
		}
		NXS_LOG( "IPlugView created for %ld of %ld instance(s)%s", viewCount, channelCount,
				 config.attachViewToHiddenWindow ? ( " (" + std::to_string( attachedCount ) + " attached to hidden windows)" ).c_str() : "" );
		if( viewCount < startedCount )
			NXS_WARN( "Some running instances have no IPlugView; see the warnings above" );
		if( startedCount == 0 )
		{
			exitCode = 5;
			goto cleanup;
		}

		// =========================================================================================
		// 3. Sends: discover on the first running instance, apply to every instance
		// =========================================================================================
		NxsChannelStrip* reference = nullptr;
		for( NxsChannelStrip* strip : stripPointers )
			if( strip->IsActive() ) { reference = strip; break; }

		const std::vector<FSendParameter> sends =
			reference->DiscoverSendParameters( config.sendPattern, config.sendExcludePattern, config.sendParamIds );
		ReportSends( sends );

		for( NxsChannelStrip* strip : stripPointers )
		{
			if( !strip->IsActive() )
				continue;
			strip->AssignSendParameters( sends );
			for( const FSendParameter& send : sends )
				strip->SetSendValue( send.sendIndex, config.sendValues[ send.sendIndex ] );
		}

		// Read the values back from the reference controller to confirm the plugin accepted them.
		for( const FSendParameter& send : sends )
		{
			const std::string display = reference->GetSendDisplayString( send.sendIndex );
			NXS_LOG( "  Send %d set to %.4f -> controller reports %.4f%s%s", send.sendIndex + 1,
					 config.sendValues[ send.sendIndex ], reference->GetSendValueFromController( send.sendIndex ),
					 display.empty() ? "" : " = ", display.c_str() );
		}
	}

	// =============================================================================================
	// 4. Start audio
	// =============================================================================================
	engine.SetChannelStrips( &stripPointers );
	if( !engine.Start() )
	{
		exitCode = 6;
		goto cleanup;
	}
	NXS_LOG( "Audio running. Press Enter or Ctrl+C to stop%s", config.runSeconds > 0.0 ? " (or wait for the timeout)" : "" );

	// =============================================================================================
	// 5. Run loop: poll for exit conditions and print a status line every 5 seconds.
	// Nothing here touches the audio path; it only reads atomic counters.
	// =============================================================================================
	{
		const auto startTime = std::chrono::steady_clock::now();
		auto lastStatus = startTime;
		while( !g_QuitRequested.load() )
		{
			// Plugin editor objects (IPlugView) live on this thread and may create hidden windows or
			// timers; those only work if this thread dispatches Windows messages. Pump them, then wait
			// up to 20 ms for more messages before checking the exit conditions again.
			PumpWindowsMessages();
			MsgWaitForMultipleObjects( 0, nullptr, FALSE, 20, QS_ALLINPUT );
			const auto now = std::chrono::steady_clock::now();

			if( _kbhit() )
			{
				const int key = _getch();
				if( key == '\r' || key == '\n' || key == 'q' || key == 'Q' || key == 27 /*Esc*/ )
					break;
			}
			if( config.runSeconds > 0.0 && std::chrono::duration<double>( now - startTime ).count() >= config.runSeconds )
				break;
			if( engine.WasResetRequested() )
			{
				NXS_WARN( "The ASIO driver requested a reset (settings or sample rate changed). Stopping; restart the host." );
				break;
			}
			if( now - lastStatus >= std::chrono::seconds( 5 ) )
			{
				lastStatus = now;
				uint64_t errors = 0;
				for( NxsChannelStrip* strip : stripPointers )
					errors += strip->GetProcessErrorCount();
				NXS_LOG( "Status: %llu buffer switches, %llu plugin process errors",
						 static_cast< unsigned long long >( engine.GetBufferSwitchCount() ),
						 static_cast< unsigned long long >( errors ) );
			}
		}
	}

cleanup:
	// =============================================================================================
	// 6. Shut down in reverse order. ASIOStop() first guarantees no callback is using a strip that
	// is being torn down.
	// =============================================================================================
	NXS_LOG( "Shutting down" );
	engine.Stop();
	for( auto& strip : strips )
		strip->StopChannelStrip();
	strips.clear();
	stripPointers.clear();
	engine.Shutdown();
	module.reset(); // unload the .vst3 DLL only after every instance is gone

	SetConsoleCtrlHandler( ConsoleCtrlHandler, FALSE );
	if( SUCCEEDED( comResult ) )
		CoUninitialize();
	return exitCode;
}
