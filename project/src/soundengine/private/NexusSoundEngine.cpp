#include "NexusSoundEngine.h"
#include "common/public/NexusCore.h"

#if NEXUS_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

NexusSoundEngine NexusSoundEngine::globalSoundEngine;
#if NEXUS_PLATFORM_WINDOWS
BOOL APIENTRY DllMain( HMODULE /*module*/, DWORD reason, LPVOID /*reserved*/ )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		return FALSE;
	}

	switch( reason )
	{
		case DLL_PROCESS_ATTACH:
		case DLL_THREAD_ATTACH:
		case DLL_THREAD_DETACH:
		case DLL_PROCESS_DETACH:
			break;
	}
	return TRUE;
}
#endif // NEXUS_PLATFORM_WINDOWS

NexusSoundEngine::NexusSoundEngine()
{}

bool NexusSoundEngine::InitializeSoundEngine()
{
	NexusCore* core = NexusCore::Get();
	if( !core )
	{
		return false;
	}
	python::module_ userScriptModule = core->m_SelfPythonModule;
	m_LastFrameStartTime = std::chrono::time_point_cast< std::chrono::milliseconds >( std::chrono::steady_clock::now() );

	SCRIPT_EVENT( "OnInitializeSoundEngine", userScriptModule );
	//SCRIPT_EVENT_RET_VALUE( std::string, "set_channel_strip_plugin", userScriptModule );
	PEEK_PYTHON_LOG;

#if ASIO_DEVICE_ENABLED

	if( !InitializeASIODevice() )
		return false;
#endif
	if( !LoadSignalChainPlugins() )
		return false;



	return true;
}

bool NexusSoundEngine::InitializeScriptModule()
{
	LoadScriptModule<NexusSoundEngine>( this );
	if( !NexusScriptModule::GeneratePythonEnvironmentModule<NexusSoundEngine>( this ) )
	{
		return false;
	}
	return true;
}

bool NexusSoundEngine::ShutdownSoundEngine()
{
	return ShutdownInteractiveSoundEngine();
}

bool NexusSoundEngine::ShutdownScriptModule()
{
	return true;
}

tresult PLUGIN_API NexusSoundEngine::getName( Vst::String128 name )
{
	return Vst::StringConvert::convert( "Nexus Mixing Desk", name ) ? kResultTrue : kInternalError;
}

tresult PLUGIN_API NexusSoundEngine::createInstance( TUID cid, TUID _iid, void** obj )
{
	if( FUnknownPrivate::iidEqual( cid, Vst::IMessage::iid ) &&
		FUnknownPrivate::iidEqual( _iid, Vst::IMessage::iid ) )
	{
		*obj = new Vst::HostMessage;
		return kResultTrue;
	}
	if( FUnknownPrivate::iidEqual( cid, Vst::IAttributeList::iid ) &&
		FUnknownPrivate::iidEqual( _iid, Vst::IAttributeList::iid ) )
	{
		if( auto al = Vst::HostAttributeList::make() )
		{
			*obj = al.take();
			return kResultTrue;
		}
		return kOutOfMemory;
	}
	*obj = nullptr;
	return kResultFalse;
}

tresult PLUGIN_API NexusSoundEngine::queryInterface( const char* _iid, void** obj )
{
	QUERY_INTERFACE( _iid, obj, FUnknown::iid, IHostApplication )
		QUERY_INTERFACE( _iid, obj, IHostApplication::iid, IHostApplication )



		* obj = nullptr;
	return kResultFalse;
}

uint32 PLUGIN_API NexusSoundEngine::addRef()
{
	return 1;
}

uint32 PLUGIN_API NexusSoundEngine::release()
{
	return 1;
}

