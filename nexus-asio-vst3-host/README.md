# Nexus ASIO / VST3 Channel Strip Host

A small, standalone CMake project, separate from `../project`, that tests the Nexus Mixing Desk's audio path on its own:

1. **Opens the ASIO device** named by the `NMSASIODEVICENAME` environment variable.
2. **Loads one instance of the channel strip VST3 for every mono channel** of that device. In the ASIO buffer switch, each channel's input buffer runs through its own plugin instance and the result is written to that channel's output buffer:

   ```
   ASIO input 1 ──► channel strip #1 ──► ASIO output 1
   ASIO input 2 ──► channel strip #2 ──► ASIO output 2
   ...
   ASIO input N ──► channel strip #N ──► ASIO output N
   ```
3. **Creates each instance's editor `IPlugView`.** Every instance gets its editor view object, but no window is shown (the host has no UI).
4. **Sets the plugin's Send values.** It finds the plugin's 8 send parameters and sets them on every instance. Each value goes to both the plugin's edit controller and its audio processor.

The sound engine, `NxsSoundEngine`, is also the VST3 host application. It derives from `Vst::IHostApplication` and is used through `NxsSoundEngine::Get()`, the same pattern as `NexusSoundEngine` in `../project` and `ReactionSoundEngine` in `../_project1`.

It builds to a single console executable: `NexusAsioVst3Host.exe`.

---

## Contents

```
nexus-asio-vst3-host/
├── CMakeLists.txt          Build definition (compiles only the SDK files the host needs)
├── CMakePresets.json       x64-debug / x64-release presets (Ninja + MSVC), same style as ../project
├── README.md               This file
└── src/
    ├── main.cpp            Entry point: configuration, start-up order, run loop, shutdown
    ├── NxsSoundEngine.h/.cpp
    │                       VST3 host application (Vst::IHostApplication, NexusSoundEngine pattern)
    │                       + ASIO device + buffer switch (from NexusSoundEngine's ASIO code)
    ├── NxsChannelStrip.h/.cpp
    │                       One VST3 instance per channel (the NxsChannelStrip skeleton, filled in)
    ├── NxsSampleConvert.h  ASIO native sample formats <-> 32-bit float for the plugin
    └── NxsCommon.h         Logging + environment-variable helpers
```

---

## Requirements

| What | Version / notes |
|---|---|
| Windows | ASIO is Windows-only. `CMakeLists.txt` stops with an error on other platforms. |
| Visual Studio 2022 (C++ workload) | Provides `cl.exe`, Ninja and CMake. MinGW-w64 also works. |
| CMake | 3.24 or newer (the version bundled with VS 2022 is fine). |
| An ASIO driver | For example VB-Audio Matrix (`VB-Matrix VASIO-512`), which `../project` already uses. |
| The channel strip `.vst3` | The default is `C:\Program Files\Common Files\VST3\SSL Native Channel Strip 2.vst3`. You can change it (see below). |

### SDKs (fetched automatically, kept small)

| SDK | Source | What is used |
|---|---|---|
| VST3 SDK | `steinbergmedia/vst3sdk` tag **v3.8.1_build_84** (same as `../project`) | Only the `pluginterfaces` and `public.sdk` submodules are cloned. `vstgui4`, `base`, `doc`, `tutorials` and `cmake` are never downloaded. |
| ASIO SDK | `audiosdk/asio`, pinned commit | Only `asio.cpp`, `asiodrivers.cpp` and `asiolist.cpp` are compiled. |

**No download if `../project` was already built.** CMake first looks in `../project/out/build/x64-release/_deps/` and then `../project/out/build/x64-debug/_deps/`. If it finds copies of both SDKs there, it uses them and makes no network access. You can turn this off with `-DNMS_REUSE_PROJECT_DEPS=OFF`. You can also point CMake at any copy yourself:

```bat
cmake --preset x64-release -DFETCHCONTENT_SOURCE_DIR_VST3SDK=C:/sdks/vst3sdk -DFETCHCONTENT_SOURCE_DIR_ASIOSDK=C:/sdks/asio
```

---

## Building

From an **x64 Native Tools Command Prompt for VS 2022** (this gives you `cl.exe` and Ninja):

