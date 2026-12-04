using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Input;
using System.Windows.Threading;

namespace NexusMixingSystem;

// ------------------------------------------------------------------------------------------------
// VIEW MODELS
// UI state for the Engine Dashboard. Each type mirrors a native type (see the comments).
// Values are placeholders until they are populated through NMS_NativeCode (P/Invoke); keep the
// property names when wiring so the XAML bindings stay valid.
// ------------------------------------------------------------------------------------------------

public abstract class ObservableObject : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected void Raise([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));

    protected bool Set<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return false;
        field = value;
        Raise(name);
        return true;
    }
}

public sealed class RelayCommand : ICommand
{
    private readonly Action<object?> run;
    public RelayCommand(Action<object?> run) => this.run = run;
    public event EventHandler? CanExecuteChanged { add { } remove { } }
    public bool CanExecute(object? parameter) => true;
    public void Execute(object? parameter) => run(parameter);
}

public enum StripKind { Input, Group, Aux, Master, Dca }

/// <summary>Mirrors FChannelStripEffect: one hosted VST3 in a strip (channel strip / bus comp / meter).</summary>
public sealed class InsertSlotVM : ObservableObject
{
    private bool enabled = true;
    public string Slot { get; init; } = "";        // "Channel Strip", "Bus Comp", "Meter"
    public string Plugin { get; init; } = "";      // plugin name or path from the project file
    public bool Enabled { get => enabled; set => Set(ref enabled, value); }
}

public sealed class SendVM : ObservableObject
{
    private double level = -20;
    private bool preFader;
    public string Target { get; init; } = "";
    public double Level { get => level; set => Set(ref level, value); }
    public bool PreFader { get => preFader; set => Set(ref preFader, value); }
}

public sealed class EqBandVM : ObservableObject
{
    private double freq, gain, q = 1.0;
    private bool enabled = true;
    public string Band { get; init; } = "";
    public double Freq { get => freq; set => Set(ref freq, value); }
    public double Gain { get => gain; set => Set(ref gain, value); }
    public double Q { get => q; set => Set(ref q, value); }
    public bool Enabled { get => enabled; set => Set(ref enabled, value); }
}

/// <summary>Mirrors NxsChannelStrip (Name, Number, asioChannels, Color) plus the mix state the UI needs.</summary>
public sealed class ChannelStripVM : ObservableObject
{
    private string name = "Track";
    private double fader = 0, pan = 0, gain = 0, meterL, meterR, gainReduction;
    private bool mute, solo, selected, phase, hpfOn;
    private double hpfFreq = 80;
    private double dynThreshold = -18, dynRatio = 4, dynAttack = 10, dynRelease = 120;

    public int Number { get; init; }
    public StripKind Kind { get; init; } = StripKind.Input;
    public string Color { get; init; } = "#FF29A3CC";   // from ChannelStripColors
    public string Config { get; init; } = "STEREO";      // EChannelConfiguration
    public string AsioChannels { get; init; } = "";      // e.g. "IN 1-2"
    public string OutputTarget { get; set; } = "Master";

    public string Name { get => name; set => Set(ref name, value); }
    public string Label => Kind == StripKind.Input ? Number.ToString() : Kind.ToString().ToUpperInvariant();

    public double Fader { get => fader; set { if (Set(ref fader, value)) Raise(nameof(FaderText)); } }
    public string FaderText => Fader <= -59.9 ? "-inf" : $"{Fader:+0.0;-0.0;0.0} dB";
    public double Pan { get => pan; set => Set(ref pan, value); }
    public double Gain { get => gain; set => Set(ref gain, value); }
    private bool visible = true;
    public bool Visible { get => visible; set => Set(ref visible, value); }   // per-view strip visibility (FMOD-style mixer views)
    public bool Mute { get => mute; set => Set(ref mute, value); }
    public bool Solo { get => solo; set => Set(ref solo, value); }
    // Selection is owned by DeskViewModel (exactly one selected strip, like a console's SEL keys).
    public bool Selected
    {
        get => selected;
        set { if (value) DeskViewModel.Instance.SelectedChannel = this; Raise(); }
    }
    internal void SetSelected(bool value) => Set(ref selected, value, nameof(Selected));
    public bool Phase { get => phase; set => Set(ref phase, value); }
    public bool HpfOn { get => hpfOn; set => Set(ref hpfOn, value); }
    public double HpfFreq { get => hpfFreq; set => Set(ref hpfFreq, value); }