bool NexusSoundEngine::InitializeASIODevice()
{
	bAsioDeviceInitialized = false;
#if !NEXUS_WITH_ASIO // Enforces the ASIO device to be Windows only. The sound engine module still loads but has no hardware I/O on this platform
	// ASIO is Windows only. The sound engine module still loads but has no hardware I/O on this platform
	WARNING_LOG( "ASIO is not available on this platform. Audio device I/O is disabled" );
	if( !bAsioDeviceInitialized )
	{
		return false;
	}
#endif

	if( bAsioDeviceInitialized )
	{
#if DEBUG_CONFIG
		nexus_util::PrintLog( stdout, "NexusSoundEngine::InitializeASIODevice | ASIO Device already initialized. Terminate running instance first\n" );
#endif
		return false;
	}

	if( !mAsioDriver )
		mAsioDriver = new AsioDrivers();

	bool driverLoaded = false;
	char driverName[ 32 ];
	if( mAsioDriver )
	{
		strcpy( driverName, ASIO_DEVICE_NAME );
#if DEBUG_CONFIG
		nexus_util::PrintLog( stdout, "Loading ASIO driver %s for Nexus Mixing Desk\n", driverName );
#endif
		driverLoaded = mAsioDriver->loadDriver( driverName );
	}

	if( !driverLoaded )
	{
#if DEBUG_CONFIG
		nexus_util::PrintLog( stdout, "Failed to load ASIO driver: %s\n", driverName );
#endif
		return bAsioDeviceInitialized;
	}

	bool asioDriverInitialized = false;
	asioDriverInitialized = ( ASIOInit( &mDriverInfo ) == ASE_OK );
	if( !asioDriverInitialized )
	{
#if DEBUG_CONFIG
		nexus_util::PrintLog( stdout, "Failed to initialize ASIO driver\n" );
#endif
		return bAsioDeviceInitialized;
	}

#if DEBUG_CONFIG
	nexus_util::PrintLog( stdout, "asioVersion:   %d\n"
						  "driverVersion: %d\n"
						  "Name:          %s\n"
						  "ErrorMessage:  %s\n",
						  mDriverInfo.asioVersion, mDriverInfo.driverVersion,
						  mDriverInfo.name, mDriverInfo.errorMessage );
#endif

	if( InitializeAsioStaticData() != 0 )
	{
		return false;
	}

	if( CreateAsioBuffers() != ASE_OK )
	{
		return false;
	}

	if( ASIOStart() != ASE_OK )
		return false;

	bAsioDeviceInitialized = true;
	return bAsioDeviceInitialized;
}

#pragma region ASIO_FUNCTIONS
size_t NexusSoundEngineCallbacks::GetBytesPerSample( ASIOSampleType sampleType )
{
	switch( sampleType )
	{
		case ASIOSTInt16LSB:
		case ASIOSTInt16MSB:
			return 2;

		case ASIOSTInt24LSB:
		case ASIOSTInt24MSB:
			return 3;

		case ASIOSTInt32LSB:
		case ASIOSTInt32MSB:
		case ASIOSTFloat32LSB:
		case ASIOSTFloat32MSB:
		case ASIOSTInt32LSB16:
		case ASIOSTInt32LSB18:
		case ASIOSTInt32LSB20:
		case ASIOSTInt32LSB24:
			return 4;

		case ASIOSTFloat64LSB:
		case ASIOSTFloat64MSB:
			return 8;

		default:
			assert( false );
			return -1;
	}
}

void NexusSoundEngineCallbacks::OnSampleRateChange( ASIOSampleRate SampleRate )
{

}

void NexusSoundEngineCallbacks::OnBufferSwitch( long doubleBufferIndex, ASIOBool directProcess )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
		return;

	if( AK::SoundEngine::IsInitialized() )
		AK::SoundEngine::RenderAudio();

	long channelCount = ASIO_DEVICE_DEFAULT_CHANNELS;
	for( int indexChannel = 0; indexChannel < channelCount; indexChannel++ )
	{
		// bufferInfos are 0 to inputChannels + (inputChannels + 1) to (inputChannels + outputChannels)
		// buffers selected are one of the two that the ASIO device is not reading at the time
		void* inputBuffer = soundEngine->mBufferInfos[ channelCount ].buffers[ doubleBufferIndex ];
		void* outputBuffer = soundEngine->mBufferInfos[ soundEngine->mInputChannels + indexChannel ].buffers[ doubleBufferIndex ];

		size_t bytesPerSample = GetBytesPerSample( soundEngine->mChannelInfos[ indexChannel ].type );
		size_t bytesPerBuffer = bytesPerSample * soundEngine->mAsioBufferPreferredSize;




		memcpy( inputBuffer, outputBuffer, bytesPerBuffer );
	}
}