```bat
cd E:\Dev\reaction-mixing-desk\nexus-asio-vst3-host
cmake --preset x64-release
cmake --build --preset x64-release
```

The executable is written to `out\build\x64-release\NexusAsioVst3Host.exe`. Use `x64-debug` instead for a build with verbose per-channel logging (`DEBUG_CONFIG=1`).

You can also open the folder directly in Visual Studio. It picks up `CMakePresets.json` the same way it does for `../project`.

### Why the build is light

| `../project` | This project |
|---|---|
| Python runtime + pybind11 + generator step | none |
| Wwise SDK (required `WWISEVERSION`) | none |
| RtMidi, VB-Audio Matrix install check, WPF app | none |
| Full VST3 SDK CMake build (`smtg_enable_vst3_sdk`, `base`, `sdk_common`, `sdk_hosting` libraries) | 11 VST3 `.cpp` files compiled directly into the exe, no SDK targets |
| 4 modules × (shared + static) libraries + CLI | 1 executable |

The SDK's `Vst::PlugProvider` is not used. It depends on the SDK's `base` library, so `NxsChannelStrip` performs the same steps itself, which removes the need to build `base` at all.

---

## Running

### 1. Pick the ASIO device

```bat
NexusAsioVst3Host --list-drivers
set NMSASIODEVICENAME=VB-Matrix VASIO-512
```

`NMSASIODEVICENAME` is read when the program starts, not when it is built, so you don't need to rebuild to change the device. If the variable is missing or the name doesn't match a driver, the host prints the installed ASIO driver names.

### 2. Check how the plugin names its sends (recommended once per plugin)

```bat
NexusAsioVst3Host --list-params "C:\Program Files\Common Files\VST3\YourStrip.vst3"
```

This loads one plugin instance without opening ASIO. It prints every parameter with its ID, title, units, default value, current value and flags, followed by the sends the host would use. Example output (from the test plugin used to verify this project):

```
  index  id    title        units  default  current  flags
  1      200   Send 1 Pan          0.5000   0.5000   automate
  2      100   Send 1       dB     0.0000   0.0000   automate
  ...
Send parameters (8 of 8):
  Send 1 -> parameter id 100 'Send 1'
  ...
```

### 3. Run

```bat
set NMSASIODEVICENAME=VB-Matrix VASIO-512
set NMSCHANNELCOUNT=8
set NMSSENDVALUES=0.5
NexusAsioVst3Host "C:\Program Files\Common Files\VST3\YourStrip.vst3"
```

Press **Enter**, **q**, **Esc** or **Ctrl+C** to stop. You can also pass `--seconds N` to stop after N seconds. Every 5 seconds the host prints a status line with the number of buffer switches and the number of plugin `process()` errors.

### Configuration reference

| Setting | Where | Default | Meaning |
|---|---|---|---|
| ASIO device | `NMSASIODEVICENAME` | **required** | The ASIO driver name, exactly as it is registered. |
| Plugin path | 1st argument, otherwise `NMSCHANNELSTRIPVST3` | SSL Native Channel Strip 2 (CMake cache `NMS_DEFAULT_CHANNEL_STRIP_VST3`) | The channel strip `.vst3` file or bundle. |
| Channel count | `NMSCHANNELCOUNT` | every channel the device has | Maximum number of channels and plugin instances to run. VB-Matrix exposes up to 512 channels, and the host warns above 32. |
| Send values | `NMSSENDVALUES` | `0.5` | Normalized values from 0 to 1. A single value sets all 8 sends. A list such as `0.1,0.2,...,0.8` sets Send 1 to Send 8 in order. |
| Send IDs | `NMSSENDPARAMIDS` | (title search) | Comma-separated parameter IDs to use as Send 1 to Send 8. This skips the title search. |
| Send title regex | `NMSSENDPARAMPATTERN` | `\bsend\s*0?([1-8])(?![0-9])` | Case-insensitive. Capture group 1 must be the send number. |
| Attach views | `NMSATTACHVIEW` | `0` | The `IPlugView` is always created. `1` also attaches it to a hidden, never-shown window, for plugins that only finish setting up their editor in `IPlugView::attached()`. |
| Excluded titles | `NMSSENDEXCLUDEPATTERN` | `\b(pan\|bal\|mute\|on\|off\|pre\|post\|…)\b` | Parameters whose titles also match this are skipped, so "Send 1 Pan" is never treated as Send 1. |

