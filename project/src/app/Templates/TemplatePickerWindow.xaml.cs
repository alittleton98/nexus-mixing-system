using System.Windows;

namespace NexusMixingSystem.Templates;

public partial class TemplatePickerWindow : Window
{
    public TemplatePickerWindow()
    {
        InitializeComponent();
        SourceInitialized += (_, _) => DarkTitleBar.Apply(this);
    }

    public static Window Create(string id) => id switch
    {
        "A" => new ConsoleTemplateWindow(),
        "B" => new SelectedChannelWindow(),
        "C" => new LayeredLiveWindow(),
        "D" => new EngineDashboardWindow(),
        _ => throw new ArgumentOutOfRangeException(nameof(id)),
    };

    private void Open_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string id })
        {
            var w = Create(id);
            w.Owner = Owner;
            w.Show();
        }
    }
}