// Asio device buffer switch. Happens every time the buffers are swapped out
ASIOTime* NexusSoundEngineCallbacks::OnBufferSwitchTimeInfo( ASIOTime* Parameters, long DoubleBufferIndex, ASIOBool DirectProcess )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
		return Parameters;

	//soundEngine->Tick();

	long channelCount = ASIO_DEVICE_DEFAULT_CHANNELS;
	channelCount = soundEngine->mInputChannels;
	for( int indexChannel = 0; indexChannel < channelCount; indexChannel++ )
	{
		// Retrieve buffers
		void* inputBuffer = soundEngine->mBufferInfos[ indexChannel ].buffers[ DoubleBufferIndex ];										// input is from 0 to channelCount - 1
		void* outputBuffer = soundEngine->mBufferInfos[ soundEngine->mInputChannels + indexChannel ].buffers[ DoubleBufferIndex ];		// output is from channelCount to ( channelCount * 2 ) - 1

		size_t bytesPerSample = GetBytesPerSample( soundEngine->mChannelInfos[ indexChannel ].type );
		size_t bytesPerBuffer = bytesPerSample * soundEngine->mAsioBufferPreferredSize;

		// Channel strip signal processing is done in linear order
		// - raw input buffer from the ASIO device
		// - received input buffer from the assigned memory page
		// - SSL channel strip (the VST plugin has its own signal processing that's done so it has modifications that can be made but it is considered a bespoke part of the chain)
		// The SSL channel strip is the ultimate processor for the signal chain. There is no effects rack involved

		// Passthrough signal
		memcpy( outputBuffer, inputBuffer, bytesPerBuffer );
	}

	return Parameters;
}

long NexusSoundEngineCallbacks::OnAsioMessage( long Selector, long Value, void* Message, double* opt )
{
	switch( Selector )
	{
		case kAsioSelectorSupported:
			if( Value == kAsioSupportsTimeInfo )
				return 1;   // yes, we support it
			return 0;

		case kAsioSupportsTimeInfo:
			return 1;       // <-- THIS is the actual switch to time-info mode
	}
	return 0;
}
#pragma endregion 
bool NexusSoundEngine::SetupSignalChain()
{
	return true;
}

bool NexusSoundEngine::LoadMixGraph()
{
	return true;
}

void NexusSoundEngine::ProcessMixGraph( void* InputBuffer, void* OutputBuffer )
{
	//memcpy( OutputBuffer, InputBuffer, bytesPerBuffer );
}


long NexusSoundEngine::InitializeAsioStaticData( /*AudioDeviceDriverInfo* DriverInfo*/ )
{
	// collect the informational data of the driver
		// get the number of available channels
	if( ASIOGetChannels( &mInputChannels, &mOutputChannels ) == ASE_OK )
	{
		nexus_util::PrintLog( stdout, "ASIOGetChannels (inputs: %d, outputs: %d);\n", mInputChannels, mOutputChannels );

		// get the usable buffer sizes
		if( ASIOGetBufferSize( &mAsioBufferMinSize, &mAsioBufferMaxSize, &mAsioBufferPreferredSize, &mAsioBufferGranularity ) == ASE_OK )
		{
			nexus_util::PrintLog( stdout, "ASIOGetBufferSize (min: %d, max: %d, preferred: %d, mAsioBufferGranularity: %d);\n",
								  mAsioBufferMinSize, mAsioBufferMaxSize,
								  mAsioBufferPreferredSize, mAsioBufferGranularity );

							  // get the currently selected sample rate
			if( ASIOGetSampleRate( &mSampleRate ) == ASE_OK )
			{
				nexus_util::PrintLog( stdout, "ASIOGetSampleRate (mSampleRate: %f);\n", mSampleRate );
				if( mSampleRate <= 0.0 || mSampleRate > 96000.0 )
				{

					if( ASIOCanSampleRate( DEFAULT_SAMPLERATE ) )
						return -7;

					// Driver does not store it's internal sample rate, so set it to a know one.
					// Usually you should check beforehand, that the selected sample rate is valid
					// with ASIOCanSampleRate().
					if( ASIOSetSampleRate( DEFAULT_SAMPLERATE ) == ASE_OK )
					{
						if( ASIOGetSampleRate( &mSampleRate ) == ASE_OK )
							nexus_util::PrintLog( stdout, "ASIOGetSampleRate (mSampleRate: %f);\n", mSampleRate );
						else
							return -6;
					}
					else
						return -5;
				}

				// check wether the driver requires the ASIOOutputReady() optimization
				// (can be used by the driver to reduce output latency by one block)
				if( ASIOOutputReady() == ASE_OK )
					mOutputReady = true;
				else
					mOutputReady = false;
#if DEBUG_CONFIG
				nexus_util::PrintLog( stdout, "ASIOOutputReady(); - %s\n", mOutputReady ? "Supported" : "Not supported" );
#endif
				return 0;
			}
			return -3;
		}
		return -2;
	}
	return -1;
}

