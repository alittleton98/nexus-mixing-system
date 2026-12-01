// Wwise runtime integration for the NexusSoundEngine.
// Mirrors the runtime portion of FAkAudioDevice / FAkSoundEngineInitialization from the Wwise Unreal plugin
// (initialization, SoundBanks, events, game objects, listeners, Spatial Audio, output and callbacks).
// Project management, cooking and editor utilities from the plugin are intentionally not part of this module.
#include "NexusSoundEngine.h"

#if NEXUS_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "AK/AkWwiseSDKVersion.h"

// The SDK sample low-level IO moved between SDK versions. Prefer the file package IO (reads .pck and loose files),
// otherwise use the default deferred IO hook that NexusSoundEngine.h already includes.
#if __has_include("AkFilePackageLowLevelIODeferred.h")
#include "AkFilePackageLowLevelIODeferred.h"
using NxsLowLevelIO = CAkFilePackageLowLevelIODeferred;
#else
using NxsLowLevelIO = CAkDefaultIOHookDeferred;
#endif

#include <chrono>

// Low-level IO used by the Stream Manager. The UE plugin instantiates its own FWwiseIOHook; outside of Unreal the
// SDK sample file package IO hook provides the same role (blocking/deferred file reads from the SoundBank base path).
struct NxsWwiseIOHook
{
	NxsLowLevelIO LowLevelIO;
};

// Bookkeeping attached to every posted event (the UE plugin uses IAkUserEventCallbackPackage for this)
struct NexusSoundEngine::NxsEventCallbackPackage
{
	AkUniqueID EventID = AK_INVALID_UNIQUE_ID;
	AkCallbackFunc UserCallback = nullptr;
	void* UserCookie = nullptr;
	AkUInt32 UserCallbackMask = 0;
	// Set for PostEventAtLocation: the transient game object is unregistered on AK_EndOfEvent
	AkGameObjectID TransientGameObjectID = AK_INVALID_GAME_OBJECT;
};

#define NXS_WWISE_REQUIRE_INIT( ReturnValue ) if( !m_bWwiseInitialized ) { WARNING_LOG( "Wwise sound engine is not initialized" ); return ReturnValue; }

namespace
{
	using AkOSString = std::basic_string<AkOSChar>;

	// AkOSChar is wchar_t on Windows and char on POSIX platforms
	AkOSString ToOSString( const std::string& InString )
	{
#if NEXUS_PLATFORM_WINDOWS
		if( InString.empty() )
		{
			return AkOSString();
		}
		const int length = MultiByteToWideChar( CP_UTF8, 0, InString.c_str(), ( int )InString.size(), nullptr, 0 );
		AkOSString result( ( size_t )length, L'\0' );
		MultiByteToWideChar( CP_UTF8, 0, InString.c_str(), ( int )InString.size(), result.data(), length );
		return result;
#else
		return InString;
#endif
	}

	std::string FromOSString( const AkOSChar* InString )
	{
		if( !InString )
		{
			return std::string();
		}
#if NEXUS_PLATFORM_WINDOWS
		const int length = WideCharToMultiByte( CP_UTF8, 0, InString, -1, nullptr, 0, nullptr, nullptr );
		if( length <= 1 )
		{
			return std::string();
		}
		std::string result( ( size_t )length - 1, '\0' );
		WideCharToMultiByte( CP_UTF8, 0, InString, -1, result.data(), length, nullptr, nullptr );
		return result;
#else
		return std::string( InString );
#endif
	}

	// SetBasePath only exists on IO hooks that derive from the sample file location classes
	template <typename T>
	AKRESULT NxsSetBasePath( T& LowLevelIO, const AkOSChar* BasePath )
	{
		if constexpr( requires { LowLevelIO.SetBasePath( BasePath ); } )
		{
			return LowLevelIO.SetBasePath( BasePath );
		}
		else
		{
			return AK_NotImplemented;
		}
	}

	const char* NullIfEmpty( const std::string& InString )
	{
		return InString.empty() ? nullptr : InString.c_str();
	}

	// AK::Monitor output redirected to the Nexus log (UELocalOutputFunc in the plugin)
	void NxsWwiseLocalOutput( AK::Monitor::ErrorCode /*ErrorCode*/, const AkOSChar* Message, AK::Monitor::ErrorLevel ErrorLevel,
							  AkPlayingID PlayingID, AkGameObjectID GameObjectID )
	{
		const std::string text = FromOSString( Message );
		if( ErrorLevel == AK::Monitor::ErrorLevel_Error )
		{
			nexus_util::PrintLog( stderr, "Wwise | ERROR | %s (PlayingID: %u, GameObject: %llu)\n", text.c_str(), ( unsigned )PlayingID, ( unsigned long long )GameObjectID );
		}
		else
		{
			nexus_util::PrintLog( stdout, "Wwise | %s\n", text.c_str() );
		}
	}
}

#pragma region WWISE_LIFECYCLE
NexusSoundEngine::~NexusSoundEngine()
{
	StopWwiseUpdateThread();
}

