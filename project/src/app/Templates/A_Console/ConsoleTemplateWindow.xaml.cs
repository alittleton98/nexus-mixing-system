using System.Windows;
using System.Windows.Controls;

namespace NexusMixingSystem.Templates;

public partial class ConsoleTemplateWindow : Window
{
    public ConsoleTemplateWindow()
    {
        InitializeComponent();
        TemplateHost.Attach(this);
    }

    private void View_Checked(object sender, RoutedEventArgs e)
    {
        if (StripsHost == null || sender is not RadioButton rb) return;
        var desk = MockDesk.Instance;
        StripsHost.ItemsSource = (rb.Tag as string) switch
        {
            "Busses" => desk.Busses,
            "All" => desk.AllStrips,
            _ => desk.Inputs,
        };
    }

    private void Stub_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement fe && fe.Tag is string cmd) ConsoleDock.Dispatch(cmd);
    }
}
