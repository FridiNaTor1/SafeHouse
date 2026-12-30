using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenModValueForm(string? target = null) => Try(() =>
    {
        if (project is not { } archive || ResolveValueFormTarget(archive, target) is not { } file) return;
        var layout = ModValueForm.ParseLayout(ModValueForm.ReadLayout(archive, file), file);
        ShowValueForm(archive, layout, this);
    });

    private void EditModValueForm(string? target = null) => Try(() =>
    {
        if (project is not { } archive || ResolveValueFormTarget(archive, target) is not { } file) return;
        ShowValueFormDesigner(archive, file);
    });

    private string? ResolveValueFormTarget(ProjectArchive archive, string? target)
    {
        if (target is not null && ModValueForm.IsTarget(target) && archive.Entries.ContainsKey(target)) return target;
        if (sourcePath is { } source && ModValueForm.IsTarget(source) && archive.Entries.ContainsKey(source)) return source;
        var files = archive.Entries.Keys.Where(path => ModValueForm.IsTarget(path)
                && path != ScenePath && path != TextureMapPath && path != WorldEditsPath
                && path != SafeHouseSpliceScripts.SourceIndex)
            .Order(StringComparer.OrdinalIgnoreCase).ToArray();
        if (files.Length == 1) return files[0];
        if (files.Length == 0)
        {
            Log(T("Maak of importeer eerst een JSON-bestand voor de waarden.", "Create or import a JSON file for the values first."), true);
            return null;
        }
        var panel = NewFormPanel();
        var dialog = ValueFormWindow(this, T("Kies het JSON-bestand", "Choose the JSON file"), panel, 520, 390);
        ValueFormFooter(panel, T("Openen", "Open"), out var open, out _);
        var list = new ListBox { ItemsSource = files, SelectedIndex = 0 };
        panel.Children.Add(list);
        open.Click += (_, _) => dialog.DialogResult = true;
        list.MouseDoubleClick += (_, _) => { if (list.SelectedItem is not null) dialog.DialogResult = true; };
        return dialog.ShowDialog() == true ? list.SelectedItem as string : null;
    }

    private void ShowValueFormDesigner(ProjectArchive archive, string target)
    {
        var source = ModValueForm.SourcePath(target);
        var panel = NewFormPanel();
        var dialog = ValueFormWindow(this, T("Ontwerp waardenformulier", "Design value form"), panel, 740, 670);
        var footer = ValueFormFooter(panel, T("Bewaar vormgeving", "Save layout"), out var save, out var status);
        var preview = new Button { Content = T("Voorbeeld", "Preview"), Margin = new Thickness(0, 0, 6, 0) };
        DockPanel.SetDock(preview, Dock.Right);
        footer.Children.Insert(1, preview);
        panel.Children.Add(FormHeading(target,
            T("Gebruik een JSON-pad per veld, bijvoorbeeld /fuelCapacity of /hud/opacity. Benoem velden en voeg secties, een slider of keuzes toe.",
                "Use one JSON pointer per field, such as /fuelCapacity or /hud/opacity. Add labels, sections, a slider or choices.")));
        var editor = new TextEditor
        {
            Text = ModValueForm.ReadLayout(archive, target), SyntaxHighlighting = jsonHighlighting,
            FontFamily = new FontFamily("Consolas"), FontSize = FontSize + 1,
            Background = (Brush)FindResource("Input"), Foreground = Foreground,
            ShowLineNumbers = true, WordWrap = true, VerticalScrollBarVisibility = ScrollBarVisibility.Auto
        };
        AutomationProperties.SetName(editor, T("JSON van het waardenformulier", "Value form JSON"));
        _ = new ScriptCompletion(editor, () => true, () => settings.Language == "en", () => false,
            currentPath: () => source);
        panel.Children.Add(editor);
        dialog.Loaded += (_, _) => editor.Focus();
        preview.Click += (_, _) => ShowDraft(previewOnly: true);
        save.Click += (_, _) => ShowDraft(previewOnly: false);
        dialog.ShowDialog();

        void ShowDraft(bool previewOnly)
        {
            if (!ReferenceEquals(project, archive)) return;
            try
            {
                var schema = ModValueForm.ParseLayout(editor.Text, target);
                _ = ModValueForm.Bind(schema, ModValueForm.ReadObject(archive.ReadText(target))).ToArray();
                status.Text = "";
                if (previewOnly)
                {
                    ShowValueForm(archive, schema, dialog, previewOnly: true);
                    return;
                }
                archive.SetText(source, editor.Text);
                modified = true;
                ReloadValueFormSource(source);
                dialog.DialogResult = true;
                Log(T($"Formulier bewaard · {target}", $"Form saved · {target}"));
            }
            catch (Exception issue) when (IsValueFormError(issue))
            {
                status.Text = issue.Message;
            }
        }
    }

    private void ShowValueForm(ProjectArchive archive, ModValueForm.Layout schema, Window owner, bool previewOnly = false)
    {
        var original = archive.ReadText(schema.Target);
        var values = ModValueForm.ReadObject(original);
        var bindings = ModValueForm.Bind(schema, values).ToArray();
        var panel = NewFormPanel();
        var dialog = ValueFormWindow(owner, FormLocale(schema.Title, schema.TitleNl), panel, 635, 720);
        var footer = ValueFormFooter(panel, T("Pas waarden toe", "Apply values"), out var apply, out var status);
        var closeForLayout = false;
        if (previewOnly) apply.Visibility = Visibility.Collapsed;
        else
        {
            var design = new Button { Content = T("Bewerk formulier-JSON…", "Edit form JSON…"), Margin = new Thickness(0, 0, 6, 0) };
            DockPanel.SetDock(design, Dock.Right);
            footer.Children.Insert(1, design);
            design.Click += (_, _) => { closeForLayout = true; dialog.DialogResult = false; };
        }
        panel.Children.Add(FormHeading(schema.Target, previewOnly
            ? T("Voorbeeld van het formulier.", "Preview of the form.")
            : T("Wijzig de waarden in dit JSON-bestand en bewaar daarna je modproject.", "Update the values in this JSON file, then save your mod project.")));
        var details = new StackPanel { Margin = new Thickness(0, 0, 12, 0) };
        panel.Children.Add(new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = details });
        var editors = new List<(ModValueForm.Binding Binding, Func<JsonNode> Read)>();
        foreach (var section in bindings.GroupBy(item => FormLocale(item.Field.Section ?? "", item.Field.SectionNl)))
        {
            if (section.Key.Length > 0) details.Children.Add(new TextBlock
            {
                Text = section.Key, FontSize = FontSize + 1, FontWeight = FontWeights.SemiBold,
                TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 8, 0, 7)
            });
            foreach (var item in section)
            {
                var (control, read) = ValueControl(item, schema.Target);
                var label = FormLocale(item.Field.Label, item.Field.LabelNl);
                var help = FormLocale(item.Field.Help ?? "", item.Field.HelpNl);
                var row = new Grid { Margin = new Thickness(0, 0, 0, 8), ToolTip = help.Length > 0 ? help : item.Field.Path };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(2, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(3, GridUnitType.Star) });
                row.Children.Add(new Label
                {
                    Content = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap },
                    VerticalContentAlignment = VerticalAlignment.Center, Target = control,
                    Padding = new Thickness(0, 2, 8, 2)
                });
                AutomationProperties.SetName(control, label);
                if (help.Length > 0) AutomationProperties.SetHelpText(control, help);
                Grid.SetColumn(control, 1);
                row.Children.Add(control);
                details.Children.Add(row);
                editors.Add((item, read));
            }
        }
        if (bindings.Length == 0)
        {
            status.Text = T("Voeg velden toe in het formulier-JSON.", "Add fields in the form JSON.");
            apply.IsEnabled = false;
        }
        apply.Click += (_, _) =>
        {
            try
            {
                if (!ReferenceEquals(project, archive) || archive.ReadText(schema.Target) != original)
                    throw new InvalidDataException(T("Het JSON-bestand is intussen gewijzigd. Open het formulier opnieuw.",
                        "The JSON file changed while the form was open. Reopen the form."));
                var edits = editors.Select(editor => (editor.Binding, Value: editor.Read())).ToArray();
                foreach (var edit in edits) ModValueForm.CheckValue(edit.Binding, edit.Value);
                var updated = ModValueForm.ReadObject(original);
                var destinations = ModValueForm.Bind(schema, updated).ToArray();
                var changed = false;
                for (var index = 0; index < edits.Length; index++)
                {
                    var edit = edits[index];
                    if (JsonNode.DeepEquals(edit.Binding.Value, edit.Value)) continue;
                    destinations[index].Write(edit.Value.DeepClone());
                    changed = true;
                }
                if (changed)
                {
                    var result = ModValueForm.Serialize(updated);
                    ValidateModFormTarget(archive, schema.Target, result);
                    archive.SetText(schema.Target, result);
                    modified = true;
                    ReloadValueFormSource(schema.Target);
                    Log(T($"Waarden aangepast · {schema.Target}", $"Values updated · {schema.Target}"));
                }
                dialog.DialogResult = true;
            }
            catch (Exception issue) when (IsValueFormError(issue))
            {
                status.Text = issue.Message;
            }
        };
        dialog.ShowDialog();
        if (closeForLayout && ReferenceEquals(project, archive)) ShowValueFormDesigner(archive, schema.Target);
    }

    private static void ValidateModFormTarget(ProjectArchive archive, string target, string value)
    {
        if (target == SafeHouseVehicleAppearance.SettingsPath)
        {
            SafeHouseVehicleAppearance.ValidateSettings(value);
            return;
        }
        if (!SafeHouseGadgetDefinitions.IsSource(target)) return;
        var entries = archive.Entries.Where(item => !SafeHouseGadgetDefinitions.IsSource(item.Key))
            .ToDictionary(item => item.Key, item => item.Value, StringComparer.Ordinal);
        entries[target] = Encoding.UTF8.GetBytes(value);
        foreach (var _ in SafeHouseGadgetDefinitions.PackageEntries(entries, archive.Manifest)) { }
    }

    private (FrameworkElement Element, Func<JsonNode> Read) ValueControl(ModValueForm.Binding item, string target)
    {
        if (item.Field.Choices is { } choices)
        {
            var picker = new ComboBox
            {
                ItemsSource = choices.Select(choice => target == SafeHouseVehicleAppearance.SettingsPath && item.Field.Path == "/waterBehavior"
                    ? ValueLabel(choice) switch
                    {
                        "stock" => T("Origineel spelgedrag", "Original game behavior"),
                        "sink" => T("Zinken · bestuurder ontsnapt", "Sink · driver escapes"),
                        "sinkWithDriverDeath" => T("Zinken · bestuurder verdrinkt", "Sink · driver drowns"),
                        var label => label
                    }
                    : ValueLabel(choice)).ToArray(),
                SelectedIndex = Array.FindIndex(choices, choice => JsonNode.DeepEquals(choice, item.Value))
            };
            return (picker, () => choices[picker.SelectedIndex].DeepClone());
        }
        var kind = item.Value.GetValueKind();
        if (kind is JsonValueKind.True or JsonValueKind.False)
        {
            var check = new CheckBox { IsChecked = kind == JsonValueKind.True, VerticalAlignment = VerticalAlignment.Center };
            return (check, () => JsonValue.Create(check.IsChecked == true));
        }
        if (item.Field.Widget == "slider")
        {
            var slider = new Slider
            {
                Minimum = (double)item.Field.Min!.Value, Maximum = (double)item.Field.Max!.Value,
                Value = (double)ModValueForm.NumberValue(item.Value), TickFrequency = (double)(item.Field.Step ?? 1),
                IsSnapToTickEnabled = item.Field.Step.HasValue, VerticalAlignment = VerticalAlignment.Center
            };
            var strip = new DockPanel();
            var label = new TextBlock
            {
                Text = ValueLabel(item.Value), MinWidth = 58, TextAlignment = TextAlignment.Right,
                VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(7, 0, 0, 0)
            };
            DockPanel.SetDock(label, Dock.Right);
            strip.Children.Add(label);
            strip.Children.Add(slider);
            AutomationProperties.SetName(slider, FormLocale(item.Field.Label, item.Field.LabelNl));
            JsonNode currentValue = item.Value;
            slider.ValueChanged += (_, _) =>
            {
                currentValue = JsonValue.Create(Math.Round((decimal)slider.Value, 8));
                label.Text = ValueLabel(currentValue);
            };
            return (strip, () => currentValue);
        }
        var originalText = ValueLabel(item.Value);
        var text = new TextBox { Text = originalText, TextWrapping = TextWrapping.Wrap, MaxLength = 4096 };
        return (text, () =>
        {
            if (text.Text == originalText) return item.Value;
            if (kind == JsonValueKind.String) return JsonValue.Create(text.Text);
            if (decimal.TryParse(text.Text, NumberStyles.Float, CultureInfo.CurrentCulture, out var number)
                || decimal.TryParse(text.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out number))
                return JsonValue.Create(number);
            throw new InvalidDataException(T($"Voer een geldig getal in voor {FormLocale(item.Field.Label, item.Field.LabelNl)}.",
                $"Enter a valid number for {item.Field.Label}."));
        });
    }

    private static string ValueLabel(JsonNode value) => value.GetValueKind() switch
    {
        JsonValueKind.String => value.GetValue<string>(),
        JsonValueKind.Number => ModValueForm.NumberValue(value).ToString(CultureInfo.CurrentCulture),
        _ => value.ToJsonString()
    };

    private string FormLocale(string english, string? dutch) => T(dutch ?? english, english);

    private static bool IsValueFormError(Exception issue) =>
        issue is InvalidDataException or JsonException or ArgumentException or FormatException or OverflowException;

    private static DockPanel NewFormPanel() => new() { Margin = new Thickness(14) };

    private Window ValueFormWindow(Window owner, string title, DockPanel panel, double width, double height) => new()
    {
        Title = title, Owner = owner, Icon = Icon, WindowStartupLocation = WindowStartupLocation.CenterOwner,
        Width = Math.Min(width, SystemParameters.WorkArea.Width - 24), Height = Math.Min(height, SystemParameters.WorkArea.Height - 24),
        MinWidth = 390, MinHeight = 330, Background = (Brush)FindResource("Panel"), Foreground = Foreground,
        Content = panel, FontFamily = FontFamily, FontSize = FontSize
    };

    private FrameworkElement FormHeading(string title, string help)
    {
        var heading = new StackPanel { Margin = new Thickness(0, 0, 0, 12) };
        DockPanel.SetDock(heading, Dock.Top);
        heading.Children.Add(new TextBlock { Text = title, TextWrapping = TextWrapping.Wrap, FontWeight = FontWeights.SemiBold });
        heading.Children.Add(new TextBlock
        {
            Text = help, TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            Margin = new Thickness(0, 4, 0, 0)
        });
        return heading;
    }

    private DockPanel ValueFormFooter(DockPanel panel, string label, out Button apply, out TextBlock status)
    {
        var footer = new DockPanel { Margin = new Thickness(0, 12, 0, 0) };
        DockPanel.SetDock(footer, Dock.Bottom);
        panel.Children.Add(footer);
        apply = new Button { Content = label, IsDefault = true, Style = (Style)FindResource("Primary") };
        var cancel = new Button { Content = T("Sluiten", "Close"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        DockPanel.SetDock(apply, Dock.Right);
        DockPanel.SetDock(cancel, Dock.Right);
        footer.Children.Add(apply);
        footer.Children.Add(cancel);
        status = new TextBlock { TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        footer.Children.Add(status);
        return footer;
    }

    private void ReloadValueFormSource(string path)
    {
        InvalidateSourceDocument(path);
        if (current == "scripts" && sourcePath == path) UseText(path);
        if (current == "scripts") FilterRows();
        UpdateTree();
    }
}