// FAkAudioDevice::EnsureInitialized + FAkSoundEngineInitialization::Initialize
bool NexusSoundEngine::InitializeInteractiveSoundEngine()
{
	if( m_bWwiseInitialized )
	{
		return true;
	}

	DISPLAY_LOG( std::format( "Wwise(R) SDK Version {}.{}.{} Build {}", AK_WWISESDK_VERSION_MAJOR, AK_WWISESDK_VERSION_MINOR,
				 AK_WWISESDK_VERSION_SUBMINOR, AK_WWISESDK_VERSION_BUILD ).c_str() );

// Default initialization structure (FAkInitializationStructure)
	AkMemSettings memSettings;
	AK::MemoryMgr::GetDefaultSettings( memSettings );

	AkStreamMgrSettings streamManagerSettings;
	AK::StreamMgr::GetDefaultSettings( streamManagerSettings );

	AkDeviceSettings deviceSettings;
	AK::StreamMgr::GetDefaultDeviceSettings( deviceSettings );

	AkInitSettings initSettings;
	AK::SoundEngine::GetDefaultInitSettings( initSettings );

	AkPlatformInitSettings platformInitSettings;
	AK::SoundEngine::GetDefaultPlatformInitSettings( platformInitSettings );

	AkSpatialAudioInitSettings spatialAudioInitSettings;

#ifndef AK_OPTIMIZED
	AkCommSettings commSettings;
	AK::Comm::GetDefaultInitSettings( commSettings );
	std::strncpy( commSettings.szAppNetworkName, "Nexus Mixing System", AK_COMM_SETTINGS_MAX_STRING_SIZE - 1 );
	commSettings.szAppNetworkName[ AK_COMM_SETTINGS_MAX_STRING_SIZE - 1 ] = '\0';
#endif

	// Enable AK error redirection to the Nexus log
	SetLocalOutput();

	if( AK::MemoryMgr::Init( &memSettings ) != AK_Success )
	{
		WARNING_LOG( "Failed to initialize AK::MemoryMgr" );
		ShutdownInteractiveSoundEngine();
		return false;
	}

	if( !AK::StreamMgr::Create( streamManagerSettings ) )
	{
		WARNING_LOG( "Failed to initialize AK::StreamMgr" );
		ShutdownInteractiveSoundEngine();
		return false;
	}

	m_pWwiseIOHook = new NxsWwiseIOHook();
	if( m_pWwiseIOHook->LowLevelIO.Init( deviceSettings ) != AK_Success )
	{
		WARNING_LOG( "Failed to initialize the Wwise IO hook" );
		ShutdownInteractiveSoundEngine();
		return false;
	}

	if( AK::SoundEngine::Init( &initSettings, &platformInitSettings ) != AK_Success )
	{
		WARNING_LOG( "Failed to initialize AK::SoundEngine" );
		ShutdownInteractiveSoundEngine();
		return false;
	}

	if( AK::SpatialAudio::Init( spatialAudioInitSettings ) != AK_Success )
	{
		WARNING_LOG( "Failed to initialize AK::SpatialAudio" );
		ShutdownInteractiveSoundEngine();
		return false;
	}

#ifndef AK_OPTIMIZED
	// Communication is optional: the engine still runs without a profiler connection
	if( AK::Comm::Init( commSettings ) != AK_Success )
	{
		WARNING_LOG( "Could not initialize Wwise communication" );
	}
	else
	{
		DISPLAY_LOG( std::format( "Wwise remote connection application name: {}", commSettings.szAppNetworkName ).c_str() );
	}
#endif

	// Global game object used by calls that are not bound to an emitter (the plugin's DUMMY_GAMEOBJ)
	AK::SoundEngine::RegisterGameObj( NXS_WWISE_GLOBAL_GAMEOBJECT, "Nexus Global" );

	m_bWwiseInitialized = true;
	m_bWwiseSuspended = false;
	DISPLAY_LOG( "Wwise SoundEngine successfully initialized" );

	// The plugin calls RenderAudio from FAkAudioDevice::Update every engine tick; the CLI has no tick so a thread does it
	StartWwiseUpdateThread();
	return true;
}

// FAkAudioDevice::Teardown + FAkSoundEngineInitialization::Finalize
bool NexusSoundEngine::ShutdownInteractiveSoundEngine()
{
	StopWwiseUpdateThread();

	if( m_bWwiseInitialized )
	{
		AK::SoundEngine::StopAll();
		AK::SoundEngine::UnregisterAllGameObj();
		AK::SoundEngine::RenderAudio();
		AK::SoundEngine::ClearBanks();
	}
	m_bWwiseInitialized = false;

#ifndef AK_OPTIMIZED
	AK::Comm::Term();
#endif

	// Note: Spatial Audio has no Term, it is torn down with the sound engine
	if( AK::SoundEngine::IsInitialized() )
	{
		AK::SoundEngine::Term();
	}

	if( m_pWwiseIOHook )
	{
		m_pWwiseIOHook->LowLevelIO.Term();
		delete m_pWwiseIOHook;
		m_pWwiseIOHook = nullptr;
	}

	if( AK::IAkStreamMgr::Get() )
	{
		AK::IAkStreamMgr::Get()->Destroy();
	}

	if( AK::MemoryMgr::IsInitialized() )
	{
		AK::MemoryMgr::Term();
	}

	AK::Monitor::SetLocalOutput( 0, nullptr );

	// No more callbacks can arrive once the sound engine is terminated
	{
		std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
		for( auto& entry : m_PlayingIDToCallbackPackage )
		{
			delete entry.second;
		}
		m_PlayingIDToCallbackPackage.clear();
		m_EventToPlayingIDMap.clear();
	}
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		m_DefaultListeners.clear();
		m_RegisteredGameObjects.clear();
		m_SpatialAudioListener = AK_INVALID_GAME_OBJECT;
	}
	return true;
}

bool NexusSoundEngine::SetupWwiseSoundEngine( const std::string& SoundBankBasePath, const std::string& Language )
{
	NXS_WWISE_REQUIRE_INIT( false );

	if( !SetBasePath( SoundBankBasePath ) )
	{
		return false;
	}
	if( !Language.empty() && !SetCurrentAudioCulture( Language ) )
	{
		WARNING_LOG( "Failed to set the Wwise language. Localized media will not load" );
	}

	// The Init bank must be the first bank loaded (the plugin does this through WwiseInitBankLoader)
	AkBankID initBankID = AK_INVALID_BANK_ID;
	if( LoadBank( "Init.bnk", initBankID ) != AK_Success )
	{
		WARNING_LOG( "Failed to load Init.bnk" );
		return false;
	}
	return true;
}

// FAkAudioDevice::Update
bool NexusSoundEngine::UpdateInteractiveSoundEngine( float /*DeltaTime*/ )
{
	if( !m_bWwiseInitialized )
	{
		return false;
	}
	return AK::SoundEngine::RenderAudio() == AK_Success;
}

bool NexusSoundEngine::StartWwiseUpdateThread()
{
	if( m_bWwiseUpdateThreadRunning )
	{
		return true;
	}
	m_bWwiseUpdateThreadRunning = true;
	m_WwiseUpdateThread = std::thread( [ this ] ()
									   {
										   auto lastTime = std::chrono::steady_clock::now();
										   while( m_bWwiseUpdateThreadRunning )
										   {
											   std::this_thread::sleep_for( std::chrono::milliseconds( NXS_WWISE_UPDATE_INTERVAL_MS ) );
											   const auto now = std::chrono::steady_clock::now();
											   const float deltaTime = std::chrono::duration<float>( now - lastTime ).count();
											   lastTime = now;
											   UpdateInteractiveSoundEngine( deltaTime );
										   }
									   } );
	return true;
}

bool NexusSoundEngine::StopWwiseUpdateThread()
{
	m_bWwiseUpdateThreadRunning = false;
	if( m_WwiseUpdateThread.joinable() )
	{
		m_WwiseUpdateThread.join();
	}
	return true;
}

bool NexusSoundEngine::Suspend( bool bRenderAnyway )
{
	NXS_WWISE_REQUIRE_INIT( false );
	if( m_bWwiseSuspended )
	{
		return true;
	}
	if( AK::SoundEngine::Suspend( bRenderAnyway ) != AK_Success )
	{
		return false;
	}
	m_bWwiseSuspended = true;
	return true;
}

bool NexusSoundEngine::WakeupFromSuspend()
{
	NXS_WWISE_REQUIRE_INIT( false );
	if( !m_bWwiseSuspended )
	{
		return true;
	}
	if( AK::SoundEngine::WakeupFromSuspend() != AK_Success )
	{
		return false;
	}
	m_bWwiseSuspended = false;
	return true;
}

