# =================================================================================================
# Nexus ASIO / VST3 Channel Strip Host  -  standalone, lightweight CMake project
# =================================================================================================
#
# WHAT THIS PROJECT IS
# --------------------
# A deliberately small, self-contained test host that is carved out of the main Nexus Mixing System
# project (../project). It does exactly three things:
#
#   1. Opens the ASIO device whose driver name is given by the NMSASIODEVICENAME environment
#      variable (the same variable the main project's CMakeLists mirrors into the C# app).
#      The sound engine (NxsSoundEngine) is also the VST3 host application, as in NexusSoundEngine.
#   2. Loads one instance of the channel strip VST3 plugin for every (mono) channel of that device.
#      Inside the ASIO buffer switch callback, channel N's input buffer is fed through channel N's
#      plugin instance and the result is written into channel N's output buffer. Each instance's
#      editor IPlugView is created (headless: no visible window).
#   3. Finds the plugin's "Send" parameters (the plugin under test exposes 8 sends) and sets their
#      values, both on the edit controller and on the audio processor.
#
# WHY IT IS "LIGHT"
# -----------------
# The main project pulls in Python (python-build-standalone + pybind11), Wwise, RtMidi, the WPF app,
# and the *entire* VST3 SDK build (smtg_enable_vst3_sdk(), which builds the 'base', 'sdk_common',
# 'sdk_hosting' libraries, validators, cmake helpers, and optionally VSTGUI). None of that is needed
# to host a single effect plugin, so this project:
#
#   * Downloads only the two VST3 SDK submodules that hosting actually needs ('pluginterfaces' and
#     'public.sdk'). The large 'vstgui4', 'base', 'doc', 'tutorials' and 'cmake' submodules are
#     never cloned.
#   * Never calls add_subdirectory() on the VST3 SDK. Instead it compiles the ~12 individual SDK
#     source files the host uses straight into the executable. No SDK library targets exist.
#   * Compiles only the three host-side ASIO SDK files (asio.cpp, asiodrivers.cpp, asiolist.cpp).
#   * Produces ONE executable and nothing else: no shared libraries, no Python modules, no scripts.
#   * Can reuse the SDK checkouts the main project already downloaded (see "OFFLINE / REUSE" below),
#     in which case configuring needs no network access at all.
#
# PLATFORM
# --------
# ASIO is a Windows-only driver model, so this project is Windows-only (MSVC or MinGW-w64).
#
# OFFLINE / REUSE
# ---------------
# CMake's FetchContent honours the variables FETCHCONTENT_SOURCE_DIR_<NAME>. When one of those is
# set, FetchContent skips the download and uses the given directory instead. This file sets them
# automatically to the copies under ../project/out/build/<preset>/_deps/ when those exist (the main
# project downloads the same SDKs there). You can also set them yourself on the command line:
#
#     cmake --preset x64-release -DFETCHCONTENT_SOURCE_DIR_VST3SDK=C:/sdks/vst3sdk
#                                -DFETCHCONTENT_SOURCE_DIR_ASIOSDK=C:/sdks/asiosdk
#
# Set -DNMS_REUSE_PROJECT_DEPS=OFF to always download fresh copies instead.
# =================================================================================================

# 3.24 is the first version with every FetchContent feature used here (SOURCE_SUBDIR trick,
# FETCHCONTENT_SOURCE_DIR_*, GIT_SUBMODULES with a list) and it ships with VS 2022.
cmake_minimum_required(VERSION 3.24)

project(nexus-asio-vst3-host
	VERSION 0.1.0
	DESCRIPTION "Minimal ASIO host that runs one VST3 channel strip per ASIO channel"
	LANGUAGES CXX)

# -------------------------------------------------------------------------------------------------
# Platform guard. ASIO only exists on Windows, so there is nothing useful to build elsewhere.
# Failing early here gives a clear message instead of hundreds of missing <windows.h> errors.
# -------------------------------------------------------------------------------------------------
if (NOT WIN32)
	message(FATAL_ERROR "nexus-asio-vst3-host requires Windows: the ASIO driver model is Windows-only.")
endif()

