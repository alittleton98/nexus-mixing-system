// =================================================================================================
// NxsSoundEngine.cpp
// -------------------------------------------------------------------------------------------------
// The sound engine: the VST3 host application (Vst::IHostApplication, same pattern as
// NexusSoundEngine / ReactionSoundEngine) plus ASIO device ownership and the real-time buffer switch.
// See NxsSoundEngine.h for the design notes and the differences from the main project's code.
//
// ASIO HOST CALL SEQUENCE (what this file performs)
// -------------------------------------------------
//   loadAsioDriver(name)      - instantiate the driver's COM object by registry name
//   ASIOInit(&driverInfo)     - open the device
//   ASIOGetChannels           - how many inputs/outputs exist
//   ASIOGetBufferSize         - min/max/preferred/granularity of the block size
//   ASIOGetSampleRate         - current rate (set 48 kHz if the driver reports nonsense)
//   ASIOOutputReady           - whether the driver wants the low-latency "output ready" signal
//   ASIOCreateBuffers         - allocate double buffers for the channels we use, register callbacks
//   ASIOGetChannelInfo        - sample format + name of each of those channels
//   ASIOGetLatencies          - input/output latency (only valid after ASIOCreateBuffers)
//   ASIOStart                 - streaming begins; bufferSwitch(TimeInfo) fires every block
//   ... run ...
//   ASIOStop / ASIODisposeBuffers / ASIOExit / removeCurrentDriver
// =================================================================================================
#include "NxsSoundEngine.h"
#include "NxsChannelStrip.h"
#include "NxsSampleConvert.h"

#include "asiodrivers.h"

#include "public.sdk/source/vst/hosting/hostclasses.h"   // Vst::HostMessage, Vst::HostAttributeList
#include "public.sdk/source/vst/utility/stringconvert.h" // UTF-8 -> String128 for getName()

#include <algorithm>
#include <cstring>

// -------------------------------------------------------------------------------------------------
// The ASIO SDK keeps the loaded driver in a global defined in asiodrivers.cpp. loadAsioDriver() is
// defined there too but not declared in any header, so both are declared here.
// -------------------------------------------------------------------------------------------------
extern AsioDrivers* asioDrivers;
bool loadAsioDriver( char* name );

NxsSoundEngine* NxsSoundEngine::s_ActiveHost = nullptr;

// The one global engine (NexusSoundEngine NexusSoundEngine::globalSoundEngine in the main project).
NxsSoundEngine NxsSoundEngine::globalSoundEngine;

NxsSoundEngine::NxsSoundEngine()
{
	// FUNKNOWN_CTOR initializes the __funknownRefCount member that DECLARE_FUNKNOWN_METHODS declares.
	// It is never used (addRef/release below are constant), but leaving it uninitialized would be
	// sloppy.
	FUNKNOWN_CTOR

	// The SDK's PlugInterfaceSupport pre-registers the interfaces a standard host implements
	// (IComponent, IAudioProcessor, IEditController, IConnectionPoint, IUnitInfo, IInfoListener...),
	// so plugins can query support the same way they would in the SDK's own HostApplication.
	mPlugInterfaceSupport = owned( new Vst::PlugInterfaceSupport );
}

NxsSoundEngine::~NxsSoundEngine()
{
	Shutdown();
}

// =================================================================================================
// VST Host Interface (Vst::IHostApplication) - same implementation as NexusSoundEngine
// =================================================================================================

tresult PLUGIN_API NxsSoundEngine::getName( Vst::String128 name )
{
	return Vst::StringConvert::convert( NXS_HOST_NAME, name ) ? kResultTrue : kInternalError;
}

tresult PLUGIN_API NxsSoundEngine::createInstance( TUID cid, TUID _iid, void** obj )
{
	// A plugin asks for a message object to send between its component and controller.
	// HostMessage starts with a reference count of 1, which is handed to the caller.
	if( FUnknownPrivate::iidEqual( cid, Vst::IMessage::iid ) &&
		FUnknownPrivate::iidEqual( _iid, Vst::IMessage::iid ) )
	{
		*obj = new Vst::HostMessage;
		return kResultTrue;
	}
	// A plugin asks for an attribute list (key/value container used inside messages).
	if( FUnknownPrivate::iidEqual( cid, Vst::IAttributeList::iid ) &&
		FUnknownPrivate::iidEqual( _iid, Vst::IAttributeList::iid ) )
	{
		if( auto attributeList = Vst::HostAttributeList::make() )
		{
			*obj = attributeList.take(); // transfer the reference to the caller
			return kResultTrue;
		}
		return kOutOfMemory;
	}
	*obj = nullptr;
	return kResultFalse;
}