bool NexusSoundEngine::SetLocalOutput()
{
	return AK::Monitor::SetLocalOutput( AK::Monitor::ErrorLevel_All, &NxsWwiseLocalOutput ) == AK_Success;
}

bool NexusSoundEngine::SetBasePath( const std::string& BasePath )
{
	if( !m_pWwiseIOHook )
	{
		WARNING_LOG( "Wwise IO hook is not initialized" );
		return false;
	}
	const AkOSString osPath = ToOSString( BasePath );
	const AKRESULT result = NxsSetBasePath( m_pWwiseIOHook->LowLevelIO, osPath.c_str() );
	if( result == AK_NotImplemented )
	{
		// TODO: This SDK's sample IO hook has no SetBasePath. Resolve bank paths through the SDK's file location
		// resolver (the plugin uses FWwiseFileLocationResolver) so LoadBank can find files outside the working directory.
		WARNING_LOG( "The Wwise IO hook does not support base paths" );
		return false;
	}
	if( result != AK_Success )
	{
		WARNING_LOG( "Failed to set the Wwise SoundBank base path" );
		return false;
	}
	m_WwiseBasePath = BasePath;
	return true;
}
#pragma endregion

#pragma region WWISE_SOUNDBANKS
AKRESULT NexusSoundEngine::LoadBank( const std::string& BankName, AkBankID& OutBankID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::LoadBank( BankName.c_str(), OutBankID );
}

AKRESULT NexusSoundEngine::LoadBank( const std::string& BankName, AkBankCallbackFunc BankCallback, void* Cookie, AkBankID& OutBankID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::LoadBank( BankName.c_str(), BankCallback, Cookie, OutBankID );
}

AKRESULT NexusSoundEngine::LoadBankFromMemory( const void* MemoryPtr, AkUInt32 MemorySize, AkBankID& OutBankID, AkBankType& OutBankType )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	if( !MemoryPtr || MemorySize == 0 )
	{
		return AK_InvalidParameter;
	}
	// Copy so the caller does not have to keep the memory alive (the plugin uses a memory view of cooked data)
	return AK::SoundEngine::LoadBankMemoryCopy( MemoryPtr, MemorySize, OutBankID, OutBankType );
}

AKRESULT NexusSoundEngine::UnloadBank( const std::string& BankName )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::UnloadBank( BankName.c_str(), nullptr );
}

AKRESULT NexusSoundEngine::UnloadBank( const std::string& BankName, AkBankCallbackFunc BankCallback, void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::UnloadBank( BankName.c_str(), nullptr, BankCallback, Cookie );
}

AKRESULT NexusSoundEngine::UnloadBankFromMemory( AkBankID BankID, const void* MemoryPtr )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	if( !MemoryPtr )
	{
		return AK_InvalidParameter;
	}
	return AK::SoundEngine::UnloadBank( BankID, MemoryPtr );
}

AKRESULT NexusSoundEngine::UnloadBankFromMemoryAsync( AkBankID BankID, const void* MemoryPtr, AkBankCallbackFunc BankCallback, void* Cookie, AkUInt32 BankType )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	if( !MemoryPtr )
	{
		return AK_InvalidParameter;
	}
	return AK::SoundEngine::UnloadBank( BankID, MemoryPtr, BankCallback, Cookie, ( AkBankType )BankType );
}

bool NexusSoundEngine::ClearSoundBanksAndMedia()
{
	NXS_WWISE_REQUIRE_INIT( false );
	StopAllSounds();
	AK::SoundEngine::RenderAudio();
	std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
	return AK::SoundEngine::ClearBanks() == AK_Success;
}

AKRESULT NexusSoundEngine::SetMedia( AkSourceSettings* SourceSettings, AkUInt32 NumSourceSettings )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetMedia( SourceSettings, NumSourceSettings );
}

AKRESULT NexusSoundEngine::TryUnsetMedia( AkSourceSettings* SourceSettings, AkUInt32 NumSourceSettings, AKRESULT* OutUnsetResults )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::TryUnsetMedia( SourceSettings, NumSourceSettings, OutUnsetResults );
}

AkUInt32 NexusSoundEngine::GetShortIDFromString( const std::string& InString )
{
	if( InString.empty() )
	{
		return AK_INVALID_UNIQUE_ID;
	}
	return AK::SoundEngine::GetIDFromString( InString.c_str() );
}
#pragma endregion

#pragma region WWISE_LOCALIZATION
std::string NexusSoundEngine::GetCurrentAudioCulture() const
{
	if( !AK::IAkStreamMgr::Get() )
	{
		return std::string();
	}
	return FromOSString( AK::StreamMgr::GetCurrentLanguage() );
}

std::string NexusSoundEngine::GetDefaultLanguage() const
{
	// TODO: The plugin reads the default language from the Wwise project database (WwiseProjectDatabase), which is
	// part of the project/cooking tooling that is not ported. Read it from the generated ProjectInfo.json when available.
	return "English(US)";
}

bool NexusSoundEngine::SetCurrentAudioCulture( const std::string& WwiseLanguage )
{
	if( !AK::IAkStreamMgr::Get() )
	{
		WARNING_LOG( "Wwise stream manager is not initialized" );
		return false;
	}
	const AkOSString osLanguage = ToOSString( WwiseLanguage );
	return AK::StreamMgr::SetCurrentLanguage( osLanguage.c_str() ) == AK_Success;
}
#pragma endregion

#pragma region WWISE_EVENTS
void NexusSoundEngine::OnWwiseEventCallback( AkCallbackType in_eType, AkCallbackInfo* in_pCallbackInfo )
{
	NexusSoundEngine* soundEngine = NexusSoundEngine::Get();
	if( !soundEngine || !in_pCallbackInfo )
	{
		return;
	}
	NxsEventCallbackPackage* package = static_cast< NxsEventCallbackPackage* >( in_pCallbackInfo->pCookie );
	if( !package )
	{
		return;
	}

	// Read the user callback under the lock: CancelEventCallback can clear it from another thread
	AkCallbackFunc userCallback = nullptr;
	void* userCookie = nullptr;
	{
		std::lock_guard<std::mutex> lock( soundEngine->m_WwiseEventMutex );
		if( ( package->UserCallbackMask & in_eType ) != 0 )
		{
			userCallback = package->UserCallback;
			userCookie = package->UserCookie;
		}
	}

	if( userCallback )
	{
		// The user receives their own cookie, not the internal package
		in_pCallbackInfo->pCookie = userCookie;
		userCallback( in_eType, in_pCallbackInfo );
		in_pCallbackInfo->pCookie = package;
	}

	if( in_eType == AK_EndOfEvent )
	{
		// FAkAudioDevice::PostEventAtLocationEndOfEventCallback / RemovePlayingID
		const AkEventCallbackInfo* eventInfo = static_cast< AkEventCallbackInfo* >( in_pCallbackInfo );
		soundEngine->RemovePlayingID( package->EventID, eventInfo->playingID );
		if( package->TransientGameObjectID != AK_INVALID_GAME_OBJECT )
		{
			AK::SoundEngine::UnregisterGameObj( package->TransientGameObjectID );
			std::lock_guard<std::mutex> lock( soundEngine->m_WwiseListenerMutex );
			soundEngine->m_RegisteredGameObjects.erase( package->TransientGameObjectID );
		}
		delete package;
	}
}