ASIOError NexusSoundEngine::CreateAsioBuffers()
{
	// create buffers for all inputs and outputs of the card with the 
	// mAsioBufferPreferredSize from ASIOGetBufferSize() as buffer size
	long i;
	ASIOError result;

	// fill the mBufferInfos from the start without a gap

	// prepare inputs (Though this is not necessaily required, no opened inputs will work, too
	if( mInputChannels > MAX_INPUT_CHANNELS )
		mInputBuffers = MAX_INPUT_CHANNELS;
	else
		mInputBuffers = mInputChannels;

	for( i = 0; i < mInputBuffers; i++ )
	{
		mBufferInfos[ i ].isInput = ASIOTrue;
		mBufferInfos[ i ].channelNum = i;
		mBufferInfos[ i ].buffers[ 0 ] = mBufferInfos[ i ].buffers[ 1 ] = 0;
	}

	// prepare outputs
	if( mOutputChannels > MAX_OUTPUT_CHANNELS )
		mOutputBuffers = MAX_OUTPUT_CHANNELS;
	else
		mOutputBuffers = mOutputChannels;
	for( i = mInputBuffers; i < mInputBuffers + mOutputBuffers; i++ )
	{
		mBufferInfos[ i ].isInput = ASIOFalse;
		mBufferInfos[ i ].channelNum = i - mInputBuffers;
		mBufferInfos[ i ].buffers[ 0 ] = mBufferInfos[ i ].buffers[ 1 ] = 0;
	}

	mAsioCallbacks.bufferSwitchTimeInfo = &NexusSoundEngineCallbacks::OnBufferSwitchTimeInfo;
	mAsioCallbacks.asioMessage = &NexusSoundEngineCallbacks::OnAsioMessage;
	mAsioCallbacks.sampleRateDidChange = &NexusSoundEngineCallbacks::OnSampleRateChange;

	// create and activate buffers
	result = ASIOCreateBuffers( mBufferInfos,
								mInputBuffers + mOutputBuffers,
								mAsioBufferPreferredSize, &mAsioCallbacks );
	if( result == ASE_OK )
	{
		// now get all the buffer details, sample word length, name, word clock group and activation
		for( i = 0; i < mInputBuffers + mOutputBuffers; i++ )
		{
			mChannelInfos[ i ].channel = mBufferInfos[ i ].channelNum;
			mChannelInfos[ i ].isInput = mBufferInfos[ i ].isInput;
			result = ASIOGetChannelInfo( &mChannelInfos[ i ] );
			if( result != ASE_OK )
				break;
		}

		if( result == ASE_OK )
		{
			// get the input and output latencies
			// Latencies often are only valid after ASIOCreateBuffers()
			// (input latency is the age of the first sample in the currently returned audio block)
			// (output latency is the time the first sample in the currently returned audio block requires to get to the output)
			result = ASIOGetLatencies( &mInputLatency, &mOutputLatency );
			if( result == ASE_OK )
			{
#if DEBUG_CONFIG
				nexus_util::PrintLog( stdout, "ASIOGetLatencies (input: %d, output: %d);\n", mInputLatency, mOutputLatency );
#endif
			}
		}
	}
	return result;
}

//#endif // NEXUS_WITH_ASIO

