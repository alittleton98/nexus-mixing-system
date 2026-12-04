using System.Windows;
using System.Windows.Controls;

namespace NexusMixingSystem.Templates;

public partial class LayeredLiveWindow : Window
{
    public LayeredLiveWindow()
    {
        InitializeComponent();
        TemplateHost.Attach(this);
        BankHost.ItemTemplate = (DataTemplate)FindResource("Mode.Strip");
    }

    private void Mode_Checked(object sender, RoutedEventArgs e)
    {
        if (BankHost == null || sender is not RadioButton { Tag: string key }) return;
        BankHost.ItemTemplate = (DataTemplate)FindResource(key);
    }

    private void StepScene(int delta)
    {
        var desk = MockDesk.Instance;
        int i = desk.Scenes.IndexOf(desk.CurrentScene);
        int n = desk.Scenes.Count;
        desk.CurrentScene = desk.Scenes[((i + delta) % n + n) % n];
        App.WriteLog($"[template] scene -> {desk.CurrentScene} (stub)");
    }

    private void ScenePrev_Click(object sender, RoutedEventArgs e) => StepScene(-1);
    private void SceneNext_Click(object sender, RoutedEventArgs e) => StepScene(+1);

    private void ClearSolo_Click(object sender, RoutedEventArgs e)
    {
        foreach (var s in MockDesk.Instance.AllStrips) s.Solo = false;
    }

    private void Stub_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string cmd }) ConsoleDock.Dispatch(cmd);
    }
}