tresult PLUGIN_API NxsSoundEngine::queryInterface( const char* _iid, void** obj )
{
	// QUERY_INTERFACE returns from this function when _iid matches, so the order is the search order.
	QUERY_INTERFACE( _iid, obj, FUnknown::iid, Vst::IHostApplication )
	QUERY_INTERFACE( _iid, obj, Vst::IHostApplication::iid, Vst::IHostApplication )

	// Addition over NexusSoundEngine (mirrors the SDK's Vst::HostApplication): expose interface support.
	if( mPlugInterfaceSupport && mPlugInterfaceSupport->queryInterface( _iid, obj ) == kResultTrue )
		return kResultOk;

	*obj = nullptr;
	return kResultFalse;
}

// Not reference counted: the engine is a static object that lives for the whole process, so a plugin
// releasing its reference must never destroy it. Same as NexusSoundEngine::addRef/release.
uint32 PLUGIN_API NxsSoundEngine::addRef()
{
	return 1;
}

uint32 PLUGIN_API NxsSoundEngine::release()
{
	return 1;
}

// =================================================================================================
// Driver discovery
// =================================================================================================

std::vector<std::string> NxsSoundEngine::GetInstalledDriverNames()
{
	// AsioDrivers scans the registry in its constructor. A temporary instance is enough for listing;
	// it does not load (instantiate) any driver.
	constexpr long kMaxDrivers = 64;
	constexpr long kMaxNameLength = 32; // ASIO driver names are limited to 32 chars incl. '\0'
	std::vector<std::vector<char>> storage( kMaxDrivers, std::vector<char>( kMaxNameLength, '\0' ) );
	std::vector<char*> names( kMaxDrivers );
	for( long i = 0; i < kMaxDrivers; ++i )
		names[ i ] = storage[ i ].data();

	AsioDrivers drivers;
	const long count = drivers.getDriverNames( names.data(), kMaxDrivers );

	std::vector<std::string> result;
	for( long i = 0; i < count; ++i )
		result.emplace_back( names[ i ] );
	return result;
}

// =================================================================================================
// Initialization
// =================================================================================================

bool NxsSoundEngine::InitializeASIODevice( const std::string& driverName )
{
	if( mAsioInitialized )
	{
		NXS_WARN( "ASIO device already initialized. Shut down the running instance first" );
		return false;
	}
	if( s_ActiveHost && s_ActiveHost != this )
	{
		// ASIO allows exactly one loaded driver per process (the SDK uses globals).
		NXS_ERROR( "Another NxsSoundEngine already owns the ASIO driver" );
		return false;
	}

	// ---- Load the driver. loadAsioDriver takes a mutable char*, so copy into a local buffer. -----
	char name[ 64 ] = {};
	std::strncpy( name, driverName.c_str(), sizeof( name ) - 1 );
	NXS_LOG( "Loading ASIO driver '%s'", name );
	if( !loadAsioDriver( name ) )
	{
		NXS_ERROR( "Failed to load ASIO driver '%s' (is the name exactly as registered? see the list below)", name );
		for( const std::string& installed : GetInstalledDriverNames() )
			NXS_LOG( "  installed ASIO driver: '%s'", installed.c_str() );
		return false;
	}
	mDriverLoaded = true;
	s_ActiveHost = this;

	// ---- Open the device. -------------------------------------------------------------------------
	mDriverInfo = ASIODriverInfo {};
	mDriverInfo.asioVersion = 2;  // host supports ASIO 2
	mDriverInfo.sysRef = nullptr; // console application: no window handle to give the driver
	if( ASIOInit( &mDriverInfo ) != ASE_OK )
	{
		NXS_ERROR( "ASIOInit failed: %s", mDriverInfo.errorMessage );
		Shutdown();
		return false;
	}
	mAsioInitialized = true;
	NXS_VERBOSE( "asioVersion:   %ld", mDriverInfo.asioVersion );
	NXS_VERBOSE( "driverVersion: %ld", mDriverInfo.driverVersion );
	NXS_VERBOSE( "Name:          %s", mDriverInfo.name );
	NXS_VERBOSE( "ErrorMessage:  %s", mDriverInfo.errorMessage );

	// ---- Read the device configuration. --------------------------------------------------------
	const long staticDataResult = InitializeAsioStaticData();
	if( staticDataResult != 0 )
	{
		NXS_ERROR( "Reading the ASIO device configuration failed (step %ld)", staticDataResult );
		Shutdown();
		return false;
	}
	return true;
}