AkPlayingID NexusSoundEngine::PostEventInternal( AkUniqueID EventID, const char* EventName, AkGameObjectID GameObjectID, AkUInt32 CallbackMask,
												 AkCallbackFunc Callback, void* Cookie, bool bUnregisterGameObjectOnEnd )
{
	NXS_WWISE_REQUIRE_INIT( AK_INVALID_PLAYING_ID );

	if( EventName )
	{
		EventID = AK::SoundEngine::GetIDFromString( EventName );
	}
	if( EventID == AK_INVALID_UNIQUE_ID )
	{
		WARNING_LOG( "Invalid Wwise event" );
		return AK_INVALID_PLAYING_ID;
	}

	NxsEventCallbackPackage* package = new NxsEventCallbackPackage();
	package->EventID = EventID;
	package->UserCallback = Callback;
	package->UserCookie = Cookie;
	package->UserCallbackMask = Callback ? CallbackMask : 0;
	package->TransientGameObjectID = bUnregisterGameObjectOnEnd ? GameObjectID : AK_INVALID_GAME_OBJECT;

	// AK_EndOfEvent is always requested so playing IDs can be tracked (EventToPlayingIDMap in the plugin)
	const AkUInt32 flags = package->UserCallbackMask | AK_EndOfEvent;

	// Hold the lock across PostEvent so AK_EndOfEvent cannot remove the playing ID before it is added
	std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
	const AkPlayingID playingID = AK::SoundEngine::PostEvent( EventID, GameObjectID, flags, &NexusSoundEngine::OnWwiseEventCallback, package );
	if( playingID == AK_INVALID_PLAYING_ID )
	{
		if( bUnregisterGameObjectOnEnd )
		{
			AK::SoundEngine::UnregisterGameObj( GameObjectID );
		}
		delete package;
		return AK_INVALID_PLAYING_ID;
	}

	m_EventToPlayingIDMap[ EventID ].insert( playingID );
	m_PlayingIDToCallbackPackage[ playingID ] = package;
	return playingID;
}

bool NexusSoundEngine::AddPlayingID( AkUniqueID EventID, AkPlayingID PlayingID )
{
	std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
	return m_EventToPlayingIDMap[ EventID ].insert( PlayingID ).second;
}

bool NexusSoundEngine::RemovePlayingID( AkUniqueID EventID, AkPlayingID PlayingID )
{
	std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
	m_PlayingIDToCallbackPackage.erase( PlayingID );
	auto eventIt = m_EventToPlayingIDMap.find( EventID );
	if( eventIt == m_EventToPlayingIDMap.end() )
	{
		return false;
	}
	const bool removed = eventIt->second.erase( PlayingID ) > 0;
	if( eventIt->second.empty() )
	{
		m_EventToPlayingIDMap.erase( eventIt );
	}
	return removed;
}

AkPlayingID NexusSoundEngine::PostEvent( const std::string& EventName, AkGameObjectID GameObjectID, AkUInt32 CallbackMask, AkCallbackFunc Callback, void* Cookie )
{
	return PostEventInternal( AK_INVALID_UNIQUE_ID, EventName.c_str(), GameObjectID, CallbackMask, Callback, Cookie, false );
}

AkPlayingID NexusSoundEngine::PostEvent( AkUniqueID EventID, AkGameObjectID GameObjectID, AkUInt32 CallbackMask, AkCallbackFunc Callback, void* Cookie )
{
	return PostEventInternal( EventID, nullptr, GameObjectID, CallbackMask, Callback, Cookie, false );
}

AkPlayingID NexusSoundEngine::PostEventAtLocation( const std::string& EventName, const AkSoundPosition& Position, AkUInt32 CallbackMask, AkCallbackFunc Callback, void* Cookie )
{
	return PostEventAtLocation( GetShortIDFromString( EventName ), Position, CallbackMask, Callback, Cookie );
}

AkPlayingID NexusSoundEngine::PostEventAtLocation( AkUniqueID EventID, const AkSoundPosition& Position, AkUInt32 CallbackMask, AkCallbackFunc Callback, void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( AK_INVALID_PLAYING_ID );

	const AkGameObjectID transientID = m_NextTransientGameObjectID++;
	if( RegisterGameObject( transientID, "PostEventAtLocation" ) != AK_Success )
	{
		return AK_INVALID_PLAYING_ID;
	}
	AK::SoundEngine::SetPosition( transientID, Position );
	return PostEventInternal( EventID, nullptr, transientID, CallbackMask, Callback, Cookie, true );
}

AKRESULT NexusSoundEngine::ExecuteActionOnEvent( AkUniqueID EventID, AK::SoundEngine::AkActionOnEventType ActionType, AkGameObjectID GameObjectID,
												 AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve, AkPlayingID PlayingID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::ExecuteActionOnEvent( EventID, ActionType, GameObjectID, TransitionDuration, FadeCurve, PlayingID );
}

bool NexusSoundEngine::ExecuteActionOnPlayingID( AK::SoundEngine::AkActionOnEventType ActionType, AkPlayingID PlayingID, AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve )
{
	NXS_WWISE_REQUIRE_INIT( false );
	AK::SoundEngine::ExecuteActionOnPlayingID( ActionType, PlayingID, TransitionDuration, FadeCurve );
	return true;
}

AKRESULT NexusSoundEngine::SeekOnEvent( const std::string& EventName, AkGameObjectID GameObjectID, AkReal32 Percent, bool bSeekToNearestMarker, AkPlayingID PlayingID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SeekOnEvent( EventName.c_str(), GameObjectID, Percent, bSeekToNearestMarker, PlayingID );
}

AKRESULT NexusSoundEngine::SeekOnEvent( AkUniqueID EventID, AkGameObjectID GameObjectID, AkReal32 Percent, bool bSeekToNearestMarker, AkPlayingID PlayingID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SeekOnEvent( EventID, GameObjectID, Percent, bSeekToNearestMarker, PlayingID );
}

bool NexusSoundEngine::CancelEventCallbackCookie( void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( false );
	// The engine only sees the internal packages, so user cookies are cleared here. AK_EndOfEvent still arrives for cleanup.
	bool found = false;
	{
		std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
		for( auto& entry : m_PlayingIDToCallbackPackage )
		{
			if( entry.second && entry.second->UserCookie == Cookie )
			{
				entry.second->UserCallback = nullptr;
				entry.second->UserCallbackMask = 0;
				found = true;
			}
		}
	}
	return found;
}

