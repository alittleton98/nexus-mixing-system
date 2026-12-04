using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace NexusMixingSystem;

public partial class EngineDashboardWindow : Window
{
    public EngineDashboardWindow()
    {
        InitializeComponent();
        DataContext = DeskViewModel.Instance;
        SourceInitialized += (_, _) => DarkTitleBar.Apply(this);
        Loaded += (_, _) => DeskViewModel.Instance.StartMeterSimulation();
        Closed += (_, _) => DeskViewModel.Instance.StopMeterSimulation();
        BuildRoutingMatrix();
    }

    private static readonly Brush ActiveCellBrush = new SolidColorBrush(Color.FromArgb(0x60, 0x2D, 0x6F, 0xA8));
    private static readonly Brush StripeBrush = new SolidColorBrush(Color.FromArgb(0x18, 0xFF, 0xFF, 0xFF));
    private const float WheelStep = 0.05f;

    /// <summary>
    /// Rows = ASIO inputs, columns = desk input strips. Each cell edits one float gain in
    /// DeskViewModel.Project.RoutingMatrix[input, channel]. Type a value (Enter / leave the cell to commit)
    /// or use the mouse wheel to step by 0.05. 0 = not routed.
    /// </summary>
    private void BuildRoutingMatrix()
    {
        var desk = DeskViewModel.Instance;
        var matrix = desk.Project.RoutingMatrix;
        var strips = desk.Inputs.ToList();
        int inputs = Math.Min(desk.AsioInputs.Count, matrix.GetLength(0));
        int outputs = Math.Min(strips.Count, matrix.GetLength(1));

        MatrixGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(90) });
        for (int c = 0; c < outputs; c++) MatrixGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(56) });
        MatrixGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        for (int r = 0; r < inputs; r++) MatrixGrid.RowDefinitions.Add(new RowDefinition { Height = new GridLength(24) });

        // column headers
        for (int c = 0; c < outputs; c++)
        {
            var header = new TextBlock
            {
                Text = $"{strips[c].Number}\n{strips[c].Name}",
                FontSize = 10,
                TextAlignment = TextAlignment.Center,
                TextTrimming = TextTrimming.CharacterEllipsis,
                Margin = new Thickness(0, 0, 0, 4),
            };
            Grid.SetColumn(header, c + 1);
            MatrixGrid.Children.Add(header);
        }

        for (int r = 0; r < inputs; r++)
        {
            var rowHeader = new TextBlock { Text = $"ASIO IN {r + 1}", FontSize = 11, VerticalAlignment = VerticalAlignment.Center };
            Grid.SetRow(rowHeader, r + 1);
            MatrixGrid.Children.Add(rowHeader);

            for (int c = 0; c < outputs; c++)
            {
                var bg = new Border { Background = (r + c) % 2 == 0 ? Brushes.Transparent : StripeBrush };
                Grid.SetRow(bg, r + 1); Grid.SetColumn(bg, c + 1);
                MatrixGrid.Children.Add(bg);

                var cell = CreateGainCell(matrix, r, c, $"ASIO IN {r + 1} → {strips[c].Name}");
                Grid.SetRow(cell, r + 1); Grid.SetColumn(cell, c + 1);
                MatrixGrid.Children.Add(cell);
            }
        }
    }

    private static TextBox CreateGainCell(float[,] matrix, int input, int output, string tip)
    {
        var box = new TextBox
        {
            Margin = new Thickness(2, 1, 2, 1),
            FontFamily = new FontFamily("Consolas"),
            FontSize = 11,
            TextAlignment = TextAlignment.Right,
            VerticalContentAlignment = VerticalAlignment.Center,
            Foreground = new SolidColorBrush(Color.FromRgb(0xDC, 0xDC, 0xDC)),
            CaretBrush = Brushes.White,
            BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Color.FromRgb(0x3F, 0x3F, 0x46)),
            ToolTip = tip + "  (gain; 0 = off, 1 = unity; wheel = ±0.05)",
        };

        void Show()
        {
            float v = matrix[input, output];
            box.Text = v.ToString("0.00", CultureInfo.InvariantCulture);
            box.Background = v != 0f ? ActiveCellBrush : Brushes.Transparent;
            box.Opacity = v != 0f ? 1.0 : 0.55;
        }

        void Commit()
        {
            string text = box.Text.Trim().Replace(',', '.');
            if (float.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out float v) && float.IsFinite(v))
                matrix[input, output] = v;
            Show(); // re-format, or revert an invalid entry
        }

        box.LostKeyboardFocus += (_, _) => Commit();
        box.KeyDown += (_, e) =>
        {
            if (e.Key == Key.Enter) { Commit(); box.SelectAll(); e.Handled = true; }
            else if (e.Key == Key.Escape) { Show(); e.Handled = true; }
        };
        box.PreviewMouseWheel += (_, e) =>
        {
            float v = matrix[input, output] + (e.Delta > 0 ? WheelStep : -WheelStep);
            matrix[input, output] = MathF.Round(MathF.Max(0f, v), 2);
            Show();
            e.Handled = true;
        };

        Show();
        return box;
    }

    // Real native call, carried over from the old MainWindow "Initialize" button.
    private void InitSoundEngine_Click(object sender, RoutedEventArgs e)
    {
        bool ok = NMS_NativeCode.NexusSoundEngine_InitializeSoundEngine();
        App.WriteLog(ok ? "Sound engine initialized" : "Sound engine initialization failed");
    }

    private void Command_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string cmd }) ConsoleDock.Dispatch(cmd);
    }

    private void Browse_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { Tag: string target } || FindName(target) is not TextBox box) return;
        var dlg = new OpenFileDialog { Filter = "VST3 plug-in (*.vst3)|*.vst3|All files|*.*" };
        if (dlg.ShowDialog(this) == true) box.Text = dlg.FileName;
    }
}