# -------------------------------------------------------------------------------------------------
# Language level. C++20 matches the main project (it uses std::format / starts_with). Extensions are
# turned off so MSVC and MinGW behave the same way.
# -------------------------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Only Debug and Release are meaningful here (the VST3 SDK headers key their behaviour off them).
# Default to Release when a single-config generator is used without CMAKE_BUILD_TYPE.
if (NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (Debug or Release)" FORCE)
endif()

# =================================================================================================
# Dependencies (downloaded or reused, never built as separate projects)
# =================================================================================================
include(FetchContent)

# Once the SDKs are on disk, do not contact the network again on every reconfigure.
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

# Pin the exact VST3 SDK release the main project currently builds against (v3.8.1, build 84) so
# both projects host plugins with identical SDK code. Change this one value to move SDK versions.
set(NMS_VST3SDK_TAG "v3.8.1_build_84" CACHE STRING "Git tag of steinbergmedia/vst3sdk to use")

# Pin the ASIO SDK to a specific commit so a future upstream change can't silently alter behaviour.
# (This is the commit that github.com/audiosdk/asio 'main' pointed to when this project was made.)
set(NMS_ASIOSDK_COMMIT "496a0765b8bb9c26f764f22f9a9712a937177db2" CACHE STRING "Git commit of audiosdk/asio to use")

# ---- Optional reuse of the main project's already-downloaded SDK copies --------------------------
option(NMS_REUSE_PROJECT_DEPS "Reuse the SDKs already downloaded by ../project when they exist" ON)
if (NMS_REUSE_PROJECT_DEPS)
	# Look in every preset build folder of the main project; the first one that has the SDK wins.
	foreach (_preset IN ITEMS x64-release x64-debug)
		set(_deps "${CMAKE_CURRENT_SOURCE_DIR}/../project/out/build/${_preset}/_deps")

		# The VST3 copy must contain the two submodules we compile from; check one header of each.
		if (NOT DEFINED FETCHCONTENT_SOURCE_DIR_VST3SDK
			AND EXISTS "${_deps}/vst3sdk-src/pluginterfaces/base/funknown.h"
			AND EXISTS "${_deps}/vst3sdk-src/public.sdk/source/vst/hosting/module.h")
			set(FETCHCONTENT_SOURCE_DIR_VST3SDK "${_deps}/vst3sdk-src")
			message(STATUS "Reusing VST3 SDK from the main project: ${FETCHCONTENT_SOURCE_DIR_VST3SDK}")
		endif()

		# The main project names its ASIO FetchContent dependency 'asio' (folder asio-src).
		if (NOT DEFINED FETCHCONTENT_SOURCE_DIR_ASIOSDK
			AND EXISTS "${_deps}/asio-src/common/asio.h")
			set(FETCHCONTENT_SOURCE_DIR_ASIOSDK "${_deps}/asio-src")
			message(STATUS "Reusing ASIO SDK from the main project: ${FETCHCONTENT_SOURCE_DIR_ASIOSDK}")
		endif()
	endforeach()
endif()

# ---- VST3 SDK ------------------------------------------------------------------------------------
# GIT_SUBMODULES limits the clone to the two submodules we need. Without it, FetchContent would
# clone every submodule, including the very large VSTGUI.
#
# SOURCE_SUBDIR points at a folder that does not exist. FetchContent_MakeAvailable() only calls
# add_subdirectory() when <source>/<SOURCE_SUBDIR>/CMakeLists.txt exists, so this is the documented
# way to say "download it, but do NOT run the SDK's own (heavy) CMake build".
FetchContent_Declare(vst3sdk
	GIT_REPOSITORY https://github.com/steinbergmedia/vst3sdk.git
	GIT_TAG        ${NMS_VST3SDK_TAG}
	GIT_SHALLOW    TRUE
	GIT_SUBMODULES pluginterfaces public.sdk
	GIT_PROGRESS   TRUE
	SOURCE_SUBDIR  "nms-download-only-do-not-build")

# ---- ASIO SDK ------------------------------------------------------------------------------------
# The ASIO SDK has no CMakeLists.txt at all, but SOURCE_SUBDIR is set anyway for clarity/safety.
FetchContent_Declare(asiosdk
	GIT_REPOSITORY https://github.com/audiosdk/asio.git
	GIT_TAG        ${NMS_ASIOSDK_COMMIT}
	GIT_PROGRESS   TRUE
	SOURCE_SUBDIR  "nms-download-only-do-not-build")

FetchContent_MakeAvailable(vst3sdk asiosdk)

set(VST3SDK_DIR "${vst3sdk_SOURCE_DIR}")
set(ASIOSDK_DIR "${asiosdk_SOURCE_DIR}")

# =================================================================================================
# Source lists
# =================================================================================================

# ---- VST3 SDK: the minimum set of .cpp files needed to HOST (not write) a VST3 plugin ------------
# Each file is listed with the reason it is here, so it is easy to see what can/can't be dropped.
set(NMS_VST3_SOURCES
	# FUnknown / FUID implementation (queryInterface helpers, UID string conversion).
	"${VST3SDK_DIR}/pluginterfaces/base/funknown.cpp"
	# Definitions of the base interface IDs (IPluginBase, IPluginFactory*, IBStream, ...).
	"${VST3SDK_DIR}/pluginterfaces/base/coreiids.cpp"
	# Definitions of every Vst:: interface ID (IComponent, IAudioProcessor, IEditController, ...).
	"${VST3SDK_DIR}/public.sdk/source/vst/vstinitiids.cpp"
	# Definitions of the GUI interface IDs IPlugView and IPlugFrame (editor view creation).
	"${VST3SDK_DIR}/public.sdk/source/common/commoniids.cpp"
	# VST3::Hosting::Module / PluginFactory / ClassInfo: loads the .vst3 and wraps its factory.
	"${VST3SDK_DIR}/public.sdk/source/vst/hosting/module.cpp"
	# Windows implementation of Module (LoadLibrary, bundle layout, VST3 search paths).
	"${VST3SDK_DIR}/public.sdk/source/vst/hosting/module_win32.cpp"
	# Vst::HostMessage / HostAttributeList: created by NxsSoundEngine::createInstance() for plugins.
	"${VST3SDK_DIR}/public.sdk/source/vst/hosting/hostclasses.cpp"
	# Vst::PlugInterfaceSupport: answers IPlugInterfaceSupport queries made to NxsSoundEngine.
	"${VST3SDK_DIR}/public.sdk/source/vst/hosting/pluginterfacesupport.cpp"
	# Vst::ParameterChanges / ParameterValueQueue: how parameter values reach the audio processor.
	"${VST3SDK_DIR}/public.sdk/source/vst/hosting/parameterchanges.cpp"
	# UTF-8 <-> UTF-16 helpers (plugin/parameter names are UTF-16 in VST3).
	"${VST3SDK_DIR}/public.sdk/source/vst/utility/stringconvert.cpp"
	"${VST3SDK_DIR}/public.sdk/source/common/commonstringconvert.cpp"
	# A simple in-memory IBStream, used to copy the component state into the edit controller.
	"${VST3SDK_DIR}/public.sdk/source/common/memorystream.cpp"
)

# ---- ASIO SDK: host-side files only --------------------------------------------------------------
# asio.cpp        - the ASIOInit/ASIOStart/... C API that forwards to the loaded driver object
# asiodrivers.cpp - AsioDrivers + loadAsioDriver(): finds and instantiates a driver by name
# asiolist.cpp    - enumerates installed ASIO drivers from the Windows registry (COM CLSIDs)
# The SDK's driver/ sample and host/sample/hostsample.cpp are intentionally NOT compiled.
set(NMS_ASIO_SOURCES
	"${ASIOSDK_DIR}/common/asio.cpp"
	"${ASIOSDK_DIR}/host/asiodrivers.cpp"
	"${ASIOSDK_DIR}/host/pc/asiolist.cpp"
)

# ---- This project's own sources ------------------------------------------------------------------
set(NMS_HOST_SOURCES
	src/main.cpp
	src/NxsCommon.h
	src/NxsSampleConvert.h
	src/NxsSoundEngine.h
	src/NxsSoundEngine.cpp
	src/NxsChannelStrip.h
	src/NxsChannelStrip.cpp
)

# Group SDK files into folders in IDEs (Visual Studio solution explorer) so they don't clutter src/.
source_group("SDK\\VST3" FILES ${NMS_VST3_SOURCES})
source_group("SDK\\ASIO" FILES ${NMS_ASIO_SOURCES})

# =================================================================================================
# The executable
# =================================================================================================
add_executable(NexusAsioVst3Host ${NMS_HOST_SOURCES} ${NMS_VST3_SOURCES} ${NMS_ASIO_SOURCES})

target_include_directories(NexusAsioVst3Host PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/src"
	# VST3 includes are written relative to the SDK root, e.g. "pluginterfaces/vst/ivstcomponent.h".
	"${VST3SDK_DIR}"
	# ASIO includes are flat file names ("asio.h", "asiodrivers.h", "asiolist.h").
	"${ASIOSDK_DIR}/common"
	"${ASIOSDK_DIR}/host"
	"${ASIOSDK_DIR}/host/pc"
)

target_compile_definitions(NexusAsioVst3Host PRIVATE
	# The VST3 SDK requires exactly one of DEVELOPMENT / RELEASE. MSVC would infer it from
	# _DEBUG/NDEBUG, but MinGW would not, so define it explicitly for every compiler.
	$<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>
	# Same DEBUG_CONFIG switch the main project uses: enables the verbose diagnostic logging.
	$<IF:$<CONFIG:Debug>,DEBUG_CONFIG=1,DEBUG_CONFIG=0>
	# Stop <windows.h> defining min()/max() macros that break std::min/std::max/std::clamp.
	# NOTE: WIN32_LEAN_AND_MEAN must NOT be defined globally: it strips <objbase.h> out of
	# <windows.h>, and the ASIO SDK's iasiodrv.h needs the COM 'interface' keyword from it.
	NOMINMAX
	# The ASIO SDK uses strcpy/sprintf; silence MSVC's "unsafe function" deprecation warnings.
	_CRT_SECURE_NO_WARNINGS
)

# Default plugin path used when neither the command line nor NMSCHANNELSTRIPVST3 provide one.
# It is the channel strip the older _project tree hosted (SanityVST.cpp). It is a cache variable so
# it can be changed at configure time without editing this file:
#     cmake --preset x64-release -DNMS_DEFAULT_CHANNEL_STRIP_VST3="C:/path/to/Strip.vst3"
# It is baked into the binary as a raw string literal (R"(...)") so backslashes need no escaping.
set(NMS_DEFAULT_CHANNEL_STRIP_VST3
	"C:/Program Files/Common Files/VST3/SSL Native Channel Strip 2.vst3"
	CACHE FILEPATH "Channel strip VST3 used when no path is given on the command line or in NMSCHANNELSTRIPVST3")
target_compile_definitions(NexusAsioVst3Host PRIVATE
	"NMS_DEFAULT_CHANNEL_STRIP_VST3_PATH=R\"(${NMS_DEFAULT_CHANNEL_STRIP_VST3})\"")

if (MSVC)
	target_compile_options(NexusAsioVst3Host PRIVATE
		/utf-8        # Source and execution character sets are UTF-8 (VST3 SDK expects this).
		/W3           # Reasonable warning level without drowning in SDK warnings.
		/permissive-  # Standards-conforming mode (same as new VS projects).
		/Zc:__cplusplus)
endif()

# System libraries:
#   ole32    - CoInitialize/CoCreateInstance (ASIO drivers are COM objects)
#   advapi32 - registry access (asiolist.cpp enumerates HKLM\SOFTWARE\ASIO)
#   shell32  - SHGetKnownFolderPath (module_win32.cpp locates the Common Files\VST3 folder)
#   uuid     - FOLDERID_* / IID_* GUID definitions used by the two calls above
target_link_libraries(NexusAsioVst3Host PRIVATE ole32 advapi32 shell32 uuid)

# MinGW only: link the C++ runtime statically so the .exe runs without MinGW DLLs on PATH.
if (MINGW)
	target_link_options(NexusAsioVst3Host PRIVATE -static -static-libgcc -static-libstdc++)
endif()

# Put the executable directly in the build folder (out/build/<preset>/NexusAsioVst3Host.exe).
# Note: NMSASIODEVICENAME is read at RUN time (std::getenv in main.cpp), not baked in at build time,
# so the same .exe can be pointed at a different ASIO device without rebuilding.
set_target_properties(NexusAsioVst3Host PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
