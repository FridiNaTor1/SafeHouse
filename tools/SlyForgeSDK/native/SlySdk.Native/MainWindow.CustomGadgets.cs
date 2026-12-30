using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool editingGadgetSettings;
    private sealed record GadgetDraft(string[] Fields, bool? ShowFuelPercent, bool? ShowHeatMeter,
        IReadOnlyDictionary<string, SafeHouseGadgetDefinitions.LocalizedText>? Localized,
        string? StartSoundFile, string? StopSoundFile, string? OverheatSoundFile,
        SafeHouseGadgetModels.Attachment? Attachment);

    private bool HasCustomGadgetEdits => SafeHouseGadgetDefinitions.HasEdits(project);

    private static SafeHouseGadgetDefinitions.Definition NewJetpack() =>
        new("Jetpack", "Hold the assigned gadget button to fly.");

    private void OpenCustomGadgets(string? id = null, bool openJson = false)
    {
        if (editingGadgetSettings) return;
        if (project is null)
            StartProject(T("Jetpackmod", "Jetpack mod"), Environment.UserName, demo: false, includeSourceExamples: false);
        if (project is not { } archive) return;
        editingGadgetSettings = true;
        try { ShowCustomGadgets(archive, id, openJson); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally { editingGadgetSettings = false; }
    }

    private void ShowCustomGadgets(ProjectArchive archive, string? initialId = null, bool openJson = false)
    {
        var drafts = SafeHouseGadgetDefinitions.Read(archive).ToDictionary(
            item => item.Key, item => GadgetDraftFrom(item.Value), StringComparer.Ordinal);
        var draftAssets = archive.Entries.Where(item => SafeHouseGadgetDefinitions.IsOwnedAsset(item.Key))
            .ToDictionary(item => item.Key, item => item.Value, StringComparer.Ordinal);
        var root = new DockPanel { Margin = new Thickness(16), LastChildFill = true };
        var dialog = new Window
        {
            Title = T("Eigen gadgets", "Custom gadgets"), Owner = this, Icon = Icon,
            WindowStyle = WindowStyle.ToolWindow, ShowInTaskbar = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(650, SystemParameters.WorkArea.Width - 24),
            Height = Math.Min(738, SystemParameters.WorkArea.Height - 24),
            MinWidth = 390, MinHeight = 340, Background = (Brush)FindResource("Panel"),
            Foreground = Foreground, Content = root, FontFamily = FontFamily, FontSize = FontSize
        };
        var actions = new DockPanel { Margin = new Thickness(0, 10, 0, 0) };
        DockPanel.SetDock(actions, Dock.Bottom);
        root.Children.Add(actions);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal };
        DockPanel.SetDock(buttons, Dock.Right);
        actions.Children.Add(buttons);
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        cancel.Click += (_, _) => dialog.DialogResult = false;
        var save = new Button { Content = T("Pas toe in project", "Apply to project"), IsDefault = true, Style = (Style)FindResource("Primary") };
        buttons.Children.Add(cancel);
        buttons.Children.Add(save);
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) };
        actions.Children.Add(status);

        var tools = new DockPanel { Margin = new Thickness(0, 0, 0, 10) };
        DockPanel.SetDock(tools, Dock.Top);
        root.Children.Add(tools);
        var add = new Button { Content = T("+ Jetpack", "+ Jetpack"), Margin = new Thickness(6, 0, 0, 0) };
        var remove = new Button { Content = T("Verwijder", "Remove"), Margin = new Thickness(6, 0, 0, 0) };
        DockPanel.SetDock(remove, Dock.Right);
        DockPanel.SetDock(add, Dock.Right);
        tools.Children.Add(remove);
        tools.Children.Add(add);
        var selector = new ComboBox { MaxDropDownHeight = 260 };
        AutomationProperties.SetName(selector, T("Kies een gadget", "Select a gadget"));
        tools.Children.Add(selector);

        var scroll = new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        root.Children.Add(scroll);
        var form = new Grid { Margin = new Thickness(0, 0, 6, 0) };
        form.ColumnDefinitions.Add(new ColumnDefinition());
        form.ColumnDefinitions.Add(new ColumnDefinition());
        scroll.Content = form;

        var fields = new[]
        {
            Field(T("Naam in gadgetmenu", "Name in gadget menu"), 0, wide: true),
            Field(T("Beschrijving", "Description"), 1, wide: true),
            Field(T("Brandstofcapaciteit", "Fuel capacity"), 2, 0),
            Field(T("Verbruik per seconde", "Fuel use per second"), 2, 1),
            Field(T("Brandstofherstel per seconde", "Fuel recovery per second"), 3, 0),
            Field(T("Hitte per seconde", "Heat per second"), 3, 1),
            Field(T("Afkoeling per seconde", "Heat recovery per second"), 4, 0),
            Field(T("Stijgversnelling", "Lift acceleration"), 4, 1),
            Field(T("Maximale stijgsnelheid", "Maximum rise speed"), 5, 0),
            Field(T("Start · sample-ID uit de game", "Start · game sample ID"), 6, 0),
            Field(T("Stop · sample-ID uit de game", "Stop · game sample ID"), 6, 1),
            Field(T("Oververhit · sample-ID uit de game", "Overheat · game sample ID"), 7, 0)
        };
        foreach (var field in fields.Skip(9))
            field.ToolTip = T("Optioneel · 0–65535 uit de geluidsbank van het level. Een gekoppelde WAV krijgt voorrang.",
                "Optional · 0–65535 from the level’s sound bank. An attached WAV takes priority.");
        var help = new TextBlock
        {
            Text = T("Druk op Select, kies je jetpack en wijs L1, L2 of R2 toe. Sluit het menu met Driehoek. Houd de toegewezen knop ingedrukt om te stijgen.",
                "Press Select, choose your jetpack and assign L1, L2 or R2. Close the menu with Triangle. Hold the assigned button to fly."),
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"), Margin = new Thickness(0, 4, 0, 0)
        };
        form.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        Grid.SetRow(help, 8);
        Grid.SetColumnSpan(help, 2);
        form.Children.Add(help);
        root.Children.Insert(root.Children.IndexOf(scroll), BuildGadgetPresentation(out var fuelPercent, out var heatMeter, out var editJson));
        var attachmentTools = new DockPanel { Margin = new Thickness(0, 0, 0, 8) };
        DockPanel.SetDock(attachmentTools, Dock.Top);
        root.Children.Insert(root.Children.IndexOf(scroll), attachmentTools);
        var editAttachment = new Button
        {
            Name = "EditGadgetAttachment", Content = T("Modelkoppeling…", "Model attachment…"),
            Margin = new Thickness(0, 0, 8, 0),
            ToolTip = T("Kies een GLB en stel in waar het model aan Sly vastzit.", "Choose a GLB and set where it attaches to Sly.")
        };
        attachmentTools.Children.Add(editAttachment);
        var attachmentLabel = new TextBlock { TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center,
            Foreground = (Brush)FindResource("Muted") };
        attachmentTools.Children.Add(attachmentLabel);

        string? selected = null;
        bool changingSelection = false;
        var validated = new Dictionary<string, SafeHouseGadgetDefinitions.Definition>(StringComparer.Ordinal);
        var soundRows = new List<(string Event, TextBlock Label, Button Clear)>();
        for (var index = 0; index < SafeHouseGadgetSoundFiles.Events.Length; index++)
            soundRows.Add(WaveSlot((StackPanel)fields[9 + index].Parent, SafeHouseGadgetSoundFiles.Events[index]));
        selector.SelectionChanged += (_, _) =>
        {
            if (changingSelection) return;
            SelectDraft(selector.SelectedItem as string);
        };
        foreach (var field in fields)
        {
            field.TextChanged += (_, _) =>
            {
                if (changingSelection || selected is null) return;
                drafts[selected] = drafts[selected] with { Fields = fields.Select(input => input.Text).ToArray() };
                ValidateDrafts();
            };
        }
        fuelPercent.Click += (_, _) => SaveMeterControls();
        heatMeter.Click += (_, _) => SaveMeterControls();
        editJson.Click += (_, _) =>
        {
            if (selected is not { } id || !validated.TryGetValue(id, out var definition)) return;
            if (ShowGadgetJson(dialog, definition, SafeHouseGadgetDefinitions.ProjectPath(id)) is not { } edited) return;
            if (!HasDraftAssets(id, edited, out var issue))
            {
                status.Text = issue;
                return;
            }
            drafts[id] = GadgetDraftFrom(edited);
            SelectDraft(id);
        };
        editAttachment.Click += (_, _) =>
        {
            if (selected is not { } id) return;
            var item = drafts[id];
            var path = SafeHouseGadgetModels.ProjectPath(id);
            draftAssets.TryGetValue(path, out var model);
            if (ShowGadgetAttachment(dialog, id, item.Attachment, item.Attachment is null ? null : model) is not { } edit) return;
            if (edit.Bytes is { } bytes) draftAssets[path] = bytes;
            else draftAssets.Remove(path);
            drafts[id] = item with { Attachment = edit.Attachment };
            RefreshAttachmentLabel();
            ValidateDrafts();
        };
        add.Click += (_, _) =>
        {
            var suggested = "jetpack";
            for (var suffix = 2; drafts.ContainsKey(suggested); suffix++) suggested = $"jetpack-{suffix}";
            if (PromptJetpackId(dialog, suggested, drafts.Keys) is not { } id) return;
            drafts.Add(id, GadgetDraftFrom(NewJetpack() with { Name = $"Jetpack {drafts.Count + 1}" }));
            RefreshList(id);
            fields[0].Focus();
            fields[0].SelectAll();
        };
        remove.Click += (_, _) =>
        {
            if (selected is null) return;
            drafts.Remove(selected);
            RefreshList(drafts.Keys.FirstOrDefault());
        };
        save.Click += (_, _) => dialog.DialogResult = true;
        RefreshList(initialId is not null && drafts.ContainsKey(initialId) ? initialId : drafts.Keys.FirstOrDefault());
        if (openJson)
            dialog.Loaded += (_, _) => dialog.Dispatcher.BeginInvoke(DispatcherPriority.Background,
                new Action(() => editJson.RaiseEvent(new RoutedEventArgs(Button.ClickEvent))));
        if (dialog.ShowDialog() != true || !SafeHouseGadgetDefinitions.Save(archive, validated, draftAssets)) return;
        modified = true;
        UpdatePlaytestControls();
        RefreshProjectOverview();
        RefreshGadgetSourceDocuments();
        UpdateTree();
        Log(T($"Gadgets bijgewerkt · {validated.Count}", $"Gadgets updated · {validated.Count}"));

        TextBox Field(string label, int row, int column = 0, bool wide = false)
        {
            while (form.RowDefinitions.Count <= row) form.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var cell = new StackPanel { Margin = new Thickness(column == 0 ? 0 : 6, 0, wide || column == 1 ? 0 : 6, 7) };
            Grid.SetRow(cell, row);
            Grid.SetColumn(cell, column);
            if (wide) Grid.SetColumnSpan(cell, 2);
            form.Children.Add(cell);
            var input = new TextBox { Margin = new Thickness(0, 2, 0, 0) };
            AutomationProperties.SetName(input, label);
            cell.Children.Add(new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap });
            cell.Children.Add(input);
            return input;
        }

        void SelectDraft(string? id)
        {
            selected = id;
            changingSelection = true;
            var values = id is null ? null : drafts[id];
            for (var index = 0; index < fields.Length; index++) fields[index].Text = values?.Fields[index] ?? "";
            fuelPercent.IsChecked = values?.ShowFuelPercent ?? true;
            heatMeter.IsChecked = values?.ShowHeatMeter ?? true;
            fuelPercent.IsEnabled = heatMeter.IsEnabled = values is not null;
            form.IsEnabled = values is not null;
            remove.IsEnabled = values is not null;
            changingSelection = false;
            RefreshWaveSlots();
            RefreshAttachmentLabel();
            ValidateDrafts();
        }

        void RefreshList(string? id)
        {
            changingSelection = true;
            selector.ItemsSource = drafts.Keys.ToArray();
            selector.SelectedItem = id;
            changingSelection = false;
            SelectDraft(id);
        }

        void SaveMeterControls()
        {
            if (changingSelection || selected is not { } id) return;
            drafts[id] = drafts[id] with
            {
                ShowFuelPercent = fuelPercent.IsChecked == false ? false : null,
                ShowHeatMeter = heatMeter.IsChecked == false ? false : null
            };
            ValidateDrafts();
        }

        void ValidateDrafts()
        {
            validated.Clear();
            save.IsEnabled = false;
            editJson.IsEnabled = false;
            foreach (var (id, item) in drafts)
            {
                var values = item.Fields;
                try
                {
                    var draft = new SafeHouseGadgetDefinitions.Definition(values[0].Trim(), values[1].Trim(),
                        Number(2), Number(3), Number(4), Number(5), Number(6), Number(7), Number(8),
                        Sound(9), Sound(10), Sound(11))
                    {
                        ShowFuelPercent = item.ShowFuelPercent,
                        ShowHeatMeter = item.ShowHeatMeter,
                        Localized = item.Localized,
                        StartSoundFile = item.StartSoundFile,
                        StopSoundFile = item.StopSoundFile,
                        OverheatSoundFile = item.OverheatSoundFile,
                        Attachment = item.Attachment
                    };
                    SafeHouseGadgetDefinitions.Validate(draft);
                    if (!HasDraftAssets(id, draft, out var issue)) throw new InvalidDataException(issue);
                    validated.Add(id, draft);
                }
                catch (InvalidDataException issue)
                {
                    status.Text = $"{id} · {issue.Message}";
                    return;
                }

                double Number(int index)
                {
                    const NumberStyles style = NumberStyles.Float;
                    if (double.TryParse(values[index], style, CultureInfo.CurrentCulture, out var number)
                        || double.TryParse(values[index], style, CultureInfo.InvariantCulture, out number)) return number;
                    throw InvalidField(index);
                }

                int? Sound(int index)
                {
                    if (string.IsNullOrWhiteSpace(values[index])) return null;
                    if (int.TryParse(values[index], NumberStyles.Integer, CultureInfo.InvariantCulture, out var number))
                        return number;
                    throw InvalidField(index);
                }
            }
            status.Text = validated.Count == 1 ? "1 gadget" : $"{validated.Count} gadgets";
            save.IsEnabled = true;
            editJson.IsEnabled = selected is not null;
        }

        InvalidDataException InvalidField(int index) => new(T(
            $"Vul een geldig getal in bij ‘{AutomationProperties.GetName(fields[index])}’.",
            $"Enter a valid number for ‘{AutomationProperties.GetName(fields[index])}’."));

        bool HasDraftAssets(string id, SafeHouseGadgetDefinitions.Definition definition, out string error)
        {
            foreach (var soundEvent in SafeHouseGadgetSoundFiles.Events)
            {
                var name = SafeHouseGadgetSoundFiles.GetFile(definition, soundEvent);
                if (name is null) continue;
                if (name == SafeHouseGadgetSoundFiles.FileName(id, soundEvent)
                    && draftAssets.ContainsKey(SafeHouseGadgetSoundFiles.ProjectPath(id, soundEvent))) continue;
                error = T($"Koppel een geldig WAV-bestand via de geluidkiezer voor ‘{id}’.", $"Attach a valid WAV with the sound picker for ‘{id}’.");
                return false;
            }
            if (definition.Attachment is { } attachment
                && (attachment.File != SafeHouseGadgetModels.FileName(id) || !draftAssets.ContainsKey(SafeHouseGadgetModels.ProjectPath(id))))
            {
                error = T($"Koppel een geldige GLB via Modelkoppeling voor ‘{id}’.", $"Attach a valid GLB in Model attachment for ‘{id}’.");
                return false;
            }
            error = "";
            return true;
        }

        void RefreshAttachmentLabel()
        {
            editAttachment.IsEnabled = selected is not null;
            var attachment = selected is null ? null : drafts[selected].Attachment;
            attachmentLabel.Text = attachment is null
                ? T("Geen model gekoppeld", "No model attached")
                : T($"{attachment.File} · bot {attachment.Joint}", $"{attachment.File} · joint {attachment.Joint}");
            attachmentLabel.ToolTip = attachmentLabel.Text;
        }

        void RefreshWaveSlots()
        {
            var item = selected is null ? null : drafts[selected];
            foreach (var (soundEvent, label, clear) in soundRows)
            {
                var name = soundEvent switch { "start" => item?.StartSoundFile, "stop" => item?.StopSoundFile, _ => item?.OverheatSoundFile };
                label.Text = name ?? T("Sleep een WAV hier", "Drop a WAV here");
                label.ToolTip = name ?? T("16-bit PCM · mono/stereo · 8–48 kHz · max. 10 s", "16-bit PCM · mono/stereo · 8–48 kHz · up to 10 s");
                clear.IsEnabled = name is not null;
            }
        }

        (string Event, TextBlock Label, Button Clear) WaveSlot(StackPanel parent, string soundEvent)
        {
            var host = new DockPanel { Margin = new Thickness(0, 3, 0, 0), Background = (Brush)FindResource("Input"), AllowDrop = true };
            parent.Children.Add(host);
            var pick = new Button { Content = T("WAV kiezen…", "Choose WAV…") };
            DockPanel.SetDock(pick, Dock.Right);
            host.Children.Add(pick);
            var clear = new Button { Content = "×", Margin = new Thickness(3, 0, 3, 0), ToolTip = T("WAV verwijderen", "Remove WAV") };
            AutomationProperties.SetName(clear, T("WAV verwijderen", "Remove WAV"));
            DockPanel.SetDock(clear, Dock.Right);
            host.Children.Add(clear);
            var label = new TextBlock { TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(5, 0, 0, 0) };
            host.Children.Add(label);
            pick.Click += (_, _) =>
            {
                var picker = new OpenFileDialog { Filter = "PCM WAV|*.wav" };
                if (picker.ShowDialog(dialog) == true) Attach(picker.FileName);
            };
            host.DragOver += (_, e) =>
            {
                e.Effects = e.Data.GetData(DataFormats.FileDrop) is string[] { Length: 1 } paths
                    && Path.GetExtension(paths[0]).Equals(".wav", StringComparison.OrdinalIgnoreCase) ? DragDropEffects.Copy : DragDropEffects.None;
                e.Handled = true;
            };
            host.Drop += (_, e) =>
            {
                e.Handled = true;
                if (e.Data.GetData(DataFormats.FileDrop) is string[] { Length: 1 } paths) Attach(paths[0]);
            };
            clear.Click += (_, _) =>
            {
                if (selected is not { } id) return;
                SetAttachment(id, null);
            };
            return (soundEvent, label, clear);

            void Attach(string path)
            {
                if (selected is not { } id) return;
                try
                {
                    if (!Path.GetExtension(path).Equals(".wav", StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException(T("Kies een WAV-bestand.", "Choose a WAV file."));
                    var target = SafeHouseGadgetSoundFiles.ProjectPath(id, soundEvent);
                    draftAssets[target] = SafeHouseGadgetSoundFiles.Import(path);
                    SetAttachment(id, SafeHouseGadgetSoundFiles.FileName(id, soundEvent));
                }
                catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException)
                {
                    status.Text = issue.Message;
                }
            }

            void SetAttachment(string id, string? file)
            {
                var item = drafts[id];
                drafts[id] = soundEvent switch
                {
                    "start" => item with { StartSoundFile = file },
                    "stop" => item with { StopSoundFile = file },
                    _ => item with { OverheatSoundFile = file }
                };
                RefreshWaveSlots();
                ValidateDrafts();
            }
        }
    }

    private static GadgetDraft GadgetDraftFrom(SafeHouseGadgetDefinitions.Definition gadget) => new(
    [
        gadget.Name, gadget.Description,
        gadget.FuelCapacity.ToString(CultureInfo.InvariantCulture),
        gadget.FuelPerSecond.ToString(CultureInfo.InvariantCulture),
        gadget.FuelRecoveryPerSecond.ToString(CultureInfo.InvariantCulture),
        gadget.HeatPerSecond.ToString(CultureInfo.InvariantCulture),
        gadget.HeatRecoveryPerSecond.ToString(CultureInfo.InvariantCulture),
        gadget.LiftAcceleration.ToString(CultureInfo.InvariantCulture),
        gadget.MaxRiseSpeed.ToString(CultureInfo.InvariantCulture),
        gadget.StartSound?.ToString(CultureInfo.InvariantCulture) ?? "",
        gadget.StopSound?.ToString(CultureInfo.InvariantCulture) ?? "",
        gadget.OverheatSound?.ToString(CultureInfo.InvariantCulture) ?? ""
    ], gadget.ShowFuelPercent, gadget.ShowHeatMeter, gadget.Localized,
        gadget.StartSoundFile, gadget.StopSoundFile, gadget.OverheatSoundFile, gadget.Attachment);
}