bool NexusSoundEngine::LoadSignalChainPlugins()
{
	bSignalChainInitialized = false;

	// Check for ASIO
	if( !bAsioDeviceInitialized )
		return bSignalChainInitialized;

	if( ChannelStripVSTPath.length() == 0 )
	{

	}
	else if( MasteringVSTPath.length() == 0 )
	{

	}
	else if( MeterVSTPath.length() == 0 )
	{
	}
	else
	{
	}

	std::string error;
	if( ChannelStripVSTPath.length() > 0 )
	{
		vstModule_ChannelStrip = VST3::Hosting::Module::create( ChannelStripVSTPath, error );
	}
	if( !vstModule_ChannelStrip.get() )
	{
#if DEBUG_CONFIG
		assert( false && "Failed to initialize SSL Native Channel Strip 2\n" && error.c_str() );
#endif
		return bSignalChainInitialized;
	}

	if( MasteringVSTPath.length() > 0 )
	{
		vstModule_Mastering = VST3::Hosting::Module::create( MasteringVSTPath, error );
	}
	if( !vstModule_Mastering.get() )
	{
#if DEBUG_CONFIG
		assert( false && "Failed to initialize SSL Native Channel Strip 2" );
#endif
		return bSignalChainInitialized;
	}

	if( MeterVSTPath.length() > 0 )
	{
		vstModule_Meter = VST3::Hosting::Module::create( MeterVSTPath, error );
	}
	if( !vstModule_Meter.get() )
	{
#if DEBUG_CONFIG
		assert( false && "Failed to initialize Meter Plugin" );
#endif
		return bSignalChainInitialized;
	}
	return true;
}

void NexusSoundEngine::ProcessListenerUpdates()
{
	// Move the listener position and orientation if required
}

void NexusSoundEngine::ProcessMotionJobs()
{
	// Move any emitters that are still in motion. Any job labled motion should lerp in its intended direction and update the position of the game object in the Wwise sound engine.
	// Emitters that reached their destination should be removed from the motion job list and marked as stationary
}

void NexusSoundEngine::ProcessAutomationJobs()
{
	// Process any jobs that set values on the signal chain (VST3 parameters). Done immediately prior to the signal processing of the current frame
}

void NexusSoundEngine::IngestTransportInformation()
{
	// Used for keeping track of linear time and the current position of the transport. This is used for scheduling events that need to happen at a specific time in the future (e.g. a sound effect that needs to be played at a specific time in the future)
	// Transport is not always running 
}

void NexusSoundEngine::ProcessGameParameterUpdates()
{
	// Process any jobs that update game parameters (RTPCs, Switches, etc.)
}
void NexusSoundEngine::ProcessCurrentFrameJobs()
{
	// Process any jobs that are related to the current frame (e.g. Anything that should be done at a specific time. Margin of error is the frame delta)
}

void NexusSoundEngine::ProcessAsynchronousJobs()
{}
APPLICATION_API_START
bool NEXUSSOUNDENGINE_API NexusSoundEngine_InitializeSoundEngine()
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		return false;
	}
	DISPLAY_LOG( "Initializing Sound Engine" );
	bool success = soundEngine->InitializeSoundEngine();
	std::this_thread::sleep_for( std::chrono::milliseconds( 3000 ) );
	return success;
}
bool NEXUSSOUNDENGINE_API NexusSoundEngine_FinalizeSoundEngine()
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		return false;
	}
	DISPLAY_LOG( "Shutting down Sound Engine" );
	bool success = true; //soundEngine->ShutdownSoundEngine();
	return success;
}
void NEXUSSOUNDENGINE_API NexusSoundEngine_SetChannelStripPlugin( std::string PluginPath )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		return;
	}
	soundEngine->ChannelStripVSTPath = PluginPath;
}
void NEXUSSOUNDENGINE_API NexusSoundEngine_SetMasteringPlugin( std::string PluginPath )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		return;
	}
	soundEngine->MasteringVSTPath = PluginPath;
}
void NEXUSSOUNDENGINE_API NexusSoundEngine_SetMeterPlugin( std::string PluginPath )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine )
	{
		return;
	}
	soundEngine->MeterVSTPath = PluginPath;
}
APPLICATION_API_END
SCRIPTING_API_START( nexussoundengine, "API for the SoundEngine module of the Nexus Mixing System" )
pythonModule.def( "initialize_sound_engine", &NexusSoundEngineAPI::NexusSoundEngine_InitializeSoundEngine );
pythonModule.def( "finalize_sound_engine", &NexusSoundEngineAPI::NexusSoundEngine_FinalizeSoundEngine );
pythonModule.def( "set_channel_strip_plugin", &NexusSoundEngineAPI::NexusSoundEngine_SetChannelStripPlugin, python::arg( "plugin-path" ) );
pythonModule.def( "set_mastering_plugin", &NexusSoundEngineAPI::NexusSoundEngine_SetMasteringPlugin, python::arg( "plugin-path" ) );
pythonModule.def( "set_meter_plugin", &NexusSoundEngineAPI::NexusSoundEngine_SetMeterPlugin, python::arg( "plugin-path" ) );

SCRIPTING_API_END