    public double DynThreshold { get => dynThreshold; set => Set(ref dynThreshold, value); }
    public double DynRatio { get => dynRatio; set => Set(ref dynRatio, value); }
    public double DynAttack { get => dynAttack; set => Set(ref dynAttack, value); }
    public double DynRelease { get => dynRelease; set => Set(ref dynRelease, value); }

    // 0..1 for ProgressBar meters
    public double MeterL { get => meterL; set => Set(ref meterL, value); }
    public double MeterR { get => meterR; set => Set(ref meterR, value); }
    public double GainReduction { get => gainReduction; set => Set(ref gainReduction, value); }

    public ObservableCollection<InsertSlotVM> Inserts { get; } = new();
    public ObservableCollection<SendVM> Sends { get; } = new();
    public ObservableCollection<EqBandVM> Eq { get; } = new();
}

public sealed class RemoteClientVM
{
    // Mirrors NxsRemoteClient
    public int ClientID { get; init; }
    public string ClientName { get; init; } = "";
    public string ClientIP { get; init; } = "";
    public int ClientPort { get; init; }
    public string Role { get; init; } = "Remote";
    public string Status { get; init; } = "Connected";
}

public sealed class MidiMappingVM
{
    public string Device { get; init; } = "";
    public string Control { get; init; } = "";
    public string Type { get; init; } = "";   // Fader / Rotary / Button (NxsFaderControl, NxsRotaryControl, NxsButtonControl)
    public string Message { get; init; } = "";
    public string Target { get; set; } = "";
}

public sealed class ProjectFieldVM
{
    // Mirrors nexus-projectfile-fmt fields from file-formats.json
    public string Name { get; init; } = "";
    public string Type { get; init; } = "";
    public string Value { get; set; } = "";
    public string Description { get; init; } = "";
}

public sealed class LayerVM
{
    public string Name { get; init; } = "";
    public ObservableCollection<ChannelStripVM> Strips { get; } = new();
}

/// <summary>Whole-desk state. One shared instance used by the main window.</summary>
public sealed class DeskViewModel : ObservableObject
{
    private static DeskViewModel? instance;
    public static DeskViewModel Instance => instance ??= new DeskViewModel();

    private ChannelStripVM? selectedChannel;
    private LayerVM? currentLayer;
    private string currentScene = "01 - Default";
    private readonly DispatcherTimer meterTimer;
    private readonly Random rng = new();

    public string SessionName { get; set; } = "default-nmsconfig.nxs";
    public string Version => BuildDefines.NmsVersionString;

    // Engine status (NexusCore / NexusSoundEngine / NexusServer)
    public string CoreStatus { get; set; } = "Initialized";
    public string ScriptPath { get; set; } = BuildDefines.ScriptOutputDirectory + BuildDefines.ScriptDefaultName + BuildDefines.ScriptFileExtension;
    public string SoundEngineStatus { get; set; } = "Not initialized";
    public string AsioDevice { get; set; } = string.IsNullOrEmpty(BuildDefines.AsioDeviceName) ? "(none selected)" : BuildDefines.AsioDeviceName;
    public int SampleRate { get; set; } = 48000;
    public int BufferSize { get; set; } = 256;
    public string BufferRange { get; set; } = "64 / 2048 (gran. 32)";
    public string Latency { get; set; } = "In 5.3 ms / Out 6.1 ms";
    public string WwiseStatus { get; set; } = "Suspended";
    public string WwiseProject { get; set; } = "";
    public string ServerStatus { get; set; } = "Listening :7400";
    public string ControlSurfaceStatus { get; set; } = "1 device";
    public double CpuLoad { get; set; } = 12;

    public ObservableCollection<ChannelStripVM> Inputs { get; } = new();
    public ObservableCollection<ChannelStripVM> Groups { get; } = new();
    public ObservableCollection<ChannelStripVM> Auxes { get; } = new();
    public ObservableCollection<ChannelStripVM> Dcas { get; } = new();
    public ChannelStripVM Master { get; }
    public ObservableCollection<ChannelStripVM> Busses { get; } = new();     // Groups + Auxes
    public ObservableCollection<ChannelStripVM> AllStrips { get; } = new();
    public ObservableCollection<LayerVM> Layers { get; } = new();