bool NexusSoundEngine::CancelEventCallback( AkPlayingID PlayingID )
{
	NXS_WWISE_REQUIRE_INIT( false );
	std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
	auto it = m_PlayingIDToCallbackPackage.find( PlayingID );
	if( it == m_PlayingIDToCallbackPackage.end() || !it->second )
	{
		return false;
	}
	it->second->UserCallback = nullptr;
	it->second->UserCallbackMask = 0;
	return true;
}

bool NexusSoundEngine::IsPlayingIDActive( AkUniqueID EventID, AkPlayingID PlayingID )
{
	std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
	auto it = m_EventToPlayingIDMap.find( EventID );
	return it != m_EventToPlayingIDMap.end() && it->second.count( PlayingID ) > 0;
}

bool NexusSoundEngine::IsEventIDActive( AkUniqueID EventID )
{
	std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
	auto it = m_EventToPlayingIDMap.find( EventID );
	return it != m_EventToPlayingIDMap.end() && !it->second.empty();
}

bool NexusSoundEngine::StopEventID( AkUniqueID EventID )
{
	NXS_WWISE_REQUIRE_INIT( false );
	std::vector<AkPlayingID> playingIDs;
	{
		std::lock_guard<std::mutex> lock( m_WwiseEventMutex );
		auto it = m_EventToPlayingIDMap.find( EventID );
		if( it == m_EventToPlayingIDMap.end() )
		{
			return false;
		}
		playingIDs.assign( it->second.begin(), it->second.end() );
	}
	for( AkPlayingID playingID : playingIDs )
	{
		AK::SoundEngine::StopPlayingID( playingID );
	}
	return true;
}
#pragma endregion

#pragma region WWISE_PLAYBACK
bool NexusSoundEngine::StopAllSounds()
{
	NXS_WWISE_REQUIRE_INIT( false );
	AK::SoundEngine::StopAll();
	return true;
}

bool NexusSoundEngine::StopGameObject( AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( false );
	AK::SoundEngine::StopAll( GameObjectID );
	return true;
}

bool NexusSoundEngine::StopPlayingID( AkPlayingID PlayingID, AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve )
{
	NXS_WWISE_REQUIRE_INIT( false );
	AK::SoundEngine::StopPlayingID( PlayingID, TransitionDuration, FadeCurve );
	return true;
}

bool NexusSoundEngine::PausePlayingID( AkPlayingID PlayingID, AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve )
{
	return ExecuteActionOnPlayingID( AK::SoundEngine::AkActionOnEventType_Pause, PlayingID, TransitionDuration, FadeCurve );
}

bool NexusSoundEngine::ResumePlayingID( AkPlayingID PlayingID, AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve )
{
	return ExecuteActionOnPlayingID( AK::SoundEngine::AkActionOnEventType_Resume, PlayingID, TransitionDuration, FadeCurve );
}

bool NexusSoundEngine::PauseGameObject( AkGameObjectID GameObjectID, AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve )
{
	NXS_WWISE_REQUIRE_INIT( false );
	AkUInt32 count = 0;
	if( AK::SoundEngine::Query::GetPlayingIDsFromGameObject( GameObjectID, count, nullptr ) != AK_Success )
	{
		return false;
	}
	std::vector<AkPlayingID> playingIDs( count );
	if( count > 0 && AK::SoundEngine::Query::GetPlayingIDsFromGameObject( GameObjectID, count, playingIDs.data() ) != AK_Success )
	{
		return false;
	}
	for( AkUInt32 index = 0; index < count; ++index )
	{
		AK::SoundEngine::ExecuteActionOnPlayingID( AK::SoundEngine::AkActionOnEventType_Pause, playingIDs[ index ], TransitionDuration, FadeCurve );
	}
	return true;
}

bool NexusSoundEngine::ResumeGameObject( AkGameObjectID GameObjectID, AkTimeMs TransitionDuration, AkCurveInterpolation FadeCurve )
{
	NXS_WWISE_REQUIRE_INIT( false );
	AkUInt32 count = 0;
	if( AK::SoundEngine::Query::GetPlayingIDsFromGameObject( GameObjectID, count, nullptr ) != AK_Success )
	{
		return false;
	}
	std::vector<AkPlayingID> playingIDs( count );
	if( count > 0 && AK::SoundEngine::Query::GetPlayingIDsFromGameObject( GameObjectID, count, playingIDs.data() ) != AK_Success )
	{
		return false;
	}
	for( AkUInt32 index = 0; index < count; ++index )
	{
		AK::SoundEngine::ExecuteActionOnPlayingID( AK::SoundEngine::AkActionOnEventType_Resume, playingIDs[ index ], TransitionDuration, FadeCurve );
	}
	return true;
}
#pragma endregion

#pragma region WWISE_PARAMETERS
AKRESULT NexusSoundEngine::SetRTPCValue( const std::string& RtpcName, AkRtpcValue Value, AkInt32 InterpolationTimeMs, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetRTPCValue( RtpcName.c_str(), Value, GameObjectID, InterpolationTimeMs );
}

AKRESULT NexusSoundEngine::SetRTPCValue( AkRtpcID RtpcID, AkRtpcValue Value, AkInt32 InterpolationTimeMs, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetRTPCValue( RtpcID, Value, GameObjectID, InterpolationTimeMs );
}

AKRESULT NexusSoundEngine::SetRTPCValueByPlayingID( AkRtpcID RtpcID, AkRtpcValue Value, AkPlayingID PlayingID, AkInt32 InterpolationTimeMs )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetRTPCValueByPlayingID( RtpcID, Value, PlayingID, InterpolationTimeMs );
}

AKRESULT NexusSoundEngine::GetRTPCValue( const std::string& RtpcName, AkGameObjectID GameObjectID, AkPlayingID PlayingID, AkRtpcValue& OutValue, AK::SoundEngine::Query::RTPCValue_type& InOutValueType )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::Query::GetRTPCValue( RtpcName.c_str(), GameObjectID, PlayingID, OutValue, InOutValueType );
}

AKRESULT NexusSoundEngine::GetRTPCValue( AkRtpcID RtpcID, AkGameObjectID GameObjectID, AkPlayingID PlayingID, AkRtpcValue& OutValue, AK::SoundEngine::Query::RTPCValue_type& InOutValueType )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::Query::GetRTPCValue( RtpcID, GameObjectID, PlayingID, OutValue, InOutValueType );
}

AKRESULT NexusSoundEngine::ResetRTPCValue( const std::string& RtpcName, AkGameObjectID GameObjectID, AkInt32 InterpolationTimeMs )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::ResetRTPCValue( RtpcName.c_str(), GameObjectID, InterpolationTimeMs );
}

AKRESULT NexusSoundEngine::ResetRTPCValue( AkRtpcID RtpcID, AkGameObjectID GameObjectID, AkInt32 InterpolationTimeMs )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::ResetRTPCValue( RtpcID, GameObjectID, InterpolationTimeMs );
}

