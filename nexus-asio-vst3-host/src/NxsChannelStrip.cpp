// =================================================================================================
// NxsChannelStrip.cpp
// -------------------------------------------------------------------------------------------------
// Implementation of one channel strip = one VST3 plugin instance processing one mono ASIO channel.
// See NxsChannelStrip.h for the overall design, threading rules and where this code came from.
//
// THE VST3 HOST CALL SEQUENCE (what StartChannelStrip performs, in this exact order)
// ---------------------------------------------------------------------------------
// The VST3 specification ("Audio Processor Call Sequence" / "Edit Controller Call Sequence") requires
// the host to bring a plugin up in a specific order. Each step below is a separate helper function:
//
//   1. factory.createInstance<IComponent>(classID)             CreateComponentAndController()
//   2. component->initialize(hostContext)                        "
//   3. create + initialize the IEditController                   "
//      (separate object via getControllerClassId, or the component itself for single-component FX)
//   4. connect component <-> controller IConnectionPoints        ConnectComponentAndController()
//   5. component->getState -> controller->setComponentState      SyncControllerWithComponentState()
//   6. controller->setComponentHandler(this)                     StartChannelStrip()
//   7. processor->setBusArrangements(mono in, mono out)          ConfigureMonoBuses()
//   8. component->activateBus(main in/out = on, others = off)    "
//   9. processor->setupProcessing(rate, block size, 32-bit)      StartChannelStrip()
//  10. component->setActive(true)                                "
//  11. processor->setProcessing(true)                            "
//  12. controller->createView(kEditor) -> view->setFrame(frame)  CreateView()
//      (+ view->attached(hidden HWND) only if NMSATTACHVIEW=1)
//  ... process() is called from the ASIO thread ...
//  Shut-down is the exact reverse (StopChannelStrip): the view goes first, because the spec requires
//  every IPlugView to be released before its controller is terminated.
// =================================================================================================
#include "NxsChannelStrip.h"
#include "NxsSampleConvert.h"

#include "pluginterfaces/vst/ivstchannelcontextinfo.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

#ifdef _WIN32
#include <windows.h> // hidden HWND for the optional IPlugView::attached() (see CreateView)
#endif

#include <algorithm>
#include <cctype>
#include <cstring>
#include <regex>

namespace
{
	// ---------------------------------------------------------------------------------------------
	// UTF-16 (VST3 String128) -> UTF-8 std::string, for titles/units/display strings.
	// ---------------------------------------------------------------------------------------------
	std::string ToUtf8( const Vst::TChar* text )
	{
		return Vst::StringConvert::convert( text );
	}

	// ---------------------------------------------------------------------------------------------
	// Lower-cases an ASCII string (used for the "contains 'send'" fallback search).
	// ---------------------------------------------------------------------------------------------
	std::string ToLower( std::string text )
	{
		std::transform( text.begin(), text.end(), text.begin(),
						[] ( unsigned char c ) { return static_cast< char >( std::tolower( c ) ); } );
		return text;
	}

	// ---------------------------------------------------------------------------------------------
	// Human readable list of the ParameterInfo flags, for DumpParameters().
	// ---------------------------------------------------------------------------------------------
	std::string DescribeParameterFlags( int32 flags )
	{
		std::string text;
		auto add = [ &text ] ( const char* name ) { if( !text.empty() ) text += '|'; text += name; };
		if( flags & Vst::ParameterInfo::kCanAutomate )     add( "automate" );
		if( flags & Vst::ParameterInfo::kIsReadOnly )      add( "readonly" );
		if( flags & Vst::ParameterInfo::kIsWrapAround )    add( "wrap" );
		if( flags & Vst::ParameterInfo::kIsList )          add( "list" );
		if( flags & Vst::ParameterInfo::kIsHidden )        add( "hidden" );
		if( flags & Vst::ParameterInfo::kIsProgramChange ) add( "program" );
		if( flags & Vst::ParameterInfo::kIsBypass )        add( "bypass" );
		return text.empty() ? "-" : text;
	}

	// ---------------------------------------------------------------------------------------------
	// Name of a speaker arrangement for logging (only the ones a channel strip is likely to use).
	// ---------------------------------------------------------------------------------------------
	const char* DescribeArrangement( Vst::SpeakerArrangement arrangement )
	{
		if( arrangement == Vst::SpeakerArr::kEmpty )  return "empty";
		if( arrangement == Vst::SpeakerArr::kMono )   return "mono";
		if( arrangement == Vst::SpeakerArr::kStereo ) return "stereo";
		return "other";
	}
}

// =================================================================================================
// Construction / destruction
// =================================================================================================

NxsChannelStrip::~NxsChannelStrip()
{
	// Safe to call more than once; makes sure a strip that was never explicitly stopped still
	// deactivates and releases its plugin instance before the module (DLL) is unloaded.
	StopChannelStrip();
}

// =================================================================================================
// Start-up
// =================================================================================================

