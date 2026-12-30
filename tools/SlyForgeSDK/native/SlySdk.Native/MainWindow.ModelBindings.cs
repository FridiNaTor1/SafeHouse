using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool CanGenerateModelBindings => IsGuestProject && project!.Entries.ContainsKey(ModelBindings.Main)
        && guestWorkspace != null && projectPath != null && guestCancellation == null;

    private void OpenModelBindings()
    {
        if (!CanGenerateModelBindings || project is not { } archive || guestWorkspace is not { } workspace) return;
        workspace.CheckDisk();
        var dialog = new ModelBindingsDialog(this, archive);
        dialog.Generate.Click += (_, _) =>
        {
            try
            {
                if (archive != project || workspace != guestWorkspace || !CanGenerateModelBindings)
                    throw new InvalidOperationException(T("Het project is gewijzigd.", "The current project changed."));
                SaveModelBindings(dialog.Result(), dialog.Include.IsChecked == true);
                dialog.DialogResult = true;
            }
            catch (Exception ex) { dialog.Error.Text = ex.Message; }
        };
        dialog.ShowDialog();
    }

    private void SaveModelBindings(ModelBindings bindings, bool addInclude)
    {
        if (!CanGenerateModelBindings || project == null || projectPath == null || documentSession == null)
            throw new InvalidOperationException(T("Open je C++-mod opnieuw.", "Reopen your C++ mod."));
        var snapshot = CaptureProject();
        bindings.Apply(snapshot, addInclude);
        var path = bindings.PathInProject;
        documentSession.Write(snapshot, "scripts", path);
        SaveDocument(projectPath, snapshot, ProjectSession.Read(snapshot), null);
        // Keep open documents and their undo history. Do not touch buffers until the checkout save succeeds.
        foreach (var key in new[] { path, ModelBindings.Main })
        {
            var bytes = snapshot.Entries[key];
            if (project.Entries.TryGetValue(key, out var previous) && previous.AsSpan().SequenceEqual(bytes)) continue;
            project.Entries[key] = bytes;
            if (!scriptDocuments.TryGetValue(key, out var state)) continue;
            var text = snapshot.ReadText(key);
            var buffer = state.Source;
            if (key == ModelBindings.Main && text.EndsWith(buffer.Text, StringComparison.Ordinal))
                buffer.Insert(0, text[..(text.Length - buffer.TextLength)]);
            else buffer.Replace(0, buffer.TextLength, text);
        }
        modified = false;
        ResetOverviewActivity();
        UpdateTree();
        RefreshProjectOverview();
        UpdateNativeSourceControls();
        OpenText(path);
        FilterRows();
        Log(T($"Modelheader opgeslagen als {path}. Typ {bindings.Scope}:: in je C++-code en druk op Ctrl+Spatie.",
            $"Saved {path}. Type {bindings.Scope}:: in C++ and press Ctrl+Space."));
    }

    private sealed class ModelBindingsDialog : Window
    {
        private sealed record Source(string Path, bool External)
        {
            internal string Key => External ? "external:" + Path.ToUpperInvariant() : "project:" + Path;
            public override string ToString() => System.IO.Path.GetFileName(Path) + "   ·   " + System.IO.Path.GetDirectoryName(Path);
        }

        private readonly ComboBox models = new() { Margin = new Thickness(0, 3, 0, 0) };
        private readonly TextBox alias = new() { MaxLength = 100, Margin = new Thickness(0, 3, 0, 4) };
        private readonly TextBlock counts = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 5, 0, 8) };
        private readonly TextBlock preview = new() { TextWrapping = TextWrapping.Wrap, FontFamily = new FontFamily("Consolas") };
        internal Border Surface { get; }
        internal Button Generate { get; } = new() { IsDefault = true, IsEnabled = false };
        internal CheckBox Include { get; } = new() { IsChecked = true, Margin = new Thickness(0, 12, 0, 8) };
        internal TextBlock Error { get; } = new() { Foreground = Brushes.Salmon, TextWrapping = TextWrapping.Wrap };
        private ModelBindings? parsed;
        private byte[]? data;
        private int request;

        internal ModelBindingsDialog(MainWindow owner, ProjectArchive archive)
        {
            string T(string nl, string en) => owner.T(nl, en);
            Owner = owner;
            Icon = owner.Icon;
            ShowInTaskbar = false;
            ShowActivated = owner.ShowActivated;
            Title = owner.ModelBindingsCaption.TrimEnd('…');
            FontFamily = owner.FontFamily;
            FontSize = owner.FontSize;
            Foreground = owner.Foreground;
            Background = (Brush)owner.FindResource("Panel");
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Width = 560;
            MinWidth = 440;
            MaxHeight = Math.Max(340, SystemParameters.WorkArea.Height - 70);
            SizeToContent = SizeToContent.Height;
            var body = new StackPanel { Margin = new Thickness(16) };
            Surface = new Border { Background = Background, Child = new ScrollViewer
            {
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled, Content = body
            } };
            Content = Surface;
            var label = T("Model in je project of op schijf", "Model in your project or on disk");
            AutomationProperties.SetName(models, label);
            body.Children.Add(new TextBlock { Text = label });
            var row = new DockPanel();
            var browse = new Button { Content = T("GLB kiezen…", "Browse GLB…"), Margin = new Thickness(6, 3, 0, 0) };
            DockPanel.SetDock(browse, Dock.Right);
            row.Children.Add(browse);
            row.Children.Add(models);
            body.Children.Add(row);
            body.Children.Add(counts);
            var nameLabel = T("Naam voor de header en C++-namespace", "Header and C++ namespace name");
            AutomationProperties.SetName(alias, nameLabel);
            body.Children.Add(new TextBlock { Text = nameLabel, TextWrapping = TextWrapping.Wrap });
            body.Children.Add(alias);
            body.Children.Add(preview);
            Include.Content = new TextBlock { Text = T("Voeg de #include toe aan src/main.cpp", "Add the #include to src/main.cpp"), TextWrapping = TextWrapping.Wrap };
            body.Children.Add(Include);
            body.Children.Add(new TextBlock
            {
                Foreground = (Brush)owner.FindResource("Muted"), TextWrapping = TextWrapping.Wrap,
                Text = T("De header bevat modelgegevens voor C++. Het GLB-bestand wordt niet geïmporteerd. Genereer de header opnieuw na modelwijzigingen. Bewerk je eigen code in een ander bestand.",
                    "The header exposes model data to C++. The GLB stays where it is. Regenerate after model changes. Keep your own code in a separate file.")
            });
            body.Children.Add(Error);
            var actions = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 10, 0, 0) };
            actions.Children.Add(new Button { IsCancel = true, Content = T("Annuleren", "Cancel"), Margin = new Thickness(0, 0, 6, 0) });
            Generate.Content = T("Project opslaan en genereren", "Save project and generate");
            Generate.Style = (Style)owner.FindResource("Primary");
            actions.Children.Add(Generate);
            body.Children.Add(actions);

            foreach (var path in archive.Entries.Keys.Where(p => p.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)).Order(StringComparer.Ordinal))
                models.Items.Add(new Source(path, false));
            browse.Click += (_, _) =>
            {
                var picker = new OpenFileDialog { Filter = "Binary glTF|*.glb", CheckFileExists = true, Title = T("Kies een model", "Choose a model") };
                if (picker.ShowDialog(this) == true) SelectExternal(picker.FileName);
            };
            alias.TextChanged += (_, _) =>
            {
                Error.Text = "";
                Generate.IsEnabled = parsed != null && !string.IsNullOrWhiteSpace(alias.Text);
                var scope = ModelBindings.ScopeName(alias.Text);
                preview.Text = Generate.IsEnabled ? $"include/{scope}.hpp\n{scope}::{parsed!.Example}.model_pivot" : "";
            };
            models.SelectionChanged += async (_, _) =>
            {
                int version = ++request;
                Generate.IsEnabled = false;
                alias.IsEnabled = false;
                parsed = null;
                data = null;
                preview.Text = Error.Text = alias.Text = "";
                if (models.SelectedItem is not Source source) return;
                models.ToolTip = source.Path;
                counts.Text = T("Model lezen…", "Reading model…");
                var name = Path.GetFileNameWithoutExtension(source.Path);
                try
                {
                    var embedded = source.External ? null : archive.Entries[source.Path];
                    var result = await Task.Run(() =>
                    {
                        var bytes = embedded ?? ModelBindings.ReadGlb(source.Path);
                        return (bytes, bindings: ModelBindings.Generate(bytes, source.Key, name));
                    });
                    if (version != request) return;
                    data = result.bytes;
                    parsed = result.bindings;
                    counts.Text = T($"Knopen {parsed.Nodes}   ·   Gewrichten {parsed.Joints}   ·   Bevestigingspunten {parsed.Attachments}   ·   Animaties {parsed.Clips}",
                        $"Nodes {parsed.Nodes}   ·   Joints {parsed.Joints}   ·   Attachments {parsed.Attachments}   ·   Clips {parsed.Clips}");
                    alias.IsEnabled = true;
                    alias.Text = name;
                }
                catch (Exception ex)
                {
                    if (version != request) return;
                    counts.Text = "";
                    Error.Text = ex.Message;
                }
            };
            Closed += (_, _) => ++request;
            if (models.Items.Count > 0) models.SelectedIndex = 0;
            else counts.Text = T("Kies een GLB-bestand om te beginnen.", "Choose a GLB file to begin.");
        }

        internal void SelectExternal(string path)
        {
            var value = new Source(Path.GetFullPath(path), true);
            if (!models.Items.Contains(value)) models.Items.Add(value);
            models.SelectedIndex = -1;
            models.SelectedItem = value;
        }

        internal ModelBindings Result()
        {
            if (models.SelectedItem is not Source source || parsed == null || data == null || !Generate.IsEnabled)
                throw new InvalidOperationException("Choose a GLB first.");
            return ModelBindings.ScopeName(alias.Text) == parsed.Scope ? parsed : ModelBindings.Generate(data, source.Key, alias.Text);
        }
    }
}