// -------------------------------------------------------------------------------------------------
// Same flow and return codes as NexusSoundEngine::InitializeAsioStaticData:
//   0 = ok, -1 channels, -2 buffer size, -3 sample rate, -5/-6 setting a sample rate failed,
//   -7 the driver cannot run at NXS_DEFAULT_SAMPLERATE.
// -------------------------------------------------------------------------------------------------
long NxsSoundEngine::InitializeAsioStaticData()
{
	if( ASIOGetChannels( &mInputChannels, &mOutputChannels ) != ASE_OK )
		return -1;
	NXS_LOG( "ASIOGetChannels (inputs: %ld, outputs: %ld)", mInputChannels, mOutputChannels );

	if( ASIOGetBufferSize( &mAsioBufferMinSize, &mAsioBufferMaxSize, &mAsioBufferPreferredSize, &mAsioBufferGranularity ) != ASE_OK )
		return -2;
	NXS_LOG( "ASIOGetBufferSize (min: %ld, max: %ld, preferred: %ld, granularity: %ld)",
			 mAsioBufferMinSize, mAsioBufferMaxSize, mAsioBufferPreferredSize, mAsioBufferGranularity );

	if( ASIOGetSampleRate( &mSampleRate ) != ASE_OK )
		return -3;
	NXS_LOG( "ASIOGetSampleRate (%.1f Hz)", mSampleRate );

	// Some drivers do not store their rate and report 0 (or garbage). In that case set a known rate.
	// (The original code returned -7 when ASIOCanSampleRate *succeeded*; the condition is inverted
	// here so the fallback actually runs when the rate is supported.)
	if( mSampleRate <= 0.0 || mSampleRate > 384000.0 )
	{
		if( ASIOCanSampleRate( NXS_DEFAULT_SAMPLERATE ) != ASE_OK )
			return -7;
		if( ASIOSetSampleRate( NXS_DEFAULT_SAMPLERATE ) != ASE_OK )
			return -5;
		if( ASIOGetSampleRate( &mSampleRate ) != ASE_OK )
			return -6;
		NXS_LOG( "ASIOSetSampleRate -> %.1f Hz", mSampleRate );
	}

	// ASIOOutputReady() returning ASE_OK means the driver wants to be told, after each buffer switch,
	// that the output buffers are filled (lets it cut one block of output latency).
	mOutputReady = ( ASIOOutputReady() == ASE_OK );
	NXS_VERBOSE( "ASIOOutputReady(): %s", mOutputReady ? "supported" : "not supported" );
	return 0;
}

// =================================================================================================
// Buffers
// =================================================================================================