bool NxsChannelStrip::StartChannelStrip( const VST3::Hosting::PluginFactory& factory,
										 const VST3::Hosting::ClassInfo& classInfo,
										 FUnknown* hostContext,
										 double sampleRate,
										 int32 maxBlockSize )
{
	ChannelStripEffect.classInfo = classInfo;
	NXS_VERBOSE( "[%s] Starting channel strip '%s' (%s)", Name.c_str(), classInfo.name().c_str(), classInfo.vendor().c_str() );

	// ---- Steps 1-3: create and initialize the component and its edit controller -----------------
	if( !CreateComponentAndController( factory, hostContext ) )
		return false;

	// ---- Step 4: let the two halves talk to each other (private plugin messages) ----------------
	ConnectComponentAndController();

	// ---- Step 5: make the controller's parameters match the processor's initial state ----------
	SyncControllerWithComponentState();

	// ---- Step 6: give the controller a way to report its own parameter edits back to the host ---
	if( ChannelStripEffect.editControllerPtr )
		ChannelStripEffect.editControllerPtr->setComponentHandler( this );

	// Optional nicety carried over from _project's Channel.cpp: tell the plugin which desk channel
	// it is on (name, number, colour). Channel strips often display this in their UI.
	SendChannelContextInfo();

	// ---- Steps 7-8: mono in / mono out on the main buses, everything else off -------------------
	if( !ConfigureMonoBuses() )
		return false;

	// ---- Step 9: tell the processor the sample rate, block size and sample format ---------------
	Vst::IAudioProcessor* processor = ChannelStripEffect.audioProcessorPtr.get();
	if( processor->canProcessSampleSize( Vst::kSample32 ) != kResultTrue )
	{
		NXS_ERROR( "[%s] Plugin cannot process 32-bit float samples", Name.c_str() );
		return false;
	}

	Vst::ProcessSetup setup {};
	setup.processMode = Vst::kRealtime;          // we are a live host, process() is time-critical
	setup.symbolicSampleSize = Vst::kSample32;   // float buffers
	setup.maxSamplesPerBlock = maxBlockSize;     // == ASIO buffer size; every block is this size
	setup.sampleRate = sampleRate;               // == ASIO sample rate
	if( processor->setupProcessing( setup ) != kResultOk )
	{
		NXS_ERROR( "[%s] IAudioProcessor::setupProcessing(%.0f Hz, %d frames) failed", Name.c_str(), sampleRate, maxBlockSize );
		return false;
	}

	// Buffers and ProcessData must exist before the first process() call. Allocated here (main
	// thread) so the audio thread never allocates.
	if( !PrepareProcessBuffers( maxBlockSize ) )
		return false;
	processContext.sampleRate = sampleRate;

	// ---- Step 10: activate. From now on the plugin may allocate its DSP resources --------------
	if( ChannelStripEffect.componentPtr->setActive( true ) != kResultOk )
	{
		NXS_ERROR( "[%s] IComponent::setActive(true) failed", Name.c_str() );
		return false;
	}
	bComponentActive = true;

	// ---- Step 11: processing state on. Done here on the main thread, before ASIOStart(), so it is
	// guaranteed to happen-before the first process() call on the ASIO thread. ------------------
	const tresult processingResult = processor->setProcessing( true );
	if( processingResult == kResultOk )
		bProcessingStarted = true;
	else if( processingResult != kNotImplemented ) // kNotImplemented is allowed by the spec
		NXS_WARN( "[%s] IAudioProcessor::setProcessing(true) returned %d; continuing", Name.c_str(), static_cast< int >( processingResult ) );

	bActive = true;
	NXS_VERBOSE( "[%s] Channel strip active (%.0f Hz, %d frames)", Name.c_str(), sampleRate, maxBlockSize );

	// ---- Step 12: create the editor's IPlugView (no visible window). A missing view does not stop
	// audio processing, so the result is reported rather than treated as a start-up failure. --------
	if( !CreateView() )
		NXS_WARN( "[%s] No IPlugView was created for this instance", Name.c_str() );
	return true;
}

// -------------------------------------------------------------------------------------------------
// Steps 1-3. This replaces Vst::PlugProvider (which the skeleton used) so the SDK's 'base' library
// does not have to be compiled. The logic is the same as PlugProvider::setupPlugin().
// -------------------------------------------------------------------------------------------------
bool NxsChannelStrip::CreateComponentAndController( const VST3::Hosting::PluginFactory& factory, FUnknown* hostContext )
{
	FChannelStripEffect& effect = ChannelStripEffect;

	// Step 1: instantiate the processing component from the factory.
	effect.componentPtr = factory.createInstance<Vst::IComponent>( effect.classInfo.ID() );
	if( !effect.componentPtr )
	{
		NXS_ERROR( "[%s] Factory could not create the IComponent of '%s'", Name.c_str(), effect.classInfo.name().c_str() );
		return false;
	}

	// Step 2: initialize it with the host context (our Vst::HostApplication).
	if( effect.componentPtr->initialize( hostContext ) != kResultOk )
	{
		NXS_ERROR( "[%s] IComponent::initialize() failed", Name.c_str() );
		effect.componentPtr = nullptr;
		return false;
	}
	effect.bComponentInitialized = true;

	// Every audio effect must implement IAudioProcessor on its component object.
	effect.audioProcessorPtr = FUnknownPtr<Vst::IAudioProcessor>( effect.componentPtr.get() );
	if( !effect.audioProcessorPtr )
	{
		NXS_ERROR( "[%s] Component does not implement IAudioProcessor", Name.c_str() );
		return false;
	}

	// Step 3a: the normal case - the controller is a separate class, identified by the component.
	TUID controllerClassId {};
	if( effect.componentPtr->getControllerClassId( controllerClassId ) == kResultTrue )
	{
		effect.editControllerPtr = factory.createInstance<Vst::IEditController>( VST3::UID::fromTUID( controllerClassId ) );
		if( effect.editControllerPtr )
		{
			if( effect.editControllerPtr->initialize( hostContext ) == kResultOk )
			{
				effect.bControllerInitialized = true;
			}
			else
			{
				NXS_WARN( "[%s] IEditController::initialize() failed; sends will only reach the processor", Name.c_str() );
				effect.editControllerPtr = nullptr;
			}
		}
	}

	// Step 3b: "single component" effects implement IEditController on the component itself.
	// That object is already initialized, so it must not be initialized/terminated again.
	if( !effect.editControllerPtr )
	{
		FUnknownPtr<Vst::IEditController> singleComponentController( effect.componentPtr.get() );
		if( singleComponentController )
		{
			effect.editControllerPtr = singleComponentController;
			effect.bSingleComponent = true;
		}
	}

	if( !effect.editControllerPtr )
		NXS_WARN( "[%s] Plugin has no edit controller; parameters can only be set on the processor", Name.c_str() );

	return true;
}