AKRESULT NexusSoundEngine::SetState( const std::string& StateGroup, const std::string& State )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetState( StateGroup.c_str(), State.c_str() );
}

AKRESULT NexusSoundEngine::SetState( AkStateGroupID StateGroup, AkStateID State )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetState( StateGroup, State );
}

AKRESULT NexusSoundEngine::SetSwitch( const std::string& SwitchGroup, const std::string& SwitchState, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetSwitch( SwitchGroup.c_str(), SwitchState.c_str(), GameObjectID );
}

AKRESULT NexusSoundEngine::SetSwitch( AkSwitchGroupID SwitchGroup, AkSwitchStateID SwitchState, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetSwitch( SwitchGroup, SwitchState, GameObjectID );
}

AKRESULT NexusSoundEngine::PostTrigger( const std::string& Trigger, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::PostTrigger( Trigger.c_str(), GameObjectID );
}

AKRESULT NexusSoundEngine::PostTrigger( AkTriggerID TriggerID, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::PostTrigger( TriggerID, GameObjectID );
}
#pragma endregion

#pragma region WWISE_GAMEOBJECTS
AKRESULT NexusSoundEngine::RegisterGameObject( AkGameObjectID GameObjectID, const std::string& Name )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	const AKRESULT result = Name.empty() ? AK::SoundEngine::RegisterGameObj( GameObjectID )
		: AK::SoundEngine::RegisterGameObj( GameObjectID, Name.c_str() );
	if( result == AK_Success )
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		m_RegisteredGameObjects.insert( GameObjectID );
	}
	return result;
}

AKRESULT NexusSoundEngine::UnregisterGameObject( AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	// FAkAudioDevice::UnregisterComponent also drops the object from the listener sets
	bool wasDefaultListener = false;
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		wasDefaultListener = m_DefaultListeners.count( GameObjectID ) > 0;
	}
	if( wasDefaultListener )
	{
		RemoveDefaultListener( GameObjectID );
	}
	const AKRESULT result = AK::SoundEngine::UnregisterGameObj( GameObjectID );
	std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
	m_RegisteredGameObjects.erase( GameObjectID );
	return result;
}

AKRESULT NexusSoundEngine::SetGameObjectPosition( AkGameObjectID GameObjectID, const AkSoundPosition& Position )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetPosition( GameObjectID, Position );
}

AKRESULT NexusSoundEngine::SetGameObjectPosition( AkGameObjectID GameObjectID, AkReal64 X, AkReal64 Y, AkReal64 Z,
												  AkReal32 FrontX, AkReal32 FrontY, AkReal32 FrontZ,
												  AkReal32 TopX, AkReal32 TopY, AkReal32 TopZ )
{
	AkSoundPosition position;
	position.SetPosition( X, Y, Z );
	position.SetOrientation( FrontX, FrontY, FrontZ, TopX, TopY, TopZ );
	return SetGameObjectPosition( GameObjectID, position );
}

AKRESULT NexusSoundEngine::SetListenerPosition( AkGameObjectID ListenerID, const AkSoundPosition& Position )
{
	// Listeners are game objects in Wwise; the position call is the same
	return SetGameObjectPosition( ListenerID, Position );
}

AKRESULT NexusSoundEngine::SetMultiplePositions( AkGameObjectID GameObjectID, const std::vector<AkSoundPosition>& Positions,
												 AK::SoundEngine::MultiPositionType MultiPositionType )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	if( Positions.size() > 0xFFFF )
	{
		return AK_InvalidParameter;
	}
	return AK::SoundEngine::SetMultiplePositions( GameObjectID, Positions.data(), ( AkUInt16 )Positions.size(), MultiPositionType );
}

AKRESULT NexusSoundEngine::SetMultiplePositions( AkGameObjectID GameObjectID, const std::vector<AkChannelEmitter>& Emitters,
												 AK::SoundEngine::MultiPositionType MultiPositionType )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	if( Emitters.size() > 0xFFFF )
	{
		return AK_InvalidParameter;
	}
	return AK::SoundEngine::SetMultiplePositions( GameObjectID, Emitters.data(), ( AkUInt16 )Emitters.size(), MultiPositionType );
}

AKRESULT NexusSoundEngine::SetListeners( AkGameObjectID EmitterID, const std::vector<AkGameObjectID>& Listeners )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetListeners( EmitterID, Listeners.data(), ( AkUInt32 )Listeners.size() );
}

AKRESULT NexusSoundEngine::AddDefaultListener( AkGameObjectID ListenerID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	bool needsSpatialAudioListener = false;
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		if( !m_DefaultListeners.insert( ListenerID ).second )
		{
			return AK_Success; // already a default listener
		}
		needsSpatialAudioListener = ( m_SpatialAudioListener == AK_INVALID_GAME_OBJECT );
	}
	const AKRESULT result = AK::SoundEngine::AddDefaultListener( ListenerID );
	// The first default listener also becomes the Spatial Audio listener
	if( result == AK_Success && needsSpatialAudioListener )
	{
		SetSpatialAudioListener( ListenerID );
	}
	return result;
}

AKRESULT NexusSoundEngine::RemoveDefaultListener( AkGameObjectID ListenerID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	AkGameObjectID replacementListener = AK_INVALID_GAME_OBJECT;
	bool wasSpatialAudioListener = false;
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		m_DefaultListeners.erase( ListenerID );
		wasSpatialAudioListener = ( m_SpatialAudioListener == ListenerID );
		if( wasSpatialAudioListener && !m_DefaultListeners.empty() )
		{
			replacementListener = *m_DefaultListeners.begin();
		}
	}
	const AKRESULT result = AK::SoundEngine::RemoveDefaultListener( ListenerID );
	if( wasSpatialAudioListener )
	{
		AK::SpatialAudio::UnregisterListener( ListenerID );
		{
			std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
			m_SpatialAudioListener = AK_INVALID_GAME_OBJECT;
		}
		if( replacementListener != AK_INVALID_GAME_OBJECT )
		{
			SetSpatialAudioListener( replacementListener );
		}
	}
	return result;
}

bool NexusSoundEngine::SetSpatialAudioListener( AkGameObjectID ListenerID )
{
	NXS_WWISE_REQUIRE_INIT( false );
	AkGameObjectID previousListener = AK_INVALID_GAME_OBJECT;
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		previousListener = m_SpatialAudioListener;
	}
	if( previousListener == ListenerID )
	{
		return true;
	}
	if( previousListener != AK_INVALID_GAME_OBJECT )
	{
		AK::SpatialAudio::UnregisterListener( previousListener );
	}
	if( AK::SpatialAudio::RegisterListener( ListenerID ) != AK_Success )
	{
		std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
		m_SpatialAudioListener = AK_INVALID_GAME_OBJECT;
		return false;
	}
	std::lock_guard<std::mutex> lock( m_WwiseListenerMutex );
	m_SpatialAudioListener = ListenerID;
	return true;
}

