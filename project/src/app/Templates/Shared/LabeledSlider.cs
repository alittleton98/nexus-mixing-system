using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;

namespace NexusMixingSystem.Templates;

/// <summary>"LABEL [-----o-----] value" row. Code-only so it can be dropped anywhere in the templates.</summary>
public class LabeledSlider : Grid
{
    public static readonly DependencyProperty LabelProperty =
        DependencyProperty.Register(nameof(Label), typeof(string), typeof(LabeledSlider), new PropertyMetadata(""));
    public static readonly DependencyProperty ValueProperty =
        DependencyProperty.Register(nameof(Value), typeof(double), typeof(LabeledSlider),
            new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.BindsTwoWayByDefault));
    public static readonly DependencyProperty MinimumProperty =
        DependencyProperty.Register(nameof(Minimum), typeof(double), typeof(LabeledSlider), new PropertyMetadata(0.0));
    public static readonly DependencyProperty MaximumProperty =
        DependencyProperty.Register(nameof(Maximum), typeof(double), typeof(LabeledSlider), new PropertyMetadata(1.0));
    public static readonly DependencyProperty FormatProperty =
        DependencyProperty.Register(nameof(Format), typeof(string), typeof(LabeledSlider), new PropertyMetadata("{0:0.0}"));

    public string Label { get => (string)GetValue(LabelProperty); set => SetValue(LabelProperty, value); }
    public double Value { get => (double)GetValue(ValueProperty); set => SetValue(ValueProperty, value); }
    public double Minimum { get => (double)GetValue(MinimumProperty); set => SetValue(MinimumProperty, value); }
    public double Maximum { get => (double)GetValue(MaximumProperty); set => SetValue(MaximumProperty, value); }
    public string Format { get => (string)GetValue(FormatProperty); set => SetValue(FormatProperty, value); }

    public LabeledSlider()
    {
        Margin = new Thickness(0, 1, 0, 1);
        ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(62) });
        ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(52) });

        var label = new TextBlock { VerticalAlignment = VerticalAlignment.Center, FontSize = 11 };
        label.SetBinding(TextBlock.TextProperty, new Binding(nameof(Label)) { Source = this });

        var slider = new Slider { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(2, 0, 2, 0) };
        slider.SetBinding(RangeBase.MinimumProperty, new Binding(nameof(Minimum)) { Source = this });
        slider.SetBinding(RangeBase.MaximumProperty, new Binding(nameof(Maximum)) { Source = this });
        slider.SetBinding(RangeBase.ValueProperty, new Binding(nameof(Value)) { Source = this, Mode = BindingMode.TwoWay });
        SetColumn(slider, 1);

        var value = new TextBlock { VerticalAlignment = VerticalAlignment.Center, FontFamily = new System.Windows.Media.FontFamily("Consolas"), FontSize = 11, TextAlignment = TextAlignment.Right };
        value.SetBinding(TextBlock.TextProperty, new MultiBinding
        {
            Converter = new FormatConverter(),
            Bindings = { new Binding(nameof(Value)) { Source = this }, new Binding(nameof(Format)) { Source = this } },
        });
        SetColumn(value, 2);

        Children.Add(label);
        Children.Add(slider);
        Children.Add(value);
    }

    private sealed class FormatConverter : IMultiValueConverter
    {
        public object Convert(object[] values, Type targetType, object parameter, System.Globalization.CultureInfo culture)
            => values.Length == 2 && values[0] is double d && values[1] is string f ? string.Format(f, d) : "";
        public object[] ConvertBack(object value, Type[] targetTypes, object parameter, System.Globalization.CultureInfo culture)
            => throw new NotSupportedException();
    }
}