// -------------------------------------------------------------------------------------------------
// Step 4. Component and controller exchange private messages (meters, analysis data, etc.) through
// IConnectionPoint. Not needed for single-component plugins (they are one object).
// -------------------------------------------------------------------------------------------------
void NxsChannelStrip::ConnectComponentAndController()
{
	if( !ChannelStripEffect.editControllerPtr || ChannelStripEffect.bSingleComponent )
		return;

	componentConnection = FUnknownPtr<Vst::IConnectionPoint>( ChannelStripEffect.componentPtr.get() );
	controllerConnection = FUnknownPtr<Vst::IConnectionPoint>( ChannelStripEffect.editControllerPtr.get() );
	if( componentConnection && controllerConnection )
	{
		componentConnection->connect( controllerConnection );
		controllerConnection->connect( componentConnection );
		bConnected = true;
	}
}

void NxsChannelStrip::DisconnectComponentAndController()
{
	if( bConnected && componentConnection && controllerConnection )
	{
		componentConnection->disconnect( controllerConnection );
		controllerConnection->disconnect( componentConnection );
	}
	bConnected = false;
	componentConnection = nullptr;
	controllerConnection = nullptr;
}

// -------------------------------------------------------------------------------------------------
// Step 5. The spec requires the host to transfer the component's state to the controller after
// both are created, so the controller's parameter values reflect the processor's actual settings.
// -------------------------------------------------------------------------------------------------
void NxsChannelStrip::SyncControllerWithComponentState()
{
	if( !ChannelStripEffect.editControllerPtr || ChannelStripEffect.bSingleComponent )
		return;

	IPtr<MemoryStream> stream = owned( new MemoryStream() );
	if( ChannelStripEffect.componentPtr->getState( stream ) == kResultTrue )
	{
		int64 ignoredPosition = 0;
		stream->seek( 0, IBStream::kIBSeekSet, &ignoredPosition ); // rewind before reading it back
		ChannelStripEffect.editControllerPtr->setComponentState( stream );
	}
}

// -------------------------------------------------------------------------------------------------
// Steps 7-8. Ask for a mono main input and mono main output (the user asked for mono channels).
//
// A plugin is allowed to refuse an arrangement. If it refuses mono, stereo is tried, and in every
// case the arrangement the plugin actually ended up with is read back and used to size the buffers.
// When the plugin runs in stereo, the mono ASIO input is copied to both input channels and only the
// left output channel is written back to the ASIO output (see ProcessAudioForChannel).
//
// Any extra buses (e.g. a side-chain input) keep their current arrangement but are deactivated.
// -------------------------------------------------------------------------------------------------
bool NxsChannelStrip::ConfigureMonoBuses()
{
	Vst::IComponent* component = ChannelStripEffect.componentPtr.get();
	Vst::IAudioProcessor* processor = ChannelStripEffect.audioProcessorPtr.get();

	const int32 inputBusCount = component->getBusCount( Vst::kAudio, Vst::kInput );
	const int32 outputBusCount = component->getBusCount( Vst::kAudio, Vst::kOutput );
	if( inputBusCount < 1 || outputBusCount < 1 )
	{
		NXS_ERROR( "[%s] Plugin needs at least one audio input and one output bus (has %d in, %d out)",
				   Name.c_str(), inputBusCount, outputBusCount );
		return false;
	}

	// Start from the plugin's current arrangement for every bus, then override the main buses.
	std::vector<Vst::SpeakerArrangement> inputArrangements( inputBusCount, Vst::SpeakerArr::kEmpty );
	std::vector<Vst::SpeakerArrangement> outputArrangements( outputBusCount, Vst::SpeakerArr::kEmpty );
	for( int32 bus = 0; bus < inputBusCount; ++bus )
		processor->getBusArrangement( Vst::kInput, bus, inputArrangements[ bus ] );
	for( int32 bus = 0; bus < outputBusCount; ++bus )
		processor->getBusArrangement( Vst::kOutput, bus, outputArrangements[ bus ] );

	inputArrangements[ 0 ] = Vst::SpeakerArr::kMono;
	outputArrangements[ 0 ] = Vst::SpeakerArr::kMono;
	if( processor->setBusArrangements( inputArrangements.data(), inputBusCount,
									   outputArrangements.data(), outputBusCount ) != kResultTrue )
	{
		NXS_VERBOSE( "[%s] Plugin refused mono main buses; trying stereo", Name.c_str() );
		inputArrangements[ 0 ] = Vst::SpeakerArr::kStereo;
		outputArrangements[ 0 ] = Vst::SpeakerArr::kStereo;
		processor->setBusArrangements( inputArrangements.data(), inputBusCount,
									   outputArrangements.data(), outputBusCount );
	}

	// Read back what the plugin actually accepted; that is what the buffers must match.
	for( int32 bus = 0; bus < inputBusCount; ++bus )
		processor->getBusArrangement( Vst::kInput, bus, inputArrangements[ bus ] );
	for( int32 bus = 0; bus < outputBusCount; ++bus )
		processor->getBusArrangement( Vst::kOutput, bus, outputArrangements[ bus ] );

	if( Vst::SpeakerArr::getChannelCount( inputArrangements[ 0 ] ) < 1 ||
		Vst::SpeakerArr::getChannelCount( outputArrangements[ 0 ] ) < 1 )
	{
		NXS_ERROR( "[%s] Plugin's main bus has no channels after negotiation", Name.c_str() );
		return false;
	}
	NXS_VERBOSE( "[%s] Main buses: in=%s, out=%s", Name.c_str(),
				 DescribeArrangement( inputArrangements[ 0 ] ), DescribeArrangement( outputArrangements[ 0 ] ) );

	// Activate only the main audio buses; deactivate side-chains, aux outs and all event buses.
	for( int32 bus = 0; bus < inputBusCount; ++bus )
		component->activateBus( Vst::kAudio, Vst::kInput, bus, bus == 0 );
	for( int32 bus = 0; bus < outputBusCount; ++bus )
		component->activateBus( Vst::kAudio, Vst::kOutput, bus, bus == 0 );
	for( int32 bus = 0; bus < component->getBusCount( Vst::kEvent, Vst::kInput ); ++bus )
		component->activateBus( Vst::kEvent, Vst::kInput, bus, false );
	for( int32 bus = 0; bus < component->getBusCount( Vst::kEvent, Vst::kOutput ); ++bus )
		component->activateBus( Vst::kEvent, Vst::kOutput, bus, false );

	// Record the channel count of every bus; PrepareProcessBuffers() sizes the storage from this.
	inputStorage.assign( inputBusCount, {} );
	outputStorage.assign( outputBusCount, {} );
	for( int32 bus = 0; bus < inputBusCount; ++bus )
		inputStorage[ bus ].resize( Vst::SpeakerArr::getChannelCount( inputArrangements[ bus ] ) );
	for( int32 bus = 0; bus < outputBusCount; ++bus )
		outputStorage[ bus ].resize( Vst::SpeakerArr::getChannelCount( outputArrangements[ bus ] ) );
	return true;
}