AKRESULT NexusSoundEngine::SetAuxSends( AkGameObjectID GameObjectID, const std::vector<AkAuxSendValue>& AuxSendValues )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	std::vector<AkAuxSendValue> values = AuxSendValues; // the SDK takes a non-const array
	return AK::SoundEngine::SetGameObjectAuxSendValues( GameObjectID, values.empty() ? nullptr : values.data(), ( AkUInt32 )values.size() );
}

AKRESULT NexusSoundEngine::SetDistanceProbe( AkGameObjectID ListenerID, AkGameObjectID DistanceProbeID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetDistanceProbe( ListenerID, DistanceProbeID );
}

AKRESULT NexusSoundEngine::SetAttenuationScalingFactor( AkGameObjectID GameObjectID, AkReal32 ScalingFactor )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetScalingFactor( GameObjectID, ScalingFactor );
}

AKRESULT NexusSoundEngine::SetGameObjectRadius( AkGameObjectID GameObjectID, AkReal32 OuterRadius, AkReal32 InnerRadius )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetGameObjectRadius( GameObjectID, OuterRadius, InnerRadius );
}

AKRESULT NexusSoundEngine::SetGameObjectOutputBusVolume( AkGameObjectID EmitterID, AkGameObjectID ListenerID, AkReal32 ControlValue )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetGameObjectOutputBusVolume( EmitterID, ListenerID, ControlValue );
}

AKRESULT NexusSoundEngine::SetObjectObstructionAndOcclusion( AkGameObjectID EmitterID, AkGameObjectID ListenerID, AkReal32 Obstruction, AkReal32 Occlusion )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetObjectObstructionAndOcclusion( EmitterID, ListenerID, Obstruction, Occlusion );
}

AKRESULT NexusSoundEngine::SetMultipleObstructionAndOcclusion( AkGameObjectID EmitterID, AkGameObjectID ListenerID, AkObstructionOcclusionValues* Values, AkUInt32 NumValues )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetMultipleObstructionAndOcclusion( EmitterID, ListenerID, Values, NumValues );
}
#pragma endregion

#pragma region WWISE_SPATIAL_AUDIO
AKRESULT NexusSoundEngine::SetGeometry( AkGeometrySetID GeometrySetID, const AkGeometryParams& Params )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetGeometry( GeometrySetID, Params );
}

AKRESULT NexusSoundEngine::SetGeometryInstance( AkGeometryInstanceID GeometryInstanceID, const AkGeometryInstanceParams& Params )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetGeometryInstance( GeometryInstanceID, Params );
}

AKRESULT NexusSoundEngine::RemoveGeometrySet( AkGeometrySetID GeometrySetID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::RemoveGeometry( GeometrySetID );
}

AKRESULT NexusSoundEngine::RemoveGeometryInstance( AkGeometryInstanceID GeometryInstanceID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::RemoveGeometryInstance( GeometryInstanceID );
}

AKRESULT NexusSoundEngine::AddRoom( AkRoomID RoomID, const AkRoomParams& RoomParams, const std::string& RoomName )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetRoom( RoomID, RoomParams, NullIfEmpty( RoomName ) );
}

AKRESULT NexusSoundEngine::UpdateRoom( AkRoomID RoomID, const AkRoomParams& RoomParams, const std::string& RoomName )
{
	// SetRoom both creates and updates a room
	return AddRoom( RoomID, RoomParams, RoomName );
}

AKRESULT NexusSoundEngine::RemoveRoom( AkRoomID RoomID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::RemoveRoom( RoomID );
}

AKRESULT NexusSoundEngine::SetInSpatialAudioRoom( AkGameObjectID GameObjectID, AkRoomID RoomID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetGameObjectInRoom( GameObjectID, RoomID );
}

AKRESULT NexusSoundEngine::SetSpatialAudioPortal( AkPortalID PortalID, const AkPortalParams& PortalParams, const std::string& PortalName )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetPortal( PortalID, PortalParams, NullIfEmpty( PortalName ) );
}

AKRESULT NexusSoundEngine::RemoveSpatialAudioPortal( AkPortalID PortalID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::RemovePortal( PortalID );
}

AKRESULT NexusSoundEngine::SetPortalObstructionAndOcclusion( AkPortalID PortalID, AkReal32 Obstruction, AkReal32 Occlusion )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetPortalObstructionAndOcclusion( PortalID, Obstruction, Occlusion );
}

AKRESULT NexusSoundEngine::SetGameObjectToPortalObstruction( AkGameObjectID GameObjectID, AkPortalID PortalID, AkReal32 Obstruction )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetGameObjectToPortalObstruction( GameObjectID, PortalID, Obstruction );
}

AKRESULT NexusSoundEngine::SetPortalToPortalObstruction( AkPortalID PortalID0, AkPortalID PortalID1, AkReal32 Obstruction )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetPortalToPortalObstruction( PortalID0, PortalID1, Obstruction );
}

AKRESULT NexusSoundEngine::SetImageSource( AkImageSourceID ImageSourceID, const AkImageSourceSettings& ImageSourceInfo, const std::string& Name,
										   AkUniqueID AuxBusID, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetImageSource( ImageSourceID, ImageSourceInfo, NullIfEmpty( Name ), AuxBusID, GameObjectID );
}

AKRESULT NexusSoundEngine::RemoveImageSource( AkImageSourceID ImageSourceID, AkUniqueID AuxBusID, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::RemoveImageSource( ImageSourceID, AuxBusID, GameObjectID );
}

AKRESULT NexusSoundEngine::ClearImageSources( AkUniqueID AuxBusID, AkGameObjectID GameObjectID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::ClearImageSources( AuxBusID, GameObjectID );
}

AKRESULT NexusSoundEngine::SetEarlyReflectionsAuxBus( AkGameObjectID GameObjectID, AkAuxBusID AuxBusID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetEarlyReflectionsAuxSend( GameObjectID, AuxBusID );
}

AKRESULT NexusSoundEngine::SetEarlyReflectionsVolume( AkGameObjectID GameObjectID, AkReal32 SendVolume )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetEarlyReflectionsVolume( GameObjectID, SendVolume );
}

AKRESULT NexusSoundEngine::SetReflectionsOrder( AkUInt32 Order, bool bRefreshPaths )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SpatialAudio::SetReflectionsOrder( Order, bRefreshPaths );
}
#pragma endregion

#pragma region WWISE_OUTPUT
AKRESULT NexusSoundEngine::SetBusConfig( const std::string& BusName, AkChannelConfig Config )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetBusConfig( BusName.c_str(), Config );
}

AKRESULT NexusSoundEngine::SetPanningRule( AkPanningRule PanningRule, AkOutputDeviceID OutputID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetPanningRule( PanningRule, OutputID );
}

AkOutputDeviceID NexusSoundEngine::GetOutputID( const std::string& ShareSet, AkUInt32 DeviceID )
{
	NXS_WWISE_REQUIRE_INIT( AK_INVALID_OUTPUT_DEVICE_ID );
	return AK::SoundEngine::GetOutputID( ShareSet.c_str(), DeviceID );
}