The host works out which parameters are the sends in three steps:

1. If `NMSSENDPARAMIDS` is set, those IDs are used.
2. Otherwise it searches parameter titles with the regex.
3. If the regex matches nothing, it uses the first 8 writable parameters whose title contains "send".

Discovery runs once, on the first channel. The parameter IDs it finds are then used for every channel, because all instances of the same plugin have the same IDs.

### Exit codes

| Code | Meaning |
|---|---|
| 0 | Normal exit |
| 1 | Bad configuration, or `--help` |
| 2 | The ASIO driver failed to load or initialize |
| 3 | `ASIOCreateBuffers` failed |
| 4 | The VST3 module failed to load, or contains no audio effect class |
| 5 | No plugin instance could be started |
| 6 | `ASIOStart` failed |

---

## How it works

### Start-up order (`main.cpp`)

1. Read the configuration from the environment and the command line.
2. `NxsSoundEngine::InitializeASIODevice`: `loadAsioDriver`, `ASIOInit`, then read the channel counts, buffer size and sample rate.
3. `NxsSoundEngine::CreateAsioBuffers(N)`: create buffers for channels 0 to N-1 only, and register the callbacks. Streaming does **not** start yet.
4. Load the `.vst3` once, then call `NxsChannelStrip::StartChannelStrip` for each channel using the device's real sample rate and buffer size.
5. Discover the sends on the first instance and call `SetSendValue` on every instance.
6. `ASIOStart()`.
7. Run loop: watch for Enter, Ctrl+C, the timeout, or a reset request from the driver, and print status.
8. Shut down in reverse order: `ASIOStop` → plugins → ASIO buffers and driver → unload the module.

Loading the plugins between creating the buffers and starting ASIO means no buffer switch can fire while a plugin is still half set up.

### The host application (`NxsSoundEngine`)

Every plugin receives `NxsSoundEngine::Get()` as its host context: in `IPluginFactory3::setHostContext`, and in `initialize()` for every component and controller. It follows `NexusSoundEngine` / `ReactionSoundEngine` exactly:

| Member | Behaviour |
|---|---|
| `class NxsSoundEngine : public Vst::IHostApplication` | The engine itself is the host application. |
| `static NxsSoundEngine globalSoundEngine; static Get()` | A single, process-lifetime instance. ASIO allows only one driver per process, and the host context has to outlive every plugin. |
| `getName()` | Returns `"Nexus Mixing Desk"`. |
| `createInstance()` | Gives plugins a `Vst::HostMessage` for `IMessage` and a `Vst::HostAttributeList` for `IAttributeList`. Anything else is refused. |
| `queryInterface()` | Answers `FUnknown` and `IHostApplication`. |
| `addRef()` / `release()` | Return 1. The engine is static, so a plugin must never delete it. |

There is one addition over `NexusSoundEngine`: `queryInterface` also answers `Vst::IPlugInterfaceSupport`, through a `Vst::PlugInterfaceSupport` member. The SDK's own `Vst::HostApplication` does this too. Plugins use it to check which host interfaces are supported.

The first version of this project used the SDK's `Vst::HostApplication` as a separate host context, and called the ASIO class `NxsAsioHost`. Both are replaced by `NxsSoundEngine`.

### VST3 instance set-up (`NxsChannelStrip::StartChannelStrip`)

This follows the order required by the VST3 specification:

1. Create the `IComponent` from the factory and `initialize(host)` it.
2. Create the `IEditController`, either the separate controller class or the component itself for single-component plugins, and `initialize(host)` it.
3. Connect the component's and controller's `IConnectionPoint`s.
4. Copy the component's state into the controller (`getState` → `setComponentState`).
5. `setComponentHandler(this)`.
6. Send the channel name, number and colour through `IInfoListener`.
7. `setBusArrangements(mono, mono)`. If the plugin refuses mono, stereo is tried. The arrangement the plugin actually accepted is read back. The main buses are activated and every other bus (side-chains, event buses) is deactivated.
8. `setupProcessing(kRealtime, kSample32, ASIO buffer size, ASIO sample rate)`.
9. `setActive(true)`, then `setProcessing(true)`.
10. **`CreateView()`**: `IEditController::createView(kEditor)`, check HWND support, then `IPlugView::setFrame()` with the strip's `NxsPlugFrame`. With `NMSATTACHVIEW=1` it also calls `IPlugView::attached()` on a hidden window.