    public ObservableCollection<string> Scenes { get; } = new() { "01 - Default", "02 - Soundcheck", "03 - Show A", "04 - Show B" };
    public ObservableCollection<string> SoundBanks { get; } = new() { "Init.bnk", "Music.bnk", "SFX_Common.bnk" };
    public ObservableCollection<string> WwiseEvents { get; } = new() { "Play_Music_Main", "Stop_All", "Play_Amb_Loop", "Play_VO_Test" };
    public ObservableCollection<RemoteClientVM> RemoteClients { get; } = new();
    public ObservableCollection<string> MidiDevices { get; } = new() { "Generic MCU Surface (in/out)", "nanoKONTROL2 (in)" };
    public ObservableCollection<MidiMappingVM> MidiMappings { get; } = new();
    public ObservableCollection<ProjectFieldVM> ProjectFields { get; } = new();

    /// <summary>
    /// Project file data (generated from file-formats.json). RoutingMatrix is float[512,512] of gains,
    /// indexed [ASIO input channel][desk channel], both 0-based. 0 = not routed, 1 = unity.
    /// </summary>
    public NexusProjectfileFmt Project { get; } = new();
    public ObservableCollection<string> AsioInputs { get; } = new();

    public ChannelStripVM? SelectedChannel
    {
        get => selectedChannel;
        set
        {
            if (ReferenceEquals(selectedChannel, value)) return;
            selectedChannel?.SetSelected(false);
            selectedChannel = value;
            value?.SetSelected(true);
            Raise();
        }
    }

    public LayerVM? CurrentLayer { get => currentLayer; set => Set(ref currentLayer, value); }
    public string CurrentScene { get => currentScene; set => Set(ref currentScene, value); }

    public ICommand SelectCommand { get; }

