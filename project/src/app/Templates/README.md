# Nexus Mixing System – UI templates

> **Template D (Engine / System Dashboard) is the official design.** `App.xaml.cs` opens
> `EngineDashboardWindow` as the main window. Templates A–C and `MainWindow` are kept for reference only and are not shown at startup.

Skeleton WPF layouts for the desktop app. They run on **mock data** (`Shared/MockDesk.cs`) and are **not wired
to the native libraries**. Buttons that would call the engine log what they would do to the console
(`ConsoleDock.Dispatch`). Styling is deliberately plain (`Shared/TemplateTheme.xaml`).

Open them from **MainWindow → "UI Templates..."**, or create one directly:
`Templates.TemplatePickerWindow.Create("A")`.

## The four templates

| | Template | Modelled on | Layout idea | Good for |
|---|---|---|---|---|
| A | **Classic Console** (`A_Console`) | Wwise Mixing Desk, FMOD Studio mixer, DAW consoles | Every strip in one horizontal scroll, master pinned right, view tabs + "strips in view" sidebar. Signal flow top→bottom: input → VST3 inserts → sends → pan → fader | One operator with mouse/keyboard, whole session visible |
| B | **Selected Channel + Bank** (`B_SelectedChannel`) | Yamaha CL / RIVAGE PM *Selected Channel View* + *Centralogic*, Avid S6 / DiGiCo "attention" workflows | Top: every parameter of ONE channel, left→right in signal-flow order (Patch, Inserts, EQ, Dynamics, Sends, Output). Bottom: bank of faders + bank select; SEL retargets the top | Detailed per-channel work, VST3 editing, pairing with a MIDI control surface (faders → bank, encoders → selected channel) |
| C | **Layered Live Surface** (`C_LayeredLive`) | Waves eMotion LV1 (layers + layer modes), Mixing Station / X32-Edit (meter bridge, custom layers) | Fixed fader bank fills the screen; layer buttons on the right; a *mode* bar swaps the top half of every strip (Strip / Inserts / Sends / EQ-Dyn / Routing) while the fader zone stays put; meter bridge + scene recall on top | Live/show use, touchscreens, network remote clients |
| D | **Engine / System Dashboard** (`D_EngineDashboard`) | Console *Setup/System* pages, LV1 System Inventory, Wwise Profiler/Soundcaster, NexusCLI | Left tabs, one per native module: Overview, ASIO device, VST3 signal chain + channel list, Wwise (banks/events/RTPC/state/switch/capture), Network (server + remote clients), Control surface (MIDI devices + mappings), Routing matrix, Project file fields | Setup, bring-up and debugging; works alongside A, B or C |

Every template includes `ConsoleDock`: the existing `CommandLineControl` plus an input row that follows NexusCLI's
syntax (`core <fn>`, `soundengine <fn>`, `server <fn>`, `hot-reload`).

## Shared pieces (`Shared/`)

- `MockDesk.cs` – view models that mirror native types: `ChannelStripVM` ↔ `NxsChannelStrip`, `InsertSlotVM` ↔
  `FChannelStripEffect`, `RemoteClientVM` ↔ `NxsRemoteClient`, `ProjectFieldVM` ↔ `nexus-projectfile-fmt`,
  and `MidiMappingVM` ↔ the Fader/Rotary/Button control types. It is a single shared instance with a mock meter timer.
- `FaderBlock` – the pan / meter / fader / M-S-SEL / name zone. Every template uses it, so it behaves the same everywhere.
- `ChannelStripControl` – full vertical strip (Template A).
- `LabeledSlider` – a "label / slider / value" row.
- `ConsoleDock` – console output plus CLI input.
- `TemplateHost` – shared window wiring (DataContext, dark title bar, meters).

## Wiring to the engine later

1. Replace `MockDesk` with a model filled from P/Invoke calls (`NMS_NativeCode`). Keep the property names and the XAML won't need to change.
2. `ConsoleDock.Dispatch` needs an exported `*_CallScriptFunction` C entry point for each module; today only the CLI can call
   `NexusScriptModule::CallScriptFunction`.
3. Meters: replace `TickMeters` with reads from the meter VST / `RegisterOutputDeviceMeteringCallback`.
4. "Edit…" on an insert should call `NxsChannelStrip::CreateView` for that slot.