// -------------------------------------------------------------------------------------------------
// Tells the plugin the channel's name, 1-based index and colour (IInfoListener). Same as the block in
// _project's AudioBus::StartChannelStrip, using the SDK's UTF-8 -> UTF-16 converter.
// -------------------------------------------------------------------------------------------------
void NxsChannelStrip::SendChannelContextInfo()
{
	FUnknownPtr<Vst::ChannelContext::IInfoListener> infoListener( ChannelStripEffect.editControllerPtr.get() );
	if( !infoListener )
		return; // optional interface; most plugins don't implement it

	IPtr<Vst::IAttributeList> attributes = Vst::HostAttributeList::make();
	if( !attributes )
		return;

	const std::u16string name16 = Vst::StringConvert::convert( Name );
	attributes->setString( Vst::ChannelContext::kChannelNameKey, Vst::toTChar( name16 ) );
	attributes->setInt( Vst::ChannelContext::kChannelNameLengthKey, static_cast< int64 >( name16.size() ) );
	attributes->setInt( Vst::ChannelContext::kChannelIndexKey, static_cast< int64 >( Number ) + 1 );
	attributes->setInt( Vst::ChannelContext::kChannelColorKey, Color );
	infoListener->setChannelContextInfos( attributes );
}

// -------------------------------------------------------------------------------------------------
// Allocates every buffer and fills in the ProcessData that process() receives. Nothing in here may
// be done on the audio thread, which is why it runs during start-up.
// -------------------------------------------------------------------------------------------------
bool NxsChannelStrip::PrepareProcessBuffers( int32 maxBlockSize )
{
	if( maxBlockSize <= 0 )
	{
		NXS_ERROR( "[%s] Invalid block size %d", Name.c_str(), maxBlockSize );
		return false;
	}
	maxFrames = maxBlockSize;

	// Builds storage + pointer arrays + AudioBusBuffers for one direction (inputs or outputs).
	// Buffers start zeroed, so deactivated buses always present silence.
	auto build = [ maxBlockSize ] ( std::vector<std::vector<std::vector<float>>>& storage,
									std::vector<std::vector<Vst::Sample32*>>& pointers,
									std::vector<Vst::AudioBusBuffers>& buses )
		{
			pointers.assign( storage.size(), {} );
			buses.assign( storage.size(), Vst::AudioBusBuffers {} );
			for( std::size_t bus = 0; bus < storage.size(); ++bus )
			{
				for( auto& channel : storage[ bus ] )
					channel.assign( static_cast< std::size_t >( maxBlockSize ), 0.0f );
				for( auto& channel : storage[ bus ] )
					pointers[ bus ].push_back( channel.data() );

				buses[ bus ].numChannels = static_cast< int32 >( storage[ bus ].size() );
				buses[ bus ].silenceFlags = 0;
				buses[ bus ].channelBuffers32 = pointers[ bus ].empty() ? nullptr : pointers[ bus ].data();
			}
		};
	build( inputStorage, inputChannelPointers, inputBuses );
	build( outputStorage, outputChannelPointers, outputBuses );
	passThroughScratch.assign( static_cast< std::size_t >( maxBlockSize ), 0.0f );

	// Parameter change containers. setMaxParameters() pre-allocates the queues, so adding up to that
	// many parameter changes per block never allocates on the audio thread.
	inputParameterChanges.setMaxParameters( NXS_MAX_SENDS );
	const int32 parameterCount = ChannelStripEffect.editControllerPtr ? ChannelStripEffect.editControllerPtr->getParameterCount() : 0;
	outputParameterChanges.setMaxParameters( std::max<int32>( parameterCount, 64 ) );

	// Transport information. The desk is "always playing" at a nominal 120 BPM 4/4; a channel strip
	// does not depend on tempo, but some plugins misbehave if no ProcessContext is provided at all.
	processContext = Vst::ProcessContext {};
	processContext.state = Vst::ProcessContext::kPlaying | Vst::ProcessContext::kTempoValid | Vst::ProcessContext::kTimeSigValid;
	processContext.tempo = 120.0;
	processContext.timeSigNumerator = 4;
	processContext.timeSigDenominator = 4;
	processContext.projectTimeSamples = 0;

	// The ProcessData struct is reused for every block; only numSamples changes per call.
	processData = Vst::ProcessData {};
	processData.processMode = Vst::kRealtime;
	processData.symbolicSampleSize = Vst::kSample32;
	processData.numSamples = 0;
	processData.numInputs = static_cast< int32 >( inputBuses.size() );
	processData.numOutputs = static_cast< int32 >( outputBuses.size() );
	processData.inputs = inputBuses.empty() ? nullptr : inputBuses.data();
	processData.outputs = outputBuses.empty() ? nullptr : outputBuses.data();
	processData.inputParameterChanges = &inputParameterChanges;
	processData.outputParameterChanges = &outputParameterChanges;
	processData.inputEvents = nullptr;   // event buses are deactivated
	processData.outputEvents = nullptr;
	processData.processContext = &processContext;
	return true;
}