    private DeskViewModel()
    {
        SelectCommand = new RelayCommand(p => { if (p is ChannelStripVM s) SelectedChannel = s; });

        string[] colors = { "#FF29A3CC", "#FF29CC29", "#FFCC2929", "#FFCCC729", "#FFCC6D29", "#FF8E29CC" };
        (string name, string cfg, int color)[] inputs =
        {
            ("Kick", "MONO", 2), ("Snare", "MONO", 2), ("Overheads", "STEREO", 2), ("Bass DI", "MONO", 4),
            ("Gtr L", "MONO", 3), ("Gtr R", "MONO", 3), ("Keys", "STEREO", 5), ("Lead Vox", "MONO", 0),
            ("BGV", "STEREO", 0), ("Wwise Music", "STEREO", 1), ("Wwise SFX", "STEREO", 1), ("Wwise VO", "MONO", 1),
            ("Ambience", "QUAD", 1), ("Playback", "STEREO", 4), ("Talkback", "MONO", 3), ("Spare", "MONO", 0),
        };

        int asio = 1;
        for (int i = 0; i < inputs.Length; i++)
        {
            int width = inputs[i].cfg switch { "MONO" => 1, "STEREO" => 2, "QUAD" => 4, _ => 2 };
            var s = new ChannelStripVM
            {
                Number = i + 1,
                Name = inputs[i].name,
                Config = inputs[i].cfg,
                Color = colors[inputs[i].color],
                AsioChannels = width == 1 ? $"IN {asio}" : $"IN {asio}-{asio + width - 1}",
                Fader = -5 - (i % 4) * 2,
                Pan = (i % 3 - 1) * 0.3,
            };
            asio += width;
            AddDefaultProcessing(s, true);
            Inputs.Add(s);
        }
        for (int i = 1; i <= 32; i++) AsioInputs.Add($"ASIO IN {i}");

        foreach (var (n, c) in new[] { ("Drums", 2), ("Music", 1), ("SFX", 4), ("Dialog", 0) })
        {
            var g = new ChannelStripVM { Number = Groups.Count + 1, Name = n, Kind = StripKind.Group, Color = colors[c], Fader = -3 };
            AddDefaultProcessing(g, false);
            Groups.Add(g);
        }
        foreach (var n in new[] { "Reverb", "Delay" })
        {
            var a = new ChannelStripVM { Number = Auxes.Count + 1, Name = n, Kind = StripKind.Aux, Color = colors[5], Fader = -10 };
            AddDefaultProcessing(a, false);
            Auxes.Add(a);
        }
        foreach (var n in new[] { "Band", "Game", "Vox", "FX" })
            Dcas.Add(new ChannelStripVM { Number = Dcas.Count + 1, Name = n, Kind = StripKind.Dca, Color = "#FF808080" });

        Master = new ChannelStripVM { Number = 0, Name = "Master", Kind = StripKind.Master, Color = "#FFDDDDDD", Config = "STEREO", OutputTarget = "ASIO OUT 1-2" };
        Master.Inserts.Add(new InsertSlotVM { Slot = "Bus Comp", Plugin = "SSL Native Bus Compressor 2" });
        Master.Inserts.Add(new InsertSlotVM { Slot = "Meter", Plugin = "Meter VST3" });

        foreach (var s in Groups.Concat(Auxes)) Busses.Add(s);
        foreach (var s in Inputs.Concat(Busses)) AllStrips.Add(s);

        AddLayer("Inputs 1-8", Inputs.Take(8));
        AddLayer("Inputs 9-16", Inputs.Skip(8));
        AddLayer("Groups", Groups);
        AddLayer("Aux / FX", Auxes);
        AddLayer("DCA", Dcas);
        AddLayer("Custom: Game", Inputs.Where(s => s.Name.StartsWith("Wwise") || s.Name == "Ambience").Concat(Groups.Skip(1)));
        CurrentLayer = Layers[0];
        SelectedChannel = Inputs[0];

        RemoteClients.Add(new RemoteClientVM { ClientID = 1, ClientName = "FOH-Laptop", ClientIP = "192.168.1.20", ClientPort = 7401, Role = "Master" });
        RemoteClients.Add(new RemoteClientVM { ClientID = 2, ClientName = "Stage-iPad", ClientIP = "192.168.1.31", ClientPort = 7402 });
        RemoteClients.Add(new RemoteClientVM { ClientID = 3, ClientName = "Game-Build", ClientIP = "192.168.1.44", ClientPort = 7403, Status = "Idle" });

        for (int i = 1; i <= 8; i++)
            MidiMappings.Add(new MidiMappingVM { Device = "Generic MCU Surface", Control = $"Fader {i}", Type = "Fader", Message = $"PitchBend ch{i}", Target = $"Input {i} / Fader" });
        MidiMappings.Add(new MidiMappingVM { Device = "Generic MCU Surface", Control = "V-Pot 1", Type = "Rotary", Message = "CC 16", Target = "Selected / Pan" });
        MidiMappings.Add(new MidiMappingVM { Device = "Generic MCU Surface", Control = "Bank >", Type = "Button", Message = "Note 47", Target = "Next Layer" });

        ProjectFields.Add(new ProjectFieldVM { Name = "interactive_soundengine_enabled", Type = "bool", Value = "true", Description = "Whether the Wwise sound engine is enabled" });
        ProjectFields.Add(new ProjectFieldVM { Name = "soundengine_project_path", Type = "string", Value = "", Description = "Path to the Wwise project file" });
        ProjectFields.Add(new ProjectFieldVM { Name = "channel_strip_vst3_enabled", Type = "bool", Value = "true", Description = "Channel strip VST3 enabled" });
        ProjectFields.Add(new ProjectFieldVM { Name = "channel_strip_vst3", Type = "string", Value = "", Description = "Path to channel strip VST3" });
        ProjectFields.Add(new ProjectFieldVM { Name = "bus_compressor_vst3_enabled", Type = "bool", Value = "true", Description = "Bus compressor VST3 enabled" });
        ProjectFields.Add(new ProjectFieldVM { Name = "bus_compressor_vst3", Type = "string", Value = "", Description = "Path to bus compressor VST3" });
        ProjectFields.Add(new ProjectFieldVM { Name = "meter_vst3_enabled", Type = "bool", Value = "true", Description = "Meter VST3 enabled" });
        ProjectFields.Add(new ProjectFieldVM { Name = "meter_vst3", Type = "string", Value = "", Description = "Path to meter VST3" });
        ProjectFields.Add(new ProjectFieldVM { Name = "routing_matrix_enabled", Type = "bool", Value = "true", Description = "Routing matrix enabled" });
        ProjectFields.Add(new ProjectFieldVM { Name = "routing_matrix", Type = "float[512,512]", Value = "(edit in Routing Matrix tab)", Description = "Routing matrix gains, indexed [input channel][output channel]" });

        // Seed the matrix at unity gain from each strip's ASIO patch ("IN a" / "IN a-b").
        for (int c = 0; c < Inputs.Count; c++)
            foreach (int asioinputs in ParseAsio(Inputs[c].AsioChannels))
                Project.RoutingMatrix[asioinputs - 1, c] = 1.0f;

        meterTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(60) };
        meterTimer.Tick += (_, _) => TickMeters();
    }

    /// <summary>"IN 3" -> {3}, "IN 3-4" -> {3, 4} (1-based ASIO channel numbers).</summary>
    public static IEnumerable<int> ParseAsio(string label)
    {
        var parts = label.Replace("IN", "").Trim().Split('-');
        if (!int.TryParse(parts[0], out int a)) yield break;
        int b = parts.Length == 2 && int.TryParse(parts[1], out int bb) ? bb : a;
        for (int i = a; i <= b; i++) yield return i;
    }

    private void AddLayer(string name, IEnumerable<ChannelStripVM> strips)
    {
        var l = new LayerVM { Name = name };
        foreach (var s in strips) l.Strips.Add(s);
        Layers.Add(l);
    }

    private void AddDefaultProcessing(ChannelStripVM s, bool isInput)
    {
        if (isInput) s.Inserts.Add(new InsertSlotVM { Slot = "Channel Strip", Plugin = "SSL Native Channel Strip 2" });
        s.Inserts.Add(new InsertSlotVM { Slot = "Bus Comp", Plugin = "SSL Native Bus Compressor 2", Enabled = !isInput });
        s.Inserts.Add(new InsertSlotVM { Slot = "Meter", Plugin = "Meter VST3" });
        if (isInput)
        {
            s.Sends.Add(new SendVM { Target = "Reverb", Level = -18 });
            s.Sends.Add(new SendVM { Target = "Delay", Level = -30 });
            s.Sends.Add(new SendVM { Target = "Mon 1", Level = -10, PreFader = true });
            s.Sends.Add(new SendVM { Target = "Mon 2", Level = -60, PreFader = true });
        }
        s.Eq.Add(new EqBandVM { Band = "LF", Freq = 100, Gain = 0 });
        s.Eq.Add(new EqBandVM { Band = "LMF", Freq = 400, Gain = 0 });
        s.Eq.Add(new EqBandVM { Band = "HMF", Freq = 2500, Gain = 0 });
        s.Eq.Add(new EqBandVM { Band = "HF", Freq = 8000, Gain = 0 });
    }

    // ---- Meter simulation (replace with native metering) -------------------------------------------------------------------------
    private int meterUsers;
    public void StartMeterSimulation() { if (meterUsers++ == 0) meterTimer.Start(); }
    public void StopMeterSimulation() { if (--meterUsers <= 0) { meterUsers = 0; meterTimer.Stop(); } }

    private void TickMeters()
    {
        double master = 0;
        foreach (var s in AllStrips)
        {
            if (s.Mute) { s.MeterL = s.MeterR = 0; continue; }
            double target = Math.Clamp(0.45 + (s.Fader / 60.0) + rng.NextDouble() * 0.35, 0, 1);
            s.MeterL = s.MeterL * 0.6 + target * 0.4;
            s.MeterR = s.Config == "MONO" ? s.MeterL : s.MeterR * 0.6 + (target - rng.NextDouble() * 0.05) * 0.4;
            s.GainReduction = Math.Max(0, (s.MeterL - 0.6) * 0.8);
            master = Math.Max(master, s.MeterL);
        }
        Master.MeterL = Master.MeterL * 0.6 + master * 0.4;
        Master.MeterR = Master.MeterL * 0.97;
        Master.GainReduction = Math.Max(0, (Master.MeterL - 0.7));
    }
}
