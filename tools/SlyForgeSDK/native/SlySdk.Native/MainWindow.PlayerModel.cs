using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasPlayerModelEdit => SafeHousePlayerModelMod.HasEdits(project);

    private void OpenPlayerModel(BrowserItem? selected = null, bool fixedPose = false)
    {
        Try(() =>
        {
            if (project is null)
                StartProject(T("Speelbaar model", "Playable model"), Environment.UserName, demo: false, includeSourceExamples: false);
            if (project is { } archive) ShowPlayerModel(archive, selected, fixedPose);
        });
    }

    private void ShowPlayerModel(ProjectArchive archive, BrowserItem? selected, bool fixedPose)
    {
        var saved = SafeHousePlayerModelMod.Read(archive);
        var pendingAsset = saved?.Asset;
        var pendingModel = saved is null ? null : archive.Entries[saved.Asset];
        var panel = new StackPanel { Margin = new Thickness(16) };
        var dialog = new Window
        {
            Title = T("Speelbaar model · Sly", "Playable model · Sly"), Owner = this, Icon = Icon,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(590, SystemParameters.WorkArea.Width - 24), SizeToContent = SizeToContent.Height,
            MaxHeight = SystemParameters.WorkArea.Height - 24, MinWidth = 350,
            Foreground = Foreground, Background = (Brush)FindResource("Panel"),
            FontFamily = FontFamily, FontSize = FontSize,
            Content = new ScrollViewer { Content = panel, VerticalScrollBarVisibility = ScrollBarVisibility.Auto }
        };
        panel.Children.Add(new TextBlock
        {
            Text = ShortcutTip("Koppel het model aan F5 en de geëxporteerde mod. De besturing blijft die van Sly.",
                "Use this model in F5 and the exported mod. You keep Sly’s controls."),
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 10)
        });
        var pose = new CheckBox
        {
            IsChecked = fixedPose || saved?.AuthoredPose == true,
            Content = T("Vaste GLB-pose", "Fixed GLB pose"), Margin = new Thickness(0, 0, 0, 4)
        };
        panel.Children.Add(pose);
        panel.Children.Add(new TextBlock
        {
            Text = T("Aan bewaart de bewerkte botposities zonder animatie. Uit gebruikt Sly’s animaties en vereist zijn originele botindeling.",
                "Enable to keep edited joint positions without animation. Disable to use Sly’s animations with a matching Sly rig."),
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 10)
        });
        var label = T("Naam van de variant", "Variant name");
        panel.Children.Add(new TextBlock { Text = label });
        var name = new TextBox { Text = saved?.Name ?? "", Margin = new Thickness(0, 3, 0, 10), MaxLength = 96 };
        AutomationProperties.SetName(name, label);
        panel.Children.Add(name);
        var choose = new Button
        {
            Content = T("Kies een GLB…", "Choose a GLB…"),
            HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 0, 0, 6)
        };
        panel.Children.Add(choose);
        var assetLabel = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted") };
        panel.Children.Add(assetLabel);
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 4, 0, 0) };
        panel.Children.Add(error);
        var actions = new DockPanel { LastChildFill = false, Margin = new Thickness(0, 12, 0, 0) };
        panel.Children.Add(actions);
        var apply = new Button { Content = T("Pas toe in project", "Apply to project"), IsDefault = true, Style = (Style)FindResource("Primary") };
        DockPanel.SetDock(apply, Dock.Right);
        actions.Children.Add(apply);
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        DockPanel.SetDock(cancel, Dock.Right);
        actions.Children.Add(cancel);
        var remove = new Button { Content = T("Gebruik origineel", "Use original"), IsEnabled = saved is not null };
        actions.Children.Add(remove);
        bool removed = false;
        remove.Click += (_, _) => { removed = true; dialog.DialogResult = true; };
        apply.Click += (_, _) =>
        {
            try
            {
                SafeHousePlayerModelMod.ValidateModel(pendingModel!, pose.IsChecked == true);
                dialog.DialogResult = true;
            }
            catch (Exception issue) { error.Text = issue.Message; }
        };
        name.TextChanged += (_, _) => Refresh();
        choose.Click += (_, _) =>
        {
            var picker = new OpenFileDialog { Filter = "Binary glTF|*.glb" };
            if (picker.ShowDialog(dialog) != true) return;
            try
            {
                if (new FileInfo(picker.FileName).Length > SafeHousePlayerModelMod.MaximumModelSize)
                    throw new InvalidDataException(T("Het model mag maximaal 32 MiB groot zijn.", "The model may be at most 32 MiB."));
                var filename = Path.GetFileNameWithoutExtension(picker.FileName);
                Assign(filename, NextModelAsset(filename), File.ReadAllBytes(picker.FileName));
            }
            catch (Exception issue) { error.Text = issue.Message; }
        };
        if (selected is not null)
        {
            var snapshot = fixedPose && rigAnimationClip is not null;
            var path = snapshot ? NextModelAsset(selected.Label + "-pose")
                : selected.FromProject ? selected.Value : NextModelAsset(selected.Label);
            var model = ReadPortableModel(selected);
            Assign(selected.Label, path, snapshot ? CurrentPoseModel(model) : model);
        }
        Refresh();
        if (dialog.ShowDialog() != true) return;
        if (removed)
        {
            if (!SafeHousePlayerModelMod.Remove(archive)) return;
            Log(T("Origineel speelbaar model hersteld.", "Original playable model restored."));
        }
        else
        {
            var id = saved?.Id ?? $"sly-{Guid.NewGuid():N}";
            var definition = new SafeHousePlayerModelMod.Definition(id, name.Text.Trim(), pendingAsset!, AuthoredPose: pose.IsChecked == true);
            SafeHousePlayerModelMod.Save(archive, definition, pendingModel!);
            Log(T($"Speelbaar model gekoppeld · {definition.Name}", $"Playable model linked · {definition.Name}"));
        }
        modified = true;
        UpdatePlaytestControls();
        RefreshProjectOverview();
        if (current == "assets") RefreshBrowser();

        void Assign(string modelName, string asset, byte[] model)
        {
            SafeHousePlayerModelMod.ValidateModel(model, authoredPose: true);
            pendingAsset = asset;
            pendingModel = model;
            error.Text = "";
            if (fixedPose || string.IsNullOrWhiteSpace(name.Text)) name.Text = modelName;
            Refresh();
        }

        void Refresh()
        {
            assetLabel.Text = pendingAsset is null ? T("Kies een model om aan Sly te koppelen.", "Choose a model to link to Sly.")
                : Path.GetFileName(pendingAsset);
            apply.IsEnabled = pendingModel is not null && !string.IsNullOrWhiteSpace(name.Text)
                && System.Text.Encoding.UTF8.GetByteCount(name.Text.Trim()) <= 96;
        }
    }
}