// =================================================================================================
// Shut-down (reverse of start-up)
// =================================================================================================

void NxsChannelStrip::StopChannelStrip()
{
	FChannelStripEffect& effect = ChannelStripEffect;
	bActive = false;

	// The editor view must be gone before the controller is terminated (VST3 spec).
	DestroyView();

	if( bProcessingStarted && effect.audioProcessorPtr )
		effect.audioProcessorPtr->setProcessing( false );
	bProcessingStarted = false;

	if( bComponentActive && effect.componentPtr )
		effect.componentPtr->setActive( false );
	bComponentActive = false;

	DisconnectComponentAndController();

	if( effect.editControllerPtr )
	{
		effect.editControllerPtr->setComponentHandler( nullptr );
		// Only a separately created controller is terminated here; a single-component controller is
		// the component itself and is terminated just below.
		if( effect.bControllerInitialized && !effect.bSingleComponent )
			effect.editControllerPtr->terminate();
	}
	effect.bControllerInitialized = false;

	if( effect.bComponentInitialized && effect.componentPtr )
		effect.componentPtr->terminate();
	effect.bComponentInitialized = false;

	// Releasing the IPtrs drops the last references; the plugin objects are destroyed here, which
	// must happen BEFORE the module (DLL) is unloaded by main().
	effect.editControllerPtr = nullptr;
	effect.audioProcessorPtr = nullptr;
	effect.componentPtr = nullptr;
	effect.bSingleComponent = false;
}

// =================================================================================================
// Editor view (IPlugView)
// =================================================================================================

bool NxsChannelStrip::CreateView()
{
	if( HasView() )
		return true; // already created (CreateView is safe to call again)

	Vst::IEditController* controller = ChannelStripEffect.editControllerPtr.get();
	if( !controller )
	{
		NXS_WARN( "[%s] Cannot create IPlugView: the plugin has no edit controller", Name.c_str() );
		return false;
	}

	// createView() hands back a NEW reference (count 1), so it is adopted with owned() rather than
	// add-ref'ed again; the IPtr then releases it exactly once in DestroyView().
	// The skeleton's version (in _project's Channel.cpp) never released the view, leaking it.
	IPtr<IPlugView> view = owned( controller->createView( Vst::ViewType::kEditor ) );
	if( !view )
	{
		NXS_WARN( "[%s] IEditController::createView(\"%s\") returned null (plugin has no editor?)",
				  Name.c_str(), Vst::ViewType::kEditor );
		return false;
	}

	// This host can only ever provide Win32 parents, so a view that can't live in an HWND is unusable
	// here. It is still kept (the controller has done whatever setup creating the view triggers),
	// but it is never attached.
	const bool bSupportsHwnd = ( view->isPlatformTypeSupported( kPlatformTypeHWND ) == kResultTrue );
	if( !bSupportsHwnd )
		NXS_WARN( "[%s] IPlugView does not support '%s' parents", Name.c_str(), kPlatformTypeHWND );

	// The frame must be set before attached() so the plugin can request a resize at any time after.
	view->setFrame( &plugFrame );

	ViewRect size {};
	view->getSize( &size );
	ChannelStripEffect.plugViewPtr = view;
	NXS_VERBOSE( "[%s] IPlugView created (%d x %d, HWND %s)", Name.c_str(), size.getWidth(), size.getHeight(),
				 bSupportsHwnd ? "supported" : "not supported" );

#ifdef _WIN32
	// Optional: attach to a hidden window. WS_POPUP with no WS_VISIBLE and no ShowWindow() call means
	// the window exists (so the plugin can create its child windows inside it) but never appears.
	// It belongs to the main thread, whose run loop in main.cpp pumps its messages.
	if( bAttachViewToHiddenWindow && bSupportsHwnd )
	{
		const int width = std::max<int32>( size.getWidth(), 1 );
		const int height = std::max<int32>( size.getHeight(), 1 );
		HWND window = CreateWindowExW( WS_EX_TOOLWINDOW, L"STATIC", L"NxsPlugViewHost", WS_POPUP | WS_CLIPCHILDREN,
									   0, 0, width, height, nullptr, nullptr, GetModuleHandleW( nullptr ), nullptr );
		if( !window )
		{
			NXS_WARN( "[%s] Could not create the hidden window for the IPlugView (error %lu)", Name.c_str(), GetLastError() );
		}
		else if( view->attached( window, kPlatformTypeHWND ) != kResultTrue )
		{
			NXS_WARN( "[%s] IPlugView::attached() failed; the view stays created but detached", Name.c_str() );
			DestroyWindow( window );
		}
		else
		{
			hiddenViewWindow = window;
			bViewAttached = true;
			NXS_VERBOSE( "[%s] IPlugView attached to a hidden window", Name.c_str() );
		}
	}
#endif
	return true;
}