ASIOError NxsSoundEngine::CreateAsioBuffers( long channelCount )
{
	if( !mAsioInitialized )
		return ASE_NotPresent;
	if( mBuffersCreated )
		return ASE_InvalidMode;

	// One input and one output per channel strip; never more than the device has.
	mActiveChannels = std::clamp( channelCount, 0L, std::min( mInputChannels, mOutputChannels ) );
	if( mActiveChannels <= 0 )
	{
		NXS_ERROR( "No channels to create buffers for (device has %ld in / %ld out)", mInputChannels, mOutputChannels );
		return ASE_InvalidParameter;
	}

	// Fill mBufferInfos without gaps: inputs first, then outputs (see the header for the layout).
	mBufferInfos.assign( static_cast< std::size_t >( mActiveChannels * 2 ), ASIOBufferInfo {} );
	for( long i = 0; i < mActiveChannels; ++i )
	{
		ASIOBufferInfo& input = mBufferInfos[ i ];
		input.isInput = ASIOTrue;
		input.channelNum = i;
		input.buffers[ 0 ] = input.buffers[ 1 ] = nullptr;

		ASIOBufferInfo& output = mBufferInfos[ mActiveChannels + i ];
		output.isInput = ASIOFalse;
		output.channelNum = i;
		output.buffers[ 0 ] = output.buffers[ 1 ] = nullptr;
	}

	// Register all four callbacks. bufferSwitch must not be null: drivers that don't use time info
	// call it instead of bufferSwitchTimeInfo.
	mAsioCallbacks.bufferSwitch = &NxsSoundEngine::OnBufferSwitch;
	mAsioCallbacks.bufferSwitchTimeInfo = &NxsSoundEngine::OnBufferSwitchTimeInfo;
	mAsioCallbacks.sampleRateDidChange = &NxsSoundEngine::OnSampleRateChange;
	mAsioCallbacks.asioMessage = &NxsSoundEngine::OnAsioMessage;

	ASIOError result = ASIOCreateBuffers( mBufferInfos.data(), mActiveChannels * 2, mAsioBufferPreferredSize, &mAsioCallbacks );
	if( result != ASE_OK )
	{
		NXS_ERROR( "ASIOCreateBuffers(%ld channels, %ld frames) failed with %ld", mActiveChannels, mAsioBufferPreferredSize, static_cast< long >( result ) );
		return result;
	}
	mBuffersCreated = true;

	// Sample format, name, and group of every channel we created buffers for.
	mChannelInfos.assign( mBufferInfos.size(), ASIOChannelInfo {} );
	for( std::size_t i = 0; i < mBufferInfos.size(); ++i )
	{
		mChannelInfos[ i ].channel = mBufferInfos[ i ].channelNum;
		mChannelInfos[ i ].isInput = mBufferInfos[ i ].isInput;
		result = ASIOGetChannelInfo( &mChannelInfos[ i ] );
		if( result != ASE_OK )
		{
			NXS_ERROR( "ASIOGetChannelInfo failed for buffer %zu", i );
			return result;
		}
	}

	// Latencies are often only valid after ASIOCreateBuffers().
	if( ASIOGetLatencies( &mInputLatency, &mOutputLatency ) == ASE_OK )
		NXS_LOG( "ASIOGetLatencies (input: %ld, output: %ld samples)", mInputLatency, mOutputLatency );

	return ASE_OK;
}

ASIOSampleType NxsSoundEngine::GetInputSampleType( long channel ) const
{
	return ( channel >= 0 && channel < mActiveChannels ) ? mChannelInfos[ channel ].type : -1;
}

ASIOSampleType NxsSoundEngine::GetOutputSampleType( long channel ) const
{
	return ( channel >= 0 && channel < mActiveChannels ) ? mChannelInfos[ mActiveChannels + channel ].type : -1;
}

std::string NxsSoundEngine::GetInputChannelName( long channel ) const
{
	return ( channel >= 0 && channel < mActiveChannels ) ? std::string( mChannelInfos[ channel ].name ) : std::string();
}

std::string NxsSoundEngine::GetOutputChannelName( long channel ) const
{
	return ( channel >= 0 && channel < mActiveChannels ) ? std::string( mChannelInfos[ mActiveChannels + channel ].name ) : std::string();
}

// =================================================================================================
// Start / stop / shut down
// =================================================================================================

bool NxsSoundEngine::Start()
{
	if( !mBuffersCreated )
	{
		NXS_ERROR( "Start() called before CreateAsioBuffers()" );
		return false;
	}
	if( !m_Strips || static_cast< long >( m_Strips->size() ) < mActiveChannels )
	{
		NXS_ERROR( "Start() needs one channel strip per active channel (%ld)", mActiveChannels );
		return false;
	}
	if( ASIOStart() != ASE_OK )
	{
		NXS_ERROR( "ASIOStart failed" );
		return false;
	}
	mStarted = true;
	return true;
}

bool NxsSoundEngine::Stop()
{
	if( !mStarted )
		return true;
	// ASIOStop() returns only after the driver has stopped calling the buffer switch, so it is safe
	// to tear down the channel strips afterwards.
	const bool ok = ( ASIOStop() == ASE_OK );
	mStarted = false;
	return ok;
}

void NxsSoundEngine::Shutdown()
{
	Stop();
	if( mBuffersCreated )
	{
		ASIODisposeBuffers();
		mBuffersCreated = false;
	}
	if( mAsioInitialized )
	{
		ASIOExit(); // also calls asioDrivers->removeCurrentDriver() inside the SDK
		mAsioInitialized = false;
		mDriverLoaded = false;
	}
	if( mDriverLoaded && asioDrivers )
	{
		// Driver was loaded but ASIOInit failed: release the COM object ourselves.
		asioDrivers->removeCurrentDriver();
		mDriverLoaded = false;
	}
	if( s_ActiveHost == this )
		s_ActiveHost = nullptr;
}

