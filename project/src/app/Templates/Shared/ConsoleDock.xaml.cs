using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace NexusMixingSystem.Templates;

public partial class ConsoleDock : UserControl
{
    private readonly List<string> history = new();
    private int historyIndex = -1;

    public ConsoleDock()
    {
        InitializeComponent();
    }

    private string Target => (TargetBox.SelectedItem as ComboBoxItem)?.Content?.ToString() ?? "core";

    private void Send()
    {
        string text = InputBox.Text.Trim();
        if (text.Length == 0) return;

        // Allow typing the full CLI form ("soundengine Foo") as well as just the function name.
        string line = text.StartsWith("core ") || text.StartsWith("soundengine ") || text.StartsWith("server ") || text == "hot-reload"
            ? text
            : $"{Target} {text}";

        history.Add(line);
        historyIndex = history.Count;
        InputBox.Clear();
        Dispatch(line);
    }

    /// <summary>
    /// TODO(native): there is no exported C entry point for NexusScriptModule::CallScriptFunction yet.
    /// When one exists (e.g. NexusCore_CallScriptFunction / NexusSoundEngine_CallScriptFunction), call it here
    /// with the same routing NexusCLI.cpp uses.
    /// </summary>
    public static void Dispatch(string line)
    {
        App.WriteLog("> " + line);
        if (line == "hot-reload")
        {
            App.WriteLog("[template] hot-reload requested (stub -> NexusCore_CompileCoreScript)");
            return;
        }
        string host = line.Split(' ', 2)[0];
        string fn = line.Contains(' ') ? line.Split(' ', 2)[1] : "";
        App.WriteLog($"[template] would call {host}.CallScriptFunction(\"{fn}\") (not wired)");
    }

    private void Send_Click(object sender, RoutedEventArgs e) => Send();
    private void HotReload_Click(object sender, RoutedEventArgs e) => Dispatch("hot-reload");

    private void InputBox_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        switch (e.Key)
        {
            case Key.Enter:
                Send();
                e.Handled = true;
                break;
            case Key.Up when history.Count > 0:
                historyIndex = Math.Max(0, historyIndex - 1);
                InputBox.Text = history[historyIndex];
                InputBox.CaretIndex = InputBox.Text.Length;
                e.Handled = true;
                break;
            case Key.Down when history.Count > 0:
                historyIndex = Math.Min(history.Count, historyIndex + 1);
                InputBox.Text = historyIndex < history.Count ? history[historyIndex] : "";
                InputBox.CaretIndex = InputBox.Text.Length;
                e.Handled = true;
                break;
        }
    }
}