void NxsChannelStrip::DestroyView()
{
	IPtr<IPlugView>& view = ChannelStripEffect.plugViewPtr;
	if( view )
	{
		// Reverse of CreateView: detach, clear the frame, then drop our (only) reference.
		if( bViewAttached )
			view->removed();
		view->setFrame( nullptr );
		view = nullptr;
	}
	bViewAttached = false;

#ifdef _WIN32
	// The plugin's child windows were destroyed by removed(); now the hidden parent can go.
	if( hiddenViewWindow )
		DestroyWindow( static_cast< HWND >( hiddenViewWindow ) );
#endif
	hiddenViewWindow = nullptr;
}

// -------------------------------------------------------------------------------------------------
// NxsPlugFrame
// -------------------------------------------------------------------------------------------------

tresult PLUGIN_API NxsPlugFrame::resizeView( IPlugView* view, ViewRect* newSize )
{
	if( !view || !newSize )
		return kInvalidArgument;

#ifdef _WIN32
	// Resize the hidden parent (if the view is attached) so the plugin's child window fits it.
	if( owner.hiddenViewWindow )
		SetWindowPos( static_cast< HWND >( owner.hiddenViewWindow ), nullptr, 0, 0,
					  newSize->getWidth(), newSize->getHeight(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE );
#endif
	NXS_VERBOSE( "[%s] IPlugFrame::resizeView(%d x %d)", owner.Name.c_str(), newSize->getWidth(), newSize->getHeight() );

	// Per the spec's resize sequence, the host confirms the new size with onSize().
	return view->onSize( newSize );
}

tresult PLUGIN_API NxsPlugFrame::queryInterface( const TUID _iid, void** obj )
{
	if( FUnknownPrivate::iidEqual( _iid, IPlugFrame::iid ) || FUnknownPrivate::iidEqual( _iid, FUnknown::iid ) )
	{
		*obj = static_cast< IPlugFrame* >( this );
		addRef();
		return kResultOk;
	}
	*obj = nullptr;
	return kNoInterface;
}

// =================================================================================================
// Parameters and sends
// =================================================================================================

void NxsChannelStrip::DumpParameters() const
{
	Vst::IEditController* controller = ChannelStripEffect.editControllerPtr.get();
	if( !controller )
	{
		NXS_WARN( "[%s] No edit controller; cannot list parameters", Name.c_str() );
		return;
	}

	const int32 count = controller->getParameterCount();
	NXS_LOG( "[%s] '%s' has %d parameters:", Name.c_str(), ChannelStripEffect.classInfo.name().c_str(), count );
	NXS_LOG( "  %-6s %-10s %-40s %-10s %-8s %-8s %s", "index", "id", "title", "units", "default", "current", "flags" );
	for( int32 index = 0; index < count; ++index )
	{
		Vst::ParameterInfo info {};
		if( controller->getParameterInfo( index, info ) != kResultOk )
			continue;
		NXS_LOG( "  %-6d %-10u %-40s %-10s %-8.4f %-8.4f %s",
				 index, info.id, ToUtf8( info.title ).c_str(), ToUtf8( info.units ).c_str(),
				 info.defaultNormalizedValue, controller->getParamNormalized( info.id ),
				 DescribeParameterFlags( info.flags ).c_str() );
	}
}

std::vector<FSendParameter> NxsChannelStrip::DiscoverSendParameters( const std::string& titlePattern,
																	 const std::string& excludePattern,
																	 const std::vector<Vst::ParamID>& explicitParamIds ) const
{
	std::vector<FSendParameter> sends;
	Vst::IEditController* controller = ChannelStripEffect.editControllerPtr.get();

	// Looks up a parameter's title by ID (used to make explicit-ID logging readable).
	auto titleOf = [ controller ] ( Vst::ParamID id ) -> std::string
		{
			if( !controller )
				return "?";
			for( int32 index = 0; index < controller->getParameterCount(); ++index )
			{
				Vst::ParameterInfo info {};
				if( controller->getParameterInfo( index, info ) == kResultOk && info.id == id )
					return ToUtf8( info.title );
			}
			return "(unknown id)";
		};

	// ---- Mode 1: explicit IDs (NMSSENDPARAMIDS). Send 1 = first ID, Send 2 = second, ... ---------
	if( !explicitParamIds.empty() )
	{
		for( std::size_t i = 0; i < explicitParamIds.size() && i < NXS_MAX_SENDS; ++i )
			sends.push_back( { static_cast< int >( i ), explicitParamIds[ i ], titleOf( explicitParamIds[ i ] ) } );
		return sends;
	}

	if( !controller )
	{
		NXS_WARN( "No edit controller: send parameters cannot be discovered by title. Set NMSSENDPARAMIDS." );
		return sends;
	}

	// ---- Mode 2: title regex (NMSSENDPARAMPATTERN / NMSSENDEXCLUDEPATTERN) ------------------------
	std::regex include;
	std::regex exclude;
	bool hasExclude = false;
	try
	{
		include = std::regex( titlePattern, std::regex::ECMAScript | std::regex::icase );
		if( !excludePattern.empty() )
		{
			exclude = std::regex( excludePattern, std::regex::ECMAScript | std::regex::icase );
			hasExclude = true;
		}
	}
	catch( const std::regex_error& error )
	{
		NXS_ERROR( "Invalid send parameter regex: %s", error.what() );
		return sends;
	}

	std::array<bool, NXS_MAX_SENDS> taken {};
	const int32 count = controller->getParameterCount();
	for( int32 index = 0; index < count; ++index )
	{
		Vst::ParameterInfo info {};
		if( controller->getParameterInfo( index, info ) != kResultOk )
			continue;
		if( info.flags & Vst::ParameterInfo::kIsReadOnly ) // a send level must be writable
			continue;

		const std::string title = ToUtf8( info.title );
		std::smatch match;
		if( !std::regex_search( title, match, include ) || match.size() < 2 || !match[ 1 ].matched )
			continue;
		if( hasExclude && std::regex_search( title, exclude ) )
			continue; // e.g. "Send 1 Pan" / "Send 1 Mute"

		int sendNumber = 0;
		try { sendNumber = std::stoi( match[ 1 ].str() ); }
		catch( ... ) { continue; }
		if( sendNumber < 1 || sendNumber > NXS_MAX_SENDS )
			continue;
		if( taken[ sendNumber - 1 ] )
		{
			NXS_VERBOSE( "Parameter '%s' (id %u) also matches Send %d; keeping the first match", title.c_str(), info.id, sendNumber );
			continue;
		}
		taken[ sendNumber - 1 ] = true;
		sends.push_back( { sendNumber - 1, info.id, title } );
	}

	// ---- Mode 3 (fallback): any writable parameter whose title contains "send", in plugin order --
	if( sends.empty() )
	{
		NXS_WARN( "No parameter title matched the send pattern; falling back to titles containing 'send'" );
		for( int32 index = 0; index < count && static_cast< int >( sends.size() ) < NXS_MAX_SENDS; ++index )
		{
			Vst::ParameterInfo info {};
			if( controller->getParameterInfo( index, info ) != kResultOk || ( info.flags & Vst::ParameterInfo::kIsReadOnly ) )
				continue;
			const std::string title = ToUtf8( info.title );
			if( ToLower( title ).find( "send" ) == std::string::npos )
				continue;
			if( hasExclude && std::regex_search( title, exclude ) )
				continue;
			sends.push_back( { static_cast< int >( sends.size() ), info.id, title } );
		}
	}

	std::sort( sends.begin(), sends.end(), [] ( const FSendParameter& a, const FSendParameter& b ) { return a.sendIndex < b.sendIndex; } );
	return sends;
}

void NxsChannelStrip::AssignSendParameters( const std::vector<FSendParameter>& sends )
{
	sendParameters = sends;
	for( auto& slot : sendSlots )
	{
		slot.paramId = Vst::kNoParamId;
		slot.pending.store( false, std::memory_order_relaxed );
	}
	for( const FSendParameter& send : sends )
	{
		if( send.sendIndex >= 0 && send.sendIndex < NXS_MAX_SENDS )
			sendSlots[ send.sendIndex ].paramId = send.paramId;
	}
}

bool NxsChannelStrip::SetSendValue( int sendIndex, double normalizedValue )
{
	if( sendIndex < 0 || sendIndex >= NXS_MAX_SENDS )
		return false;
	FSendSlot& slot = sendSlots[ sendIndex ];
	if( slot.paramId == Vst::kNoParamId )
		return false;

	const double value = std::clamp( normalizedValue, 0.0, 1.0 ); // VST3 values are normalized 0..1

	// (1) Controller side: what the plugin's UI / getParamNormalized() will report.
	if( ChannelStripEffect.editControllerPtr )
		ChannelStripEffect.editControllerPtr->setParamNormalized( slot.paramId, value );

	// (2) Processor side: store the value, then publish it with release ordering. The audio thread
	// picks it up at the start of the next block (see ProcessAudioForChannel). If ASIO is not running
	// yet, it is applied on the very first block.
	slot.value.store( value, std::memory_order_relaxed );
	slot.pending.store( true, std::memory_order_release );
	return true;
}

double NxsChannelStrip::GetSendValueFromController( int sendIndex ) const
{
	if( sendIndex < 0 || sendIndex >= NXS_MAX_SENDS || !ChannelStripEffect.editControllerPtr )
		return -1.0;
	const Vst::ParamID id = sendSlots[ sendIndex ].paramId;
	return id == Vst::kNoParamId ? -1.0 : ChannelStripEffect.editControllerPtr->getParamNormalized( id );
}

std::string NxsChannelStrip::GetSendDisplayString( int sendIndex ) const
{
	if( sendIndex < 0 || sendIndex >= NXS_MAX_SENDS || !ChannelStripEffect.editControllerPtr )
		return {};
	const Vst::ParamID id = sendSlots[ sendIndex ].paramId;
	if( id == Vst::kNoParamId )
		return {};
	Vst::String128 text {};
	const Vst::ParamValue value = ChannelStripEffect.editControllerPtr->getParamNormalized( id );
	if( ChannelStripEffect.editControllerPtr->getParamStringByValue( id, value, text ) != kResultOk )
		return {};
	return ToUtf8( text );
}

int NxsChannelStrip::FindSendSlotByParamId( Vst::ParamID id ) const
{
	for( int i = 0; i < NXS_MAX_SENDS; ++i )
		if( sendSlots[ i ].paramId == id )
			return i;
	return -1;
}

// =================================================================================================
// Audio processing (ASIO thread)
// =================================================================================================

void NxsChannelStrip::PassThrough( const void* asioInput, ASIOSampleType inputType,
								   void* asioOutput, ASIOSampleType outputType, long frames,
								   float* scratch )
{
	if( inputType == outputType && nxs::IsSupportedSampleType( inputType ) )
	{
		// Same format: copy the raw bytes (exactly what the main project's buffer switch does).
		std::memcpy( asioOutput, asioInput, nxs::BytesPerSample( inputType ) * static_cast< std::size_t >( frames ) );
		return;
	}
	// Different (supported) formats: go through float. Unsupported formats leave the output as is.
	if( scratch && nxs::ToFloat( asioInput, inputType, scratch, frames ) )
		nxs::FromFloat( scratch, asioOutput, outputType, frames );
}

void NxsChannelStrip::ProcessAudioForChannel( const void* asioInput, ASIOSampleType inputType,
											  void* asioOutput, ASIOSampleType outputType,
											  long frames )
{
	// Inactive strip (plugin failed to start) or a block larger than the plugin was prepared for
	// (should never happen: ASIO always uses the buffer size it was created with): pass through.
	if( !bActive || frames <= 0 || frames > maxFrames )
	{
		PassThrough( asioInput, inputType, asioOutput, outputType, frames,
					 frames <= maxFrames ? passThroughScratch.data() : nullptr );
		return;
	}

	// ---- 1. Hand pending send values to the processor ------------------------------------------
	// Each pending send becomes one parameter queue with a single point at sample offset 0, i.e. the
	// new value applies from the first sample of this block.
	inputParameterChanges.clearQueue();
	outputParameterChanges.clearQueue();
	for( FSendSlot& slot : sendSlots )
	{
		if( slot.paramId == Vst::kNoParamId )
			continue;
		if( !slot.pending.exchange( false, std::memory_order_acq_rel ) )
			continue;
		int32 queueIndex = 0;
		if( Vst::IParamValueQueue* queue = inputParameterChanges.addParameterData( slot.paramId, queueIndex ) )
		{
			int32 pointIndex = 0;
			queue->addPoint( 0, slot.value.load( std::memory_order_relaxed ), pointIndex );
		}
	}

	// ---- 2. ASIO input -> plugin main input bus --------------------------------------------------
	// Channel 0 receives the converted mono signal; if the plugin negotiated stereo, the same signal
	// is duplicated into the other main-bus channels so both sides of the strip see the source.
	std::vector<Vst::Sample32*>& mainInputs = inputChannelPointers[ 0 ];
	nxs::ToFloat( asioInput, inputType, mainInputs[ 0 ], frames );
	for( std::size_t channel = 1; channel < mainInputs.size(); ++channel )
		std::memcpy( mainInputs[ channel ], mainInputs[ 0 ], static_cast< std::size_t >( frames ) * sizeof( float ) );

	// ---- 3. Run the plugin -----------------------------------------------------------------------
	processData.numSamples = static_cast< int32 >( frames );
	for( Vst::AudioBusBuffers& bus : inputBuses )
		bus.silenceFlags = 0;
	for( Vst::AudioBusBuffers& bus : outputBuses )
		bus.silenceFlags = 0;

	if( ChannelStripEffect.audioProcessorPtr->process( processData ) != kResultOk )
	{
		// Count the failure (reported by the main thread) and keep audio flowing unprocessed.
		processErrorCount.fetch_add( 1, std::memory_order_relaxed );
		PassThrough( asioInput, inputType, asioOutput, outputType, frames, passThroughScratch.data() );
	}
	else
	{
		// ---- 4. Plugin main output (left/only channel) -> ASIO output ---------------------------
		nxs::FromFloat( outputChannelPointers[ 0 ][ 0 ], asioOutput, outputType, frames );
	}

	// Advance the transport so plugins that look at the timeline see time moving.
	processContext.projectTimeSamples += frames;
}

// =================================================================================================
// Vst::IComponentHandler
// =================================================================================================

tresult PLUGIN_API NxsChannelStrip::beginEdit( Vst::ParamID /*id*/ )
{
	return kResultOk; // no undo/automation recording in this host; just acknowledge
}

tresult PLUGIN_API NxsChannelStrip::performEdit( Vst::ParamID id, Vst::ParamValue valueNormalized )
{
	// The controller changed a parameter on its own (its UI, a preset, a linked control...). The
	// host's job is to forward that change to the processor. This host forwards send parameters via
	// the same lock-free slot SetSendValue() uses; other parameters are acknowledged but not routed.
	const int slotIndex = FindSendSlotByParamId( id );
	if( slotIndex >= 0 )
	{
		sendSlots[ slotIndex ].value.store( valueNormalized, std::memory_order_relaxed );
		sendSlots[ slotIndex ].pending.store( true, std::memory_order_release );
	}
	NXS_VERBOSE( "[%s] performEdit(param %u, %.4f)%s", Name.c_str(), id, valueNormalized, slotIndex >= 0 ? " -> send forwarded to processor" : "" );
	return kResultOk;
}

tresult PLUGIN_API NxsChannelStrip::endEdit( Vst::ParamID /*id*/ )
{
	return kResultOk;
}

tresult PLUGIN_API NxsChannelStrip::restartComponent( int32 flags )
{
	// A full restart (e.g. latency or I/O change) would require stopping ASIO and re-running the
	// start-up sequence; this test host only reports it.
	NXS_WARN( "[%s] Plugin requested restartComponent(flags=0x%X); not supported by this test host", Name.c_str(), static_cast< unsigned >( flags ) );
	return kResultOk;
}

tresult PLUGIN_API NxsChannelStrip::queryInterface( const TUID _iid, void** obj )
{
	if( FUnknownPrivate::iidEqual( _iid, Vst::IComponentHandler::iid ) ||
		FUnknownPrivate::iidEqual( _iid, FUnknown::iid ) )
	{
		*obj = static_cast< Vst::IComponentHandler* >( this );
		addRef();
		return kResultOk;
	}
	*obj = nullptr;
	return kNoInterface;
}
