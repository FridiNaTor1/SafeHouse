using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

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
            "scripts" when sourcePath == JetpackEngineFile && IsJetpackProject => "jetpack-engine",
            "scripts" when sourcePath is not null => ScriptFileAction + sourcePath,
            "docs" when helpChapter == "API" => "help-api",
            "docs" when helpChapter == "Wasm" => "help-wasm",
            "docs" when helpChapter == "Runtime" && IsGuestProject => "explorer-runtime",
            "docs" when helpChapter == "Gadgets" && IsJetpackProject => "help-gadgets",
            "docs" when helpChapter == "GadgetRuntime" && IsJetpackProject => "help-gadget-runtime",
            "assets" when IsJetpackProject && BrowsingOriginalCharacters && BrowserQuery.Text == "Sly Cooper" => "jetpack-sly",
            "assets" when BrowsingOriginalCharacters => "characters",
            "textures" => AssetSource.SelectedIndex == ModelSource ? "texture-model"
                : BrowsingGameTextures ? "texture-game" : "texture-mod",
            "worlds" when activeWorld is not null => LiveWorldVisible ? "world-live" : showingWorldMap ? "world-map" : "world-objects",
            "worlds" => "browse-worlds",
            _ => page
        };
        var match = FindEntry(root);
        if (match is not null && IsJetpackProject && jetpackOtherTools is { IsExpanded: false } other
            && IsWithin(other, match)) other.IsExpanded = true;
        if (match is not null && !match.IsSelected) RevealExplorerNode(match);

        TreeViewItem? FindEntry(TreeViewItem node)
        {
            if (node.Tag as string == tag) return node;
            if (node == liveSceneBranch) return null;
            foreach (var child in node.Items.OfType<TreeViewItem>())
                if (FindEntry(child) is { } entry) return entry;
            return null;
        }

        static bool IsWithin(TreeViewItem parent, TreeViewItem child) => parent == child
            || parent.Items.OfType<TreeViewItem>().Any(item => IsWithin(item, child));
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
            UpdateExportControl();
            var target = archive.Game == "sly3" ? "Sly 3 · SafeHouse" : archive.Game;
            var regions = string.Join(" / ", archive.Regions.Select(region => region == "Europe" ? "PAL" : region));
            var nativeEdits = SafeHouseNativeWorldProject.CountSavedWorlds(archive);
            var budget = GuestWorkspace.IsGuest(archive) ? GuestLevelBudget.Read(archive) : null;
            var build = DescribeProjectBuild(archive, regions, budget);
            var playtest = DescribePlaytestAction();
            var waiting = T("Wacht tot de lopende bouw of export klaar is.", "Wait for the current build or export to finish.");
            var exportIssue = build.ExportIssue ?? (ExportActionButton.IsEnabled ? null : waiting);
            var playIssue = playtest.Enabled ? null : guestCancellation != null ? waiting : playtest.ToolTip;
            info = new ProjectOverviewInfo(
                archive.Name, projectPath,
                archive.Author, archive.Version, archive.Description, target, regions, scene.Count,
                CountProjectAssets(archive, ".glb"), CountProjectAssets(archive, ".png"),
                archive.Entries.Keys.Count(path => IsProjectScriptFile(path) && !SafeHouseGadgetDefinitions.IsSource(path)),
                worldEdits.Count + nativeEdits, lastValidationPassed, lastPackageExport,
                build.RuntimeOutput,
                SafeHouseModCover.TryPreview(archive), ModKinds().FirstOrDefault(kind => kind.Id == archive.Category)?.Label ?? archive.Category,
                archive.Category, archive.Entries.Keys.Count(SafeHouseGadgetDefinitions.IsSource),
                build.Target, build.Payload, exportIssue, jetpackValidationRunning || guestCancellation != null,
                build.Sources, playIssue,
                playtest.Label, playtest.ToolTip, playtest.Enabled, HasVehicleAddon,
                ModTestWorldButton.IsEnabled, platformDeveloperMode, IsGuestProject,
                IsGuestProject ? GuestWorkspace.MainSource(archive) : null)
            {
                Shader = IsGuestProject && GuestShaders.Present(archive),
                LevelPackage = ExportsDesignedLevel,
                TestWorldIssue = ModTestWorldButton.IsEnabled ? null : ModTestWorldButton.ToolTip as string,
                PlayHint = playtest.Enabled && (activeInstallation == null || IsGuestProject && !GuestPlayableAfterSave(activeInstallation))
                    ? playtest.ToolTip
                    : playtest.Original ? T("Je test nu het originele spel. Alleen gekoppelde wijzigingen zijn in het spel zichtbaar.",
                        "This tests the original game. Only linked changes appear in the game.") : null
            };
            info = info with { NextStep = DescribeOverviewStep(info, budget, build.ExportIssue) };
        }
        OverviewPane.ShowProject(info, settings.Language == "en", ShortcutKey("playtest"));
        ShowDevelopmentStrip();
    }

    private static int CountProjectAssets(ProjectArchive archive, string extension) =>
        ProjectAssetPaths(archive, extension).Count(path => !path.StartsWith("assets/project/", StringComparison.OrdinalIgnoreCase));

    private void EditProjectMetadata()
    {
        if (project is { } archive && PromptProjectMetadata(archive, forExport: false) is { } details
            && ApplyProjectMetadata(archive, details))
            Log(T("Projectgegevens aangepast.", "Project details updated."));
    }

    private string? ChooseModExportPath(ProjectArchive archive, bool texturePack = false)
    {
        if (!ReferenceEquals(project, archive) || PromptProjectMetadata(archive, forExport: true) is not { } details)
            return null;
        var picker = new SaveFileDialog
        {
            FileName = SafeName(details.Name) + (texturePack ? "-textures" : "") + ".sly3mod",
            Filter = texturePack ? T("Sly 3-texturepack", "Sly 3 texture pack") + "|*.sly3mod" : "SafeHouse mod|*.sly3mod",
            DefaultExt = ".sly3mod", AddExtension = true
        };
        if (picker.ShowDialog(this) != true || !ReferenceEquals(project, archive)) return null;
        ProjectDisk.CheckDestination(picker.FileName, export: true);
        ApplyProjectMetadata(archive, details);
        return picker.FileName;
    }

    private static string? GuestVersionEdit(ProjectArchive archive, string version)
    {
        if (!GuestWorkspace.IsGuest(archive) || archive.Version == version.Trim()) return null;
        if (!GuestLibrary.ValidVersion(version.Trim())) throw new InvalidDataException("manifest.json · x.y.z");
        try
        {
            if (JsonNode.Parse(archive.ReadText(GuestWorkspace.Manifest)) is not JsonObject doc)
                throw new InvalidDataException("manifest.json · expected a JSON object.");
            doc["version"] = version.Trim();
            return doc.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n";
        }
        catch (Exception issue) when (issue is JsonException or ArgumentException or InvalidOperationException)
        {
            throw new InvalidDataException($"manifest.json · {issue.Message}", issue);
        }
    }

    private bool ApplyProjectMetadata(ProjectArchive archive, ProjectDetails details)
    {
        var updated = GuestVersionEdit(archive, details.Version);
        if (!archive.UpdateMetadata(details.Name, details.Author, details.Version, details.Description, details.Cover, details.Category))
            return false;
        if (updated != null)
        {
            archive.SetText(GuestWorkspace.Manifest, updated);
            if (scriptDocuments.TryGetValue(GuestWorkspace.Manifest, out var cached))
                cached.Source.Replace(0, cached.Source.TextLength, updated);
        }
        if (GuestWorkspace.IsGuest(archive)) ResetOverviewActivity();
        modified = true;
        Title = $"{SdkVersion.Text} — {archive.Name}";
        UpdateTree();
        RefreshProjectOverview();
        return true;
    }

    private ProjectDetails? PromptProjectMetadata(ProjectArchive archive, bool forExport)
    {
        var area = ComponentWorkArea(this);
        var body = new Grid();
        body.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        body.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        body.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        var fields = new StackPanel { Margin = new Thickness(16, 14, 16, 6) };
        body.Children.Add(new ScrollViewer
        {
            Name = "MetadataScroll", Content = fields, Focusable = false,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled, VerticalScrollBarVisibility = ScrollBarVisibility.Auto
        });
        bool buildJetpack = forExport && archive.Category == "gadgets";
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = buildJetpack ? T("Bouw Jetpack-mod", "Build Jetpack mod")
                : forExport ? T("Mod exporteren", "Export mod") : T("Projectgegevens", "Project details"),
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            ResizeMode = ResizeMode.CanResizeWithGrip, UseLayoutRounding = true,
            Width = Math.Min(480, area.Width * .96), Height = Math.Min(610, area.Height * .94),
            MinWidth = Math.Min(344, area.Width * .96), MinHeight = Math.Min(305, area.Height * .94),
            Background = (Brush)FindResource("Panel"), Foreground = (Brush)FindResource("Text"),
            FontFamily = FontFamily, FontSize = FontSize, Content = body
        };
        if (buildJetpack && activeInstallation is { } edition)
            fields.Children.Add(new TextBlock
            {
                Text = $".sly3mod · {GameLabel(edition)}", Foreground = (Brush)FindResource("Muted"),
                Margin = new Thickness(0, 0, 0, 8)
            });
        var name = Field(T("Naam", "Name"), archive.Name);
        var author = Field(T("Auteur", "Author"), archive.Author);
        var version = Field(T("Versie", "Version"), archive.Version);
        version.ToolTip = T("Gebruik bijvoorbeeld 1.2.0.", "For example, 1.2.0.");
        ComboBox? category = null;
        if (!forExport && !IsGuestProject)
        {
            fields.Children.Add(new TextBlock { Text = T("Modtype", "Mod type") });
            category = ModKindPicker(archive.Category);
            category.SetBinding(ToolTipProperty, new System.Windows.Data.Binding("SelectedItem.Label") { Source = category });
            fields.Children.Add(category);
        }
        var description = Field(forExport ? T("Korte beschrijving", "Short description") : T("Beschrijving", "Description"),
            archive.Description);
        description.AcceptsReturn = true;
        description.TextWrapping = TextWrapping.Wrap;
        description.Height = 74;
        description.VerticalScrollBarVisibility = ScrollBarVisibility.Auto;

        ProjectArchive.CoverChange? coverChange = null;
        var coverLabel = forExport ? T("Voorbeeldafbeelding (PNG)", "Preview image (PNG)") : T("Omslagfoto", "Cover image");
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
        var coverRow = new WrapPanel { Margin = new Thickness(0, 0, 0, 8) };
        coverRow.Children.Add(frame);
        coverRow.Children.Add(coverActions);
        fields.Children.Add(new TextBlock { Text = coverLabel, Margin = new Thickness(0, 0, 0, 3) });
        fields.Children.Add(coverRow);

        var error = new TextBlock
        {
            Foreground = (Brush)FindResource("Failure"), TextWrapping = TextWrapping.Wrap,
            Name = "MetadataError", Visibility = Visibility.Collapsed, Margin = new Thickness(16, 6, 16, 0)
        };
        var alert = new ScrollViewer { MaxHeight = 75, Content = error, Focusable = false,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        Grid.SetRow(alert, 1);
        body.Children.Add(alert);
        var actions = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(12, 9, 24, 12) };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var save = new Button
        {
            Content = forExport ? T("Verder…", "Continue…") : T("Opslaan", "Save"),
            IsDefault = true, Style = (Style)FindResource("Primary")
        };
        actions.Children.Add(cancel);
        actions.Children.Add(save);
        Grid.SetRow(actions, 2);
        body.Children.Add(actions);
        ShowCover(SafeHouseModCover.TryPreview(archive), archive.Cover.Length != 0);
        choose.Click += (_, _) =>
        {
            var picker = new OpenFileDialog
            {
                Title = forExport ? T("Kies een PNG-voorbeeld", "Choose a PNG preview") : T("Kies een omslagfoto", "Choose a cover image"),
                Filter = forExport ? "PNG|*.png" : T("Afbeeldingen", "Images") + "|*.png;*.jpg;*.jpeg", CheckFileExists = true
            };
            if (picker.ShowDialog(dialog) != true) return;
            try
            {
                var bytes = SafeHouseModCover.Import(picker.FileName);
                var preview = SafeHouseModCover.Preview(bytes);
                coverChange = new ProjectArchive.CoverChange(SafeHouseModCover.ProjectPath(bytes), bytes);
                ShowCover(preview, true);
                error.Visibility = Visibility.Collapsed;
            }
            catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                error.Text = forExport
                    ? T("Kies een geldige PNG van maximaal 24 MiB en 50 megapixels.", "Choose a valid PNG up to 24 MiB and 50 megapixels.")
                    : T("Kan de afbeelding niet openen. Kies een geldige PNG of JPEG van maximaal 24 MiB en 50 megapixels.",
                        "The image could not be opened. Choose a valid PNG or JPEG up to 24 MiB and 50 megapixels.");
                error.Visibility = Visibility.Visible;
                alert.ScrollToTop();
            }
        };
        remove.Click += (_, _) =>
        {
            coverChange = new ProjectArchive.CoverChange(null, null);
            ShowCover(null, false);
            error.Visibility = Visibility.Collapsed;
        };
        ProjectDetails? details = null;
        save.Click += (_, _) =>
        {
            try
            {
                if (name.Text.Trim().Length is 0 or > 120)
                    FocusInvalid(name, T("Vul een naam van 1 tot 120 tekens in.", "Enter a name of 1 to 120 characters."));
                else if (author.Text.Trim().Length is 0 or > 120)
                    FocusInvalid(author, T("Vul een auteur van 1 tot 120 tekens in.", "Enter an author of 1 to 120 characters."));
                else if (!ProjectArchive.ValidMetadataVersion(version.Text.Trim()) ||
                    (GuestWorkspace.IsGuest(archive) && !GuestLibrary.ValidVersion(version.Text.Trim())))
                    FocusInvalid(version, T("Gebruik een versie zoals 1.2.0.", "Use a version such as 1.2.0."));
                else if (description.Text.Length > 16000)
                    FocusInvalid(description, T("Gebruik maximaal 16.000 tekens.", "Use at most 16,000 characters."));
                _ = GuestVersionEdit(archive, version.Text);
                var selectedCategory = (category?.SelectedItem as ModKind)?.Id;
                archive.UpdateMetadata(name.Text, author.Text, version.Text, description.Text, coverChange,
                    selectedCategory, validateOnly: true);
                details = new ProjectDetails(name.Text, author.Text, version.Text, description.Text, coverChange, selectedCategory);
                dialog.DialogResult = true;
            }
            catch (InvalidDataException issue)
            {
                error.Text = issue.Message;
                error.Visibility = Visibility.Visible;
                alert.ScrollToTop();
            }
        };
        dialog.Loaded += (_, _) => { name.Focus(); name.SelectAll(); };
        return dialog.ShowDialog() == true ? details : null;

        static void FocusInvalid(TextBox input, string message)
        {
            input.Focus();
            input.SelectAll();
            // Keep the caption and the invalid value together when scrolling up from the footer.
            (input.Parent as FrameworkElement ?? input).BringIntoView();
            throw new InvalidDataException(message);
        }

        void ShowCover(ImageSource? preview, bool hasCover)
        {
            cover.Source = preview;
            placeholder.Text = hasCover ? T("Foto onleesbaar", "Image unavailable")
                : forExport ? T("Geen voorbeeld", "No preview") : T("Geen omslagfoto", "No cover image");
            placeholder.Visibility = preview is null ? Visibility.Visible : Visibility.Collapsed;
            choose.Content = hasCover ? T("Vervang foto…", "Replace image…")
                : forExport ? T("Kies PNG…", "Choose PNG…") : T("Kies foto…", "Choose image…");
            remove.IsEnabled = hasCover;
        }

        TextBox Field(string caption, string value)
        {
            var row = new StackPanel();
            var label = new TextBlock { Text = caption, Margin = new Thickness(0, 0, 0, 3) };
            var input = new TextBox { Text = value, MinHeight = 24, Margin = new Thickness(0, 0, 0, 8) };
            AutomationProperties.SetName(input, caption);
            AutomationProperties.SetLabeledBy(input, label);
            row.Children.Add(label);
            row.Children.Add(input);
            fields.Children.Add(row);
            return input;
        }
    }

    private sealed record ProjectDetails(string Name, string Author, string Version, string Description,
        ProjectArchive.CoverChange? Cover, string? Category);
}