AKRESULT NexusSoundEngine::ReplaceMainOutput( const AkOutputSettings& MainOutputSettings )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	// Output device 0 is the main output
	return AK::SoundEngine::ReplaceOutput( MainOutputSettings, 0 );
}

AKRESULT NexusSoundEngine::GetSpeakerAngles( std::vector<AkReal32>& OutSpeakerAngles, AkReal32& OutHeightAngle, AkOutputDeviceID OutputID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	AkUInt32 numAngles = 0;
	AKRESULT result = AK::SoundEngine::GetSpeakerAngles( nullptr, numAngles, OutHeightAngle, OutputID );
	if( result != AK_Success )
	{
		return result;
	}
	OutSpeakerAngles.resize( numAngles );
	return AK::SoundEngine::GetSpeakerAngles( OutSpeakerAngles.data(), numAngles, OutHeightAngle, OutputID );
}

AKRESULT NexusSoundEngine::SetSpeakerAngles( const std::vector<AkReal32>& SpeakerAngles, AkReal32 HeightAngle, AkOutputDeviceID OutputID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetSpeakerAngles( SpeakerAngles.data(), ( AkUInt32 )SpeakerAngles.size(), HeightAngle, OutputID );
}

AKRESULT NexusSoundEngine::SetOutputDeviceEffect( AkOutputDeviceID DeviceID, AkUInt32 FXIndex, AkUniqueID FXShareSetID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetOutputDeviceEffect( DeviceID, FXIndex, FXShareSetID );
}

AKRESULT NexusSoundEngine::SetBusEffect( const std::string& BusName, AkUInt32 FXIndex, AkUniqueID FXShareSetID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetBusEffect( BusName.c_str(), FXIndex, FXShareSetID );
}

AKRESULT NexusSoundEngine::SetBusEffect( AkUniqueID BusID, AkUInt32 FXIndex, AkUniqueID FXShareSetID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetBusEffect( BusID, FXIndex, FXShareSetID );
}

AKRESULT NexusSoundEngine::SetActorMixerEffect( AkUniqueID AudioNodeID, AkUInt32 FXIndex, AkUniqueID FXShareSetID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetActorMixerEffect( AudioNodeID, FXIndex, FXShareSetID );
}

AkUInt32 NexusSoundEngine::GetSampleRate()
{
	NXS_WWISE_REQUIRE_INIT( 0 );
	return AK::SoundEngine::GetSampleRate();
}

AKRESULT NexusSoundEngine::SetOfflineRendering( bool bEnable )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetOfflineRendering( bEnable );
}

AKRESULT NexusSoundEngine::SetOfflineRenderingFrameTime( AkReal32 FrameTimeInSeconds )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::SetOfflineRenderingFrameTime( FrameTimeInSeconds );
}
#pragma endregion

#pragma region WWISE_CALLBACKS
AKRESULT NexusSoundEngine::RegisterGlobalCallback( AkGlobalCallbackFunc Callback, AkUInt32 Location, void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::RegisterGlobalCallback( Callback, Location, Cookie );
}

AKRESULT NexusSoundEngine::UnregisterGlobalCallback( AkGlobalCallbackFunc Callback, AkUInt32 Location )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::UnregisterGlobalCallback( Callback, Location );
}

AKRESULT NexusSoundEngine::RegisterOutputDeviceMeteringCallback( AkOutputDeviceID OutputID, AkOutputDeviceMeteringCallbackFunc Callback, AkMeteringFlags MeteringFlags, void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::RegisterOutputDeviceMeteringCallback( OutputID, Callback, MeteringFlags, Cookie );
}

AKRESULT NexusSoundEngine::UnregisterOutputDeviceMeteringCallback( AkOutputDeviceID OutputID )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	// Registering a null callback removes the metering callback for the device
	return AK::SoundEngine::RegisterOutputDeviceMeteringCallback( OutputID, nullptr, ( AkMeteringFlags )0, nullptr );
}

AKRESULT NexusSoundEngine::RegisterCaptureCallback( AkCaptureCallbackFunc Callback, AkOutputDeviceID OutputID, void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::RegisterCaptureCallback( Callback, OutputID, Cookie );
}

AKRESULT NexusSoundEngine::UnregisterCaptureCallback( AkCaptureCallbackFunc Callback, AkOutputDeviceID OutputID, void* Cookie )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	return AK::SoundEngine::UnregisterCaptureCallback( Callback, OutputID, Cookie );
}
#pragma endregion

#pragma region WWISE_CAPTURE_AND_COMMS
bool NexusSoundEngine::StartOutputCapture( const std::string& Filename )
{
	NXS_WWISE_REQUIRE_INIT( false );
	const AkOSString osFilename = ToOSString( Filename );
	return AK::SoundEngine::StartOutputCapture( osFilename.c_str() ) == AK_Success;
}

bool NexusSoundEngine::AddOutputCaptureMarker( const std::string& MarkerText )
{
	NXS_WWISE_REQUIRE_INIT( false );
	return AK::SoundEngine::AddOutputCaptureMarker( MarkerText.c_str() ) == AK_Success;
}

bool NexusSoundEngine::StopOutputCapture()
{
	NXS_WWISE_REQUIRE_INIT( false );
	return AK::SoundEngine::StopOutputCapture() == AK_Success;
}

bool NexusSoundEngine::StartProfilerCapture( const std::string& Filename )
{
	NXS_WWISE_REQUIRE_INIT( false );
	const AkOSString osFilename = ToOSString( Filename );
	return AK::SoundEngine::StartProfilerCapture( osFilename.c_str() ) == AK_Success;
}

bool NexusSoundEngine::StopProfilerCapture()
{
	NXS_WWISE_REQUIRE_INIT( false );
	return AK::SoundEngine::StopProfilerCapture() == AK_Success;
}

AKRESULT NexusSoundEngine::RegisterPluginDLL( const std::string& DllName, const std::string& DllPath )
{
	NXS_WWISE_REQUIRE_INIT( AK_NotInitialized );
	const AkOSString osName = ToOSString( DllName );
	const AkOSString osPath = ToOSString( DllPath );
	return AK::SoundEngine::RegisterPluginDLL( osName.c_str(), DllPath.empty() ? nullptr : osPath.c_str() );
}

bool NexusSoundEngine::SendSoundEngineMessage( const std::string& Message, AK::Monitor::ErrorLevel Level )
{
	NXS_WWISE_REQUIRE_INIT( false );
	return AK::Monitor::PostString( Message.c_str(), Level ) == AK_Success;
}
#pragma endregion

// Diabolical of me to use their goverment name, alas
SCRIPTING_API_START( wavweworksinteractivesoundengine, "API for interacting with the running instance of the Wwise Sound Engine alongside the Nexus Mixing System's internal Sound Engine" )
SCRIPTING_API_END