### The editor view (`IPlugView`)

* **Created for every instance and kept alive** for that instance's whole life. Some plugins only finish setting up their controller-side state once their editor view exists. `main` logs how many instances got a view, for example `IPlugView created for 8 of 8 instance(s)`, and warns if any are missing. A missing view does not stop audio.
* **No visible window.** By default the view is never attached to anything. With `NMSATTACHVIEW=1` it is attached to a `WS_POPUP` window that is never shown, the same approach as `_project`'s `SanityVST.cpp`.
* **`NxsPlugFrame`** is the host-side `IPlugFrame` that the view receives through `setFrame()`. When the plugin calls `resizeView()`, it resizes the hidden window if there is one and confirms the new size with `IPlugView::onSize()`, as the VST3 resize sequence requires.
* **Reference counting.** `createView()` returns a new reference, which is adopted with `owned()` and released exactly once. The old `_project` code never released its view.
* **Teardown order.** The view is destroyed first in `StopChannelStrip`: `removed()` if it was attached, then `setFrame(nullptr)`, release, and finally destroy the hidden window. This happens before the controller is terminated, as the spec requires.
* **Message pump.** View objects belong to the main thread. The run loop in `main` dispatches that thread's Windows messages (`PeekMessage`/`DispatchMessage`, waiting at most 20 ms between checks) so plugin timers and hidden editor windows keep working.

All buffers, the `ProcessData`, the `ProcessContext` and the parameter-change queues are allocated here, before audio starts. The audio thread never allocates.

### What happens in the buffer switch

For each channel, `NxsSoundEngine::ProcessBlock` calls `NxsChannelStrip::ProcessAudioForChannel`, which:

1. Moves any pending send values into `ProcessData.inputParameterChanges`, at sample offset 0.
2. Converts the ASIO input buffer from its native format to float and writes it to the plugin's main input. If the plugin is running in stereo, the mono signal is copied into both channels.
3. Calls `IAudioProcessor::process`.
4. Converts the plugin's main output (left channel, or the only channel) back to the ASIO output format, clamping integer formats to ±1.0.
5. If `process()` fails, or the plugin never started, the input is copied straight to the output so the channel still carries audio. The failure is counted and shown in the status line.

Finally, if the driver supports it, `ASIOOutputReady()` is called.

### How send values reach the plugin

In VST3, the controller and the processor are separate objects, and the host has to keep them in sync. `SetSendValue` therefore does two things:

* It calls `IEditController::setParamNormalized`, so the plugin's controller and UI report the new value.
* It stores the value in a lock-free slot (`std::atomic` value + `pending` flag). The audio thread picks it up at the start of the next block and passes it to `process()` through `IParameterChanges`.

If the plugin's controller changes a send by itself (`performEdit`), the change is forwarded to the processor through the same slot.

### Sample formats

`NxsSampleConvert.h` handles Int16, Int24 (packed), Int32, Int32 with 16/18/20/24 significant bits, Float32 and Float64, all little-endian. A channel in any other format (big-endian or DSD, which Windows ASIO drivers don't normally use) is reported at start-up and passed through without processing when the input and output formats match.

---

## Differences from the code it came from

| Origin | What changed here |
|---|---|
| `project/.../NexusSoundEngine` ASIO code | The driver name comes from `NMSASIODEVICENAME` at run time instead of the `ASIO_DEVICE_NAME` compile-time define. |
| | Both `bufferSwitch` and `bufferSwitchTimeInfo` are registered. The original left `bufferSwitch` null, which crashes with drivers that call it. |
| | Buffers are created only for the channels in use, not for all 512 inputs and 512 outputs. |
| | Fixed: `OnBufferSwitch` indexed the input buffer with the channel *count* instead of the channel index. |
| | Fixed: the sample-rate fallback returned an error when `ASIOCanSampleRate` *succeeded*. The condition is now the right way round. |
| | `asioMessage` answers the standard selectors (engine version, reset request, resync, latency change). |
| `project/.../NexusSoundEngine` host application | Same pattern (`IHostApplication`, global `Get()`, `getName`, `createInstance`, non-counted `addRef`/`release`). `IPlugInterfaceSupport` is added. |
| `project/.../NxsChannelStrip` (skeleton) | Every stub is implemented. The same names are kept (`Name`, `Number`, `StartChannelStrip`, `ProcessAudioForChannel`, `ChannelStripEffect`, the `IComponentHandler` overrides) so the code can be moved back into `../project`. |
| | `CreateView()` is implemented headless (view and frame, optional hidden attach). The bus compressor and meter plugins, the shared-memory pages and visible editor windows are left out, because this test host doesn't need them. |
| `_project/.../Channel.cpp`, `SanityVST.cpp` | The VST3 start-up order is reused. The missing steps are added: state sync, `setupProcessing`, `setActive`/`setProcessing`, a real `ProcessData`, and parameter changes. |

---

## Limitations

* **No visible editor windows.** Each instance has an `IPlugView`, but nothing is ever shown on screen.
* **`restartComponent`, sample-rate changes and ASIO reset requests are reported but not handled.** On a driver reset or sample-rate change the host stops cleanly. Restart it to pick up the new settings.
* **Every channel gets the same send values.** You can't set different sends per channel.
* **All plugin instances run one after another on the ASIO thread.** With many channels and a heavy plugin, use `NMSCHANNELCOUNT` to stay inside the buffer deadline.
* **Mono output only.** If the plugin is running in stereo, only its left output is written back to the channel.

---

## How this was verified

* **Compilation:** the full project compiles and links with a MinGW-w64 Windows cross-compiler, in both Debug and Release. This was done with a fresh SDK download and with locally provided SDK folders. The project's own sources produce no warnings with `-Wall -Wextra`. The fresh download contained only the `pluginterfaces` and `public.sdk` submodules, as intended. MSVC itself was not available, so the first real `cl.exe` build is yours.
* **Sample conversion:** every supported format was round-tripped from float to native and back. Each was within one least-significant bit, and values beyond ±1 clip instead of wrapping around.
* **VST3 hosting:** `NxsChannelStrip` was built natively on Linux with AddressSanitizer and UndefinedBehaviorSanitizer. It was run against a test plugin that defaults to stereo, has a side-chain bus, and has 8 "Send N" parameters each preceded by a decoy "Send N Pan" parameter. A harness standing in for the ASIO buffer switch (Int32 buffers) produced these results:
  * 4 instances started, and all of them negotiated mono.
  * All 8 sends mapped to the correct IDs, and every decoy was excluded.
  * Each processor received exactly the send values that were set.
  * The controller read back the same values.
  * The audio output matched the expected result within 1e-8.
  * No sanitizer errors.
* **Host application, views and the engine (second round):** the test plugin's controller checked its host context in `initialize()`. It saw `IHostApplication` named "Nexus Mixing Desk", `createInstance(IMessage)` succeeded, and `IPlugInterfaceSupport` was present. Its editor view recorded its own lifecycle: created, given a frame, `resizeView` to 640×480 confirmed through `onSize`, and destroyed with the frame already cleared. The real `NxsSoundEngine` ran with a stand-in ASIO driver (4 in/4 out, Int32, 256 frames, streaming from its own thread) through the start-up and shutdown order in `main.cpp`. The results:
  * 141 buffer switches, one for every block the driver produced.
  * ASIO output equalled the expected 0.5 × input within 1e-8.
  * All 4 instances received all 8 sends.
  * No AddressSanitizer/UBSan errors.
* **Not tested:** the attach-to-hidden-window path (`NMSATTACHVIEW=1`) is Windows-only, so it was compiled but not run. The real ASIO driver path (`NxsSoundEngine` with an actual Windows driver) was not run either. It follows `../project`'s ASIO sequence, with the fixes listed above, so test it on your machine with your device.