// =================================================================================================
// ASIO callbacks (driver thread)
// =================================================================================================

// -------------------------------------------------------------------------------------------------
// The heart of the host. Called once per ASIO block. For every channel i:
//     ASIO input i  ->  strips[i] (convert, VST3 process, convert back)  ->  ASIO output i
// doubleBufferIndex (0 or 1) selects the half of the double buffer the driver is NOT currently
// using, which is the one the host must read from / write to during this callback.
// -------------------------------------------------------------------------------------------------
void NxsSoundEngine::ProcessBlock( long doubleBufferIndex )
{
	const std::vector<NxsChannelStrip*>& strips = *m_Strips;
	for( long channel = 0; channel < mActiveChannels; ++channel )
	{
		const ASIOBufferInfo& inputInfo = mBufferInfos[ channel ];
		const ASIOBufferInfo& outputInfo = mBufferInfos[ mActiveChannels + channel ];
		const ASIOChannelInfo& inputChannel = mChannelInfos[ channel ];
		const ASIOChannelInfo& outputChannel = mChannelInfos[ mActiveChannels + channel ];

		strips[ channel ]->ProcessAudioForChannel( inputInfo.buffers[ doubleBufferIndex ], inputChannel.type,
												   outputInfo.buffers[ doubleBufferIndex ], outputChannel.type,
												   mAsioBufferPreferredSize );
	}

	// Tell the driver the outputs are ready (only if it asked for this optimization).
	if( mOutputReady )
		ASIOOutputReady();

	mBufferSwitchCount.fetch_add( 1, std::memory_order_relaxed );
}

ASIOTime* NxsSoundEngine::OnBufferSwitchTimeInfo( ASIOTime* timeInfo, long doubleBufferIndex, ASIOBool /*directProcess*/ )
{
	if( s_ActiveHost && s_ActiveHost->m_Strips )
		s_ActiveHost->ProcessBlock( doubleBufferIndex );
	return timeInfo;
}

void NxsSoundEngine::OnBufferSwitch( long doubleBufferIndex, ASIOBool directProcess )
{
	// Drivers that do not support time info call this variant. The work is identical.
	OnBufferSwitchTimeInfo( nullptr, doubleBufferIndex, directProcess );
}

void NxsSoundEngine::OnSampleRateChange( ASIOSampleRate /*sampleRate*/ )
{
	// The plugins were set up for the old rate. A real desk would stop, re-run setupProcessing and
	// restart. This test host flags it so main() can report it and exit cleanly.
	if( s_ActiveHost )
		s_ActiveHost->mResetRequested.store( true, std::memory_order_relaxed );
}

// -------------------------------------------------------------------------------------------------
// asioMessage: the driver asks the host what it supports, or notifies it of events.
// Return values follow the ASIO SDK documentation (asio.h, "asioMessage selectors").
// -------------------------------------------------------------------------------------------------
long NxsSoundEngine::OnAsioMessage( long selector, long value, void* /*message*/, double* /*opt*/ )
{
	switch( selector )
	{
		case kAsioSelectorSupported:
			// "Do you understand selector <value>?"
			return ( value == kAsioResetRequest || value == kAsioEngineVersion || value == kAsioResyncRequest ||
					 value == kAsioLatenciesChanged || value == kAsioSupportsTimeInfo ) ? 1L : 0L;

		case kAsioEngineVersion:
			return 2L; // this host implements ASIO 2

		case kAsioResetRequest:
			// The driver needs to be reset (e.g. its settings panel changed the buffer size). That must
			// not happen inside a callback; flag it so main() can stop and the user can restart.
			if( s_ActiveHost )
				s_ActiveHost->mResetRequested.store( true, std::memory_order_relaxed );
			return 1L;

		case kAsioResyncRequest:
			return 1L; // nothing to resynchronize: every block is processed independently

		case kAsioLatenciesChanged:
			return 1L; // acknowledged; latencies are only informational here

		case kAsioSupportsTimeInfo:
			return 1L; // yes: the driver should call bufferSwitchTimeInfo

		case kAsioSupportsTimeCode:
			return 0L; // no time code needed

		default:
			return 0L;
	}
}
