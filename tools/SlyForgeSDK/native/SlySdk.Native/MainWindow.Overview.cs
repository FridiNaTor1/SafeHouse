using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool? lastValidationPassed;
    private string? lastPackageExport;

    private void SetOverviewLayout(bool show)
    {
        OverviewPane.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        var editor = show ? Visibility.Collapsed : Visibility.Visible;
        BrowserDock.Visibility = BrowserSplit.Visibility = PreviewDock.Visibility = InspectorSplit.Visibility = InspectorDock.Visibility = editor;
    }

    private void SelectWorkspaceInTree(string page)
    {
        if (ProjectTree.Items.Count == 0 || ProjectTree.Items[0] is not TreeViewItem root) return;
        var tag = page switch
        {
            "scripts" when sourcePath is not null => ScriptFileAction + sourcePath,
            "docs" when helpChapter == "API" => "help-api",
            "assets" when BrowsingOriginalCharacters => "characters",
            "worlds" when activeWorld is not null => LiveWorldVisible ? "world-live" : showingWorldMap ? "world-map" : "world-objects",
            "worlds" => "browse-worlds",
            _ => page
        };
        var match = FindEntry(root);
        if (match is null || match.IsSelected) return;
        updatingProjectTree = true;
        try { match.IsSelected = true; }
        finally { updatingProjectTree = false; }

        TreeViewItem? FindEntry(TreeViewItem node)
        {
            if (node.Tag as string == tag) return node;
            foreach (var child in node.Items.OfType<TreeViewItem>())
                if (FindEntry(child) is { } entry) return entry;
            return null;
        }
    }

    private void ResetOverviewActivity()
    {
        lastValidationPassed = null;
        lastPackageExport = null;
    }

    private void RecordPackageExport(string path, ProjectArchive? source = null)
    {
        if (source is not null && !ReferenceEquals(source, project)) return;
        lastPackageExport = path;
        RefreshProjectOverview();
    }

    private void UpdateOverviewLanguage()
    {
        var title = T("Projectoverzicht", "Project Overview");
        ProjectOverviewMenu.Header = title;
        ProjectOverviewButton.ToolTip = title;
        AutomationProperties.SetName(ProjectOverviewButton, title);
        RefreshProjectOverview();
    }

    private void RefreshProjectOverview()
    {
        if (current != "overview") return;
        ProjectOverviewInfo? info = null;
        if (project is { } archive)
        {
            var target = archive.Game == "sly3" ? "Sly 3 · SafeHouse" : archive.Game;
            var regions = string.Join(" / ", archive.Regions.Select(region => region == "Europe" ? "PAL" : region));
            var nativeEdits = installedGames.Sum(game => SafeHouseNativeWorldProject.Count(archive, game));
            info = new ProjectOverviewInfo(
                archive.Name, projectPath,
                archive.Author, archive.Version, archive.Description, target, regions, scene.Count,
                CountProjectAssets(archive, ".glb"), CountProjectAssets(archive, ".png"),
                archive.Entries.Keys.Count(IsProjectScriptFile),
                worldEdits.Count + nativeEdits, lastValidationPassed, lastPackageExport,
                HasLuaMod || HasSpliceEdits || worldEdits.Count > 0 || nativeEdits > 0 || textureMappings.Count > 0,
                SafeHouseModCover.TryPreview(archive), ModKinds().FirstOrDefault(kind => kind.Id == archive.Category)?.Label ?? archive.Category);
        }
        OverviewPane.ShowProject(info, settings.Language == "en");
    }

    private static int CountProjectAssets(ProjectArchive archive, string extension) =>
        archive.Entries.Keys.Count(path => path.StartsWith("assets/", StringComparison.OrdinalIgnoreCase)
            && path.EndsWith(extension, StringComparison.OrdinalIgnoreCase)
            && !path.StartsWith("assets/project/", StringComparison.OrdinalIgnoreCase));

    private void EditProjectMetadata()
    {
        if (project is not { } archive) return;
        var fields = new StackPanel { Margin = new Thickness(16) };
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = T("Projectgegevens", "Project details"),
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            ResizeMode = ResizeMode.NoResize, SizeToContent = SizeToContent.Height, Width = 440,
            Background = (Brush)FindResource("Panel"), Foreground = (Brush)FindResource("Text"),
            FontFamily = FontFamily, FontSize = FontSize, Content = fields
        };
        var name = Field(T("Naam", "Name"), archive.Name);
        var author = Field(T("Auteur", "Author"), archive.Author);
        var version = Field(T("Versie", "Version"), archive.Version);
        fields.Children.Add(new TextBlock { Text = T("Modtype", "Mod type") });
        var category = ModKindPicker(archive.Category);
        fields.Children.Add(category);
        var description = Field(T("Beschrijving", "Description"), archive.Description);
        description.AcceptsReturn = true;
        description.TextWrapping = TextWrapping.Wrap;
        description.Height = 64;

        ProjectArchive.CoverChange? coverChange = null;
        var coverLabel = T("Omslagfoto", "Cover image");
        var cover = new Image { Stretch = Stretch.Uniform, Margin = new Thickness(3) };
        AutomationProperties.SetName(cover, coverLabel);
        var placeholder = new TextBlock
        {
            Foreground = (Brush)FindResource("Muted"), TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(4)
        };
        var images = new Grid();
        images.Children.Add(placeholder);
        images.Children.Add(cover);
        var frame = new Border
        {
            Style = (Style)FindResource("Dock"), Width = 128, Height = 74, Child = images,
            Margin = new Thickness(0, 0, 8, 0)
        };
        var choose = new Button { HorizontalAlignment = HorizontalAlignment.Stretch, Margin = new Thickness(0, 0, 0, 4) };
        var remove = new Button { Content = T("Verwijder foto", "Remove image"), HorizontalAlignment = HorizontalAlignment.Stretch };
        var coverActions = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        coverActions.Children.Add(choose);
        coverActions.Children.Add(remove);
        var coverRow = new DockPanel { Margin = new Thickness(0, 0, 0, 8) };
        DockPanel.SetDock(frame, Dock.Left);
        coverRow.Children.Add(frame);
        coverRow.Children.Add(coverActions);
        fields.Children.Add(new TextBlock { Text = coverLabel, Margin = new Thickness(0, 0, 0, 3) });
        fields.Children.Add(coverRow);

        var error = new TextBlock
        {
            Foreground = (Brush)FindResource("Failure"), TextWrapping = TextWrapping.Wrap,
            Visibility = Visibility.Collapsed, Margin = new Thickness(0, 0, 0, 8)
        };
        fields.Children.Add(error);
        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var save = new Button { Content = T("Opslaan", "Save"), IsDefault = true, Style = (Style)FindResource("Primary") };
        actions.Children.Add(cancel);
        actions.Children.Add(save);
        fields.Children.Add(actions);
        ShowCover(SafeHouseModCover.TryPreview(archive), archive.Cover.Length != 0);
        choose.Click += (_, _) =>
        {
            var file = OpenFile(T("Kies een omslagfoto", "Choose a cover image"), T("Afbeeldingen", "Images") + "|*.png;*.jpg;*.jpeg");
            if (file is null) return;
            try
            {
                var bytes = SafeHouseModCover.Import(file);
                var preview = SafeHouseModCover.Preview(bytes);
                coverChange = new ProjectArchive.CoverChange(SafeHouseModCover.ProjectPath(bytes), bytes);
                ShowCover(preview, true);
                error.Visibility = Visibility.Collapsed;
            }
            catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                error.Text = T("Kan de afbeelding niet openen. Kies een geldige PNG of JPEG van maximaal 24 MiB en 50 megapixels.",
                    "The image could not be opened. Choose a valid PNG or JPEG up to 24 MiB and 50 megapixels.");
                error.Visibility = Visibility.Visible;
            }
        };
        remove.Click += (_, _) =>
        {
            coverChange = new ProjectArchive.CoverChange(null, null);
            ShowCover(null, false);
            error.Visibility = Visibility.Collapsed;
        };
        bool changed = false;
        save.Click += (_, _) =>
        {
            try
            {
                changed = archive.UpdateMetadata(name.Text, author.Text, version.Text, description.Text, coverChange,
                    (category.SelectedItem as ModKind)?.Id);
                dialog.DialogResult = true;
            }
            catch (InvalidDataException issue)
            {
                error.Text = issue.Message;
                error.Visibility = Visibility.Visible;
            }
        };
        dialog.Loaded += (_, _) => { name.Focus(); name.SelectAll(); };
        if (dialog.ShowDialog() != true || !changed) return;
        modified = true;
        Title = $"Sly SDK — {archive.Name}";
        UpdateTree();
        RefreshProjectOverview();
        Log(T("Projectgegevens aangepast.", "Project details updated."));

        void ShowCover(ImageSource? preview, bool hasCover)
        {
            cover.Source = preview;
            placeholder.Text = hasCover ? T("Foto onleesbaar", "Image unavailable") : T("Geen omslagfoto", "No cover image");
            placeholder.Visibility = preview is null ? Visibility.Visible : Visibility.Collapsed;
            choose.Content = hasCover ? T("Vervang foto…", "Replace image…") : T("Kies foto…", "Choose image…");
            remove.IsEnabled = hasCover;
        }

        TextBox Field(string caption, string value)
        {
            fields.Children.Add(new TextBlock { Text = caption, Margin = new Thickness(0, 0, 0, 3) });
            var input = new TextBox { Text = value, MinHeight = 24, Margin = new Thickness(0, 0, 0, 8) };
            AutomationProperties.SetName(input, caption);
            fields.Children.Add(input);
            return input;
        }
    }
}
