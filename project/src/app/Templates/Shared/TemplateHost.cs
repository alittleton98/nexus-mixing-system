using System.Windows;

namespace NexusMixingSystem.Templates;

/// <summary>Common wiring for every template window: shared mock data, dark title bar, mock meters.</summary>
internal static class TemplateHost
{
    public static void Attach(Window window)
    {
        window.DataContext = MockDesk.Instance;
        window.SourceInitialized += (_, _) => DarkTitleBar.Apply(window);
        window.Loaded += (_, _) => MockDesk.Instance.StartMockMeters();
        window.Closed += (_, _) => MockDesk.Instance.StopMockMeters();
    }
}
