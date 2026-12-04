using System.Windows;

namespace NexusMixingSystem.Templates;

public partial class SelectedChannelWindow : Window
{
    public SelectedChannelWindow()
    {
        InitializeComponent();
        TemplateHost.Attach(this);
    }

    private void Step(int delta)
    {
        var desk = MockDesk.Instance;
        int i = desk.SelectedChannel == null ? 0 : desk.AllStrips.IndexOf(desk.SelectedChannel);
        int count = desk.AllStrips.Count;
        desk.SelectedChannel = desk.AllStrips[((i + delta) % count + count) % count];
    }

    private void Prev_Click(object sender, RoutedEventArgs e) => Step(-1);
    private void Next_Click(object sender, RoutedEventArgs e) => Step(+1);

    private void EditInsert_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { DataContext: InsertSlotVM slot })
            App.WriteLog($"[template] open VST3 editor for '{slot.Slot}' on '{MockDesk.Instance.SelectedChannel?.Name}' (stub -> NxsChannelStrip::CreateView)");
    }
}
