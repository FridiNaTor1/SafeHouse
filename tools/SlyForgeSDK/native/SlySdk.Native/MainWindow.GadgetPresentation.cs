using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Data;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record GadgetLanguage(string Code, string Name);
    private static readonly GadgetLanguage[] GadgetLanguages =
    [
        new("nl", "Nederlands"), new("en", "English"), new("fr", "Français"), new("de", "Deutsch"),
        new("es", "Español"), new("it", "Italiano"), new("pt", "Português"), new("da", "Dansk"),
        new("fi", "Suomi"), new("no", "Norsk"), new("sv", "Svenska"), new("ja", "日本語"),
        new("ko", "한국어"), new("zh", "中文")
    ];

    private Border BuildGadgetPresentation(out CheckBox fuelPercent, out CheckBox heatMeter, out Button editJson)
    {
        var panel = new StackPanel { Margin = new Thickness(10, 7, 10, 7) };
        var card = new Border
        {
            Style = (Style)FindResource("Dock"), Child = panel, Margin = new Thickness(0, 0, 0, 10),
            Background = (Brush)FindResource("Input")
        };
        DockPanel.SetDock(card, Dock.Top);
        var settings = new WrapPanel();
        panel.Children.Add(settings);
        fuelPercent = MeterOption(T("Brandstofpercentage", "Fuel percentage"));
        heatMeter = MeterOption(T("Hittemeter", "Heat meter"));
        editJson = new Button { Content = T("JSON en talen…", "JSON and languages…"), Name = "EditGadgetJson" };
        settings.Children.Add(editJson);

        var gauge = new DockPanel { Margin = new Thickness(0, 7, 0, 0), MaxWidth = 350, HorizontalAlignment = HorizontalAlignment.Stretch };
        panel.Children.Add(gauge);
        var button = new Border
        {
            Child = new TextBlock { Text = "L1", FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center },
            Background = BrushOf(45, 54, 81), BorderBrush = BrushOf(111, 121, 164), BorderThickness = new Thickness(1),
            Padding = new Thickness(8, 2, 8, 2), CornerRadius = new CornerRadius(5), Margin = new Thickness(0, 0, 6, 0),
            ToolTip = T("Voorbeeld. De game toont je actuele knoptoewijzing.", "Preview. The game shows your current button assignment.")
        };
        DockPanel.SetDock(button, Dock.Left);
        gauge.Children.Add(button);
        var percent = new TextBlock
        {
            Text = "64%", FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(6, 0, 0, 0)
        };
        BindVisibility(percent, fuelPercent);
        DockPanel.SetDock(percent, Dock.Right);
        gauge.Children.Add(percent);
        var bars = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        gauge.Children.Add(bars);
        bars.Children.Add(PreviewMeter(64, 12, BrushOf(89, 171, 239)));
        var heat = PreviewMeter(38, 6, BrushOf(248, 146, 70));
        heat.Margin = new Thickness(2, 3, 2, 0);
        BindVisibility(heat, heatMeter);
        bars.Children.Add(heat);
        AutomationProperties.SetName(gauge, T("Voorbeeld van de Jetpack-HUD", "Jetpack HUD preview"));
        return card;

        CheckBox MeterOption(string label)
        {
            var option = new CheckBox { Content = label, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 14, 0) };
            settings.Children.Add(option);
            return option;
        }

        static void BindVisibility(FrameworkElement element, CheckBox source) => element.SetBinding(VisibilityProperty,
            new Binding(nameof(CheckBox.IsChecked)) { Source = source, Converter = new BooleanToVisibilityConverter() });

        static Border PreviewMeter(int value, int height, Brush color)
        {
            var fill = new Grid();
            fill.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(value, GridUnitType.Star) });
            fill.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(100 - value, GridUnitType.Star) });
            fill.Children.Add(new Border { Background = color, CornerRadius = new CornerRadius(2) });
            return new Border
            {
                Child = fill, Height = height, Padding = new Thickness(1), CornerRadius = new CornerRadius(3),
                BorderThickness = new Thickness(1), BorderBrush = BrushOf(87, 107, 145), Background = BrushOf(12, 19, 34)
            };
        }

        static SolidColorBrush BrushOf(byte red, byte green, byte blue) => new(Color.FromRgb(red, green, blue));
    }

    private SafeHouseGadgetDefinitions.Definition? ShowGadgetJson(Window owner, SafeHouseGadgetDefinitions.Definition original, string source)
    {
        var root = new DockPanel { Margin = new Thickness(14) };
        var dialog = new Window
        {
            Title = T("Gadget-JSON en vertalingen", "Gadget JSON and translations"), Owner = owner, Icon = Icon,
            WindowStyle = WindowStyle.ToolWindow, ShowInTaskbar = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(740, SystemParameters.WorkArea.Width - 24), Height = Math.Min(580, SystemParameters.WorkArea.Height - 24),
            MinWidth = 400, MinHeight = 340, Background = (Brush)FindResource("Panel"), Foreground = Foreground,
            Content = root, FontFamily = FontFamily, FontSize = FontSize
        };
        var toolbar = new DockPanel { Margin = new Thickness(0, 0, 0, 8) };
        DockPanel.SetDock(toolbar, Dock.Top);
        root.Children.Add(toolbar);
        var add = new Button { Content = T("Voeg vertaling toe", "Add translation"), Margin = new Thickness(6, 0, 0, 0) };
        DockPanel.SetDock(add, Dock.Right);
        toolbar.Children.Add(add);
        var language = new ComboBox
        {
            ItemsSource = GadgetLanguages, DisplayMemberPath = nameof(GadgetLanguage.Name),
            SelectedItem = GadgetLanguages.First(item => item.Code == (settings.Language == "nl" ? "nl" : "en"))
        };
        AutomationProperties.SetName(language, T("Speltaal", "Game language"));
        toolbar.Children.Add(language);
        var help = new TextBlock
        {
            Text = T("Bewerk name en description onder localized. SafeHouse kiest op basis van de speltaal. De bovenste velden zijn de standaardtekst.",
                "Edit name and description under localized. SafeHouse follows the game language. The top-level text is the fallback."),
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"), Margin = new Thickness(0, 0, 0, 8)
        };
        DockPanel.SetDock(help, Dock.Top);
        root.Children.Add(help);
        var footer = new DockPanel { Margin = new Thickness(0, 9, 0, 0) };
        DockPanel.SetDock(footer, Dock.Bottom);
        root.Children.Add(footer);
        var apply = new Button { Content = T("Pas JSON toe", "Apply JSON"), Style = (Style)FindResource("Primary") };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        cancel.Click += (_, _) => dialog.DialogResult = false;
        DockPanel.SetDock(apply, Dock.Right);
        DockPanel.SetDock(cancel, Dock.Right);
        footer.Children.Add(apply);
        footer.Children.Add(cancel);
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 10, 0) };
        footer.Children.Add(status);
        var editor = new TextEditor
        {
            Name = "GadgetDefinitionJson", Text = SafeHouseGadgetDefinitions.WriteJson(original),
            SyntaxHighlighting = jsonHighlighting,
            FontFamily = new FontFamily("Consolas"), FontSize = FontSize + 1,
            Background = (Brush)FindResource("Input"), Foreground = Foreground,
            ShowLineNumbers = true, WordWrap = true, VerticalScrollBarVisibility = ScrollBarVisibility.Auto
        };
        AutomationProperties.SetName(editor, T("Gadgetdefinitie", "Gadget definition"));
        _ = new ScriptCompletion(editor, () => true, () => settings.Language == "en", () => false,
            currentPath: () => source);
        root.Children.Add(editor);

        SafeHouseGadgetDefinitions.Definition? result = null;
        add.Click += (_, _) =>
        {
            if (language.SelectedItem is not GadgetLanguage selected || ReadDraft() is not { } definition) return;
            var translations = definition.Localized?.ToDictionary(item => item.Key, item => item.Value, StringComparer.Ordinal)
                ?? new Dictionary<string, SafeHouseGadgetDefinitions.LocalizedText>(StringComparer.Ordinal);
            if (translations.TryAdd(selected.Code, new(definition.Name, definition.Description)))
                editor.Text = SafeHouseGadgetDefinitions.WriteJson(definition with { Localized = translations });
            var offset = editor.Text.IndexOf($"\"{selected.Code}\":", StringComparison.Ordinal);
            if (offset >= 0)
            {
                editor.Select(offset, 0);
                editor.ScrollToLine(editor.Document.GetLineByOffset(offset).LineNumber);
                editor.Focus();
            }
        };
        apply.Click += (_, _) =>
        {
            result = ReadDraft();
            if (result is not null) dialog.DialogResult = true;
        };
        dialog.ShowDialog();
        return result;

        SafeHouseGadgetDefinitions.Definition? ReadDraft()
        {
            try
            {
                var definition = SafeHouseGadgetDefinitions.ParseJson(editor.Text);
                status.Text = "";
                return definition;
            }
            catch (Exception issue) when (issue is InvalidDataException or JsonException or EncoderFallbackException)
            {
                status.Text = issue.Message;
                return null;
            }
        }
    }

    private string? PromptJetpackId(Window owner, string suggested, IReadOnlyCollection<string> used)
    {
        var panel = new StackPanel { Margin = new Thickness(14) };
        var dialog = new Window
        {
            Title = T("Nieuwe Jetpack-variant", "New Jetpack variant"), Owner = owner, Icon = Icon,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Width = 430,
            SizeToContent = SizeToContent.Height, ResizeMode = ResizeMode.NoResize,
            Background = (Brush)FindResource("Panel"), Foreground = Foreground,
            Content = panel, FontFamily = FontFamily, FontSize = FontSize
        };
        panel.Children.Add(new TextBlock
        {
            Text = T("Geef de variant een vaste ID, bijvoorbeeld courier-jetpack. SafeHouse bewaart de knoptoewijzing onder die ID.",
                "Choose a stable ID such as courier-jetpack. SafeHouse saves the button assignment under this ID."),
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 8)
        });
        var input = new TextBox { Text = suggested, MaxLength = 48 };
        AutomationProperties.SetName(input, T("Variant-ID", "Variant ID"));
        panel.Children.Add(input);
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 5, 0, 7) };
        panel.Children.Add(status);
        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        panel.Children.Add(actions);
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var add = new Button { Content = T("Maak variant", "Create variant"), IsDefault = true, Style = (Style)FindResource("Primary") };
        actions.Children.Add(cancel);
        actions.Children.Add(add);
        input.TextChanged += (_, _) =>
        {
            try
            {
                var id = input.Text.Trim();
                SafeHouseGadgetDefinitions.ValidateId(id);
                var available = !used.Contains(id, StringComparer.Ordinal);
                add.IsEnabled = available;
                status.Text = available ? "" : T("Die ID bestaat al in het project.", "This ID already exists in the project.");
            }
            catch (InvalidDataException)
            {
                add.IsEnabled = false;
                status.Text = T("Gebruik 1–48 kleine letters of cijfers. Koppeltekens mogen tussen letters of cijfers staan.",
                    "Use 1–48 lowercase letters or digits. Hyphens may appear between letters or digits.");
            }
        };
        dialog.Loaded += (_, _) => { input.Focus(); input.SelectAll(); };
        add.Click += (_, _) => dialog.DialogResult = true;
        return dialog.ShowDialog() == true ? input.Text.Trim() : null;
    }
}
