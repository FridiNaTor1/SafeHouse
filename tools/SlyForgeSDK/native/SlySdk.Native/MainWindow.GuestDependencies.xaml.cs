using System.IO;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool PermissionProposalCurrent(PermissionProposal proposal)
    {
        if (guestWorkspace == null || proposal.Session != projectSession || proposal.Revision != guestRevision ||
            modified || diskConflict || nativeWorldSession is { Dirty: true }) return false;
        try { guestWorkspace.CheckDisk(); return true; }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException) { return false; }
    }

    private GuestDependenciesWindow CreateGuestDependenciesEditor(string text)
    {
        var editor = new GuestDependenciesWindow(this, T, text);
        if (permissionProposal is { } proposal && PermissionProposalCurrent(proposal))
            editor.OfferPermissions(proposal.Hints, () => ReferenceEquals(permissionProposal, proposal) &&
                PermissionProposalCurrent(proposal));
        return editor;
    }

    private void EditGuestDependencies()
    {
        if (!IsGuestProject) return;
        OpenText(GuestWorkspace.Manifest);
        if (sourcePath != GuestWorkspace.Manifest || current != "scripts") return;
        var original = CodeEditor.Text;
        GuestDependenciesWindow editor;
        try { editor = CreateGuestDependenciesEditor(original); }
        catch (Exception problem) when (problem is JsonException or InvalidDataException or InvalidOperationException or ArgumentException)
        {
            LogBuild(T("Controleer manifest.json voordat je de vereiste mods wijzigt. ",
                "Check manifest.json before editing required mods. ") + problem.Message, OutputLevel.Error);
            return;
        }
        if (SafeHouseNativeWorldProject.HasSaved(project) || nativeWorldSession is { Ready: true, RuntimeDirty: true })
        {
            editor.Hint.ToolTip = editor.Hint.Text + " (level.patch)";
            editor.Hint.Text = T("Je mod vraagt bij het bouwen ook toestemming voor je levelwijzigingen.",
                "The build also requests permission for your level edits.");
        }
        if (editor.ShowDialog() == true) ApplyGuestDependencies(original, editor.Result);
    }

    private void ApplyGuestDependencies(string original, string updated)
    {
        if (!IsGuestProject || current != "scripts" || sourcePath != GuestWorkspace.Manifest || CodeEditor.Text != original)
            throw new InvalidOperationException(T("Het manifest is gewijzigd. Open Rechten en mods opnieuw.",
                "The manifest changed. Reopen Permissions and mods."));
        if (updated == original) return;
        // A single AvalonEdit transaction keeps existing edits and undo history intact.
        var doc = CodeEditor.Document;
        using (doc.RunUpdate()) doc.Replace(0, doc.TextLength, updated);
        var position = updated.IndexOf("\"dependencies\"", StringComparison.Ordinal);
        CodeEditor.CaretOffset = position >= 0 ? position : Math.Max(0, updated.IndexOf("\"permissions\"", StringComparison.Ordinal));
        CodeEditor.ScrollToLine(CodeEditor.TextArea.Caret.Line);
        if (ShowActivated) CodeEditor.Focus();
    }
}

public partial class GuestDependenciesWindow : Window
{
    internal sealed record Row(TextBox Id, ComboBox Mode, TextBox Version, Button Remove, CheckBox Call);
    private const string Provide = "services.provide";
    private const string CallPrefix = "services.call.";
    private readonly string[] permissions;
    internal CheckBox VehicleMenu { get; } = new();
    internal CheckBox HudPanel { get; } = new();
    internal CheckBox WorldRead { get; } = new();
    internal CheckBox PlayerRead { get; } = new();
    internal CheckBox EntityRead { get; } = new();
    internal CheckBox GadgetRead { get; } = new();
    internal CheckBox CameraRead { get; } = new();
    internal CheckBox CameraWrite { get; } = new();
    internal CheckBox UiDraw { get; } = new();
    internal CheckBox UiInput { get; } = new();

    private readonly Func<string,string,string> T;
    private readonly JsonObject manifest;
    private readonly string original;
    private readonly string projectId;
    private readonly List<Row> rows = [];
    private readonly Dictionary<string, CheckBox> basicOptions = new(StringComparer.Ordinal);
    private string[] suggestedCodes = [];
    private Func<bool>? suggestionCurrent;
    private bool suggestionSelected, suggestionExpired;
    internal IReadOnlyList<Row> Items => rows;
    internal string Result { get; private set; }

    internal GuestDependenciesWindow(Window owner, Func<string,string,string> translate, string text)
    {
        T = translate;
        original = Result = text;
        manifest = JsonNode.Parse(text, documentOptions: new JsonDocumentOptions { MaxDepth = 6 })?.AsObject()
            ?? throw new InvalidDataException(T("Leeg manifest.", "Empty manifest."));
        projectId = manifest["id"]?.GetValue<string>() ?? "";
        if (!GuestLibrary.ValidId(projectId)) throw new InvalidDataException(T("Ongeldig mod-ID.", "Invalid mod ID."));
        var dependencies = GuestLibrary.ReadDependencies(manifest);
        permissions = GuestLibrary.ReadPermissions(manifest);
        InitializeComponent();
        Owner = owner;
        ShowActivated = owner.ShowActivated;
        Width = Math.Min(Width, owner.ActualWidth);
        Height = Math.Min(Height, owner.ActualHeight);
        Title = Heading.Text = T("Rechten en mods", "Permissions and mods");
        ProjectId.Text = projectId;
        RightsLabel.Text = T("Rechten", "Permissions");
        ModsLabel.Text = T("Vereiste mods", "Required mods");
        ServicesLabel.Text = T("C++-services", "C++ services");
        AutomationProperties.SetName(RightsTab, RightsLabel.Text);
        AutomationProperties.SetName(ModsTab, ModsLabel.Text);
        AutomationProperties.SetName(ServicesTab, ServicesLabel.Text);
        Codes.Content = T("Toon codes", "Show codes");
        Hint.Text = T("De speler keurt deze rechten goed bij het activeren.",
            "Players approve these permissions when enabling the mod.");
        BaseRights.Text = T("Altijd nodig", "Always required") + "  ·  " + string.Join("  ·  ", permissions.Take(2));
        BindCodes(BaseRights);
        if (GuestLibrary.SupportsUi(manifest))
        {
            var ui = Group("Interface", "ViewportIcon");
            AddOption(ui, UiDraw, GuestLibrary.UiDrawPermission, T("HUD tekenen", "Draw a HUD"),
                T("Toon tekst, meters en knoppen in beeld.", "Show text, gauges and button prompts."));
            AddOption(ui, UiInput, GuestLibrary.UiInputPermission, T("Menu bedienen", "Menu controls"),
                T("Neem de besturing over in je menu. Dit zet ook HUD tekenen aan.",
                    "Capture controls in your menu. This also enables drawing."));
            UiInput.ToolTip += T("\nHoud L3 vast en tik op L1 om het menu te openen.",
                "\nHold L3 and tap L1 to open the menu.");
        }
        if (GuestLibrary.SupportsPanel(manifest))
        {
            var ui = Group("Interface", "ViewportIcon");
            AddOption(ui, HudPanel, GuestLibrary.PanelPermission, T("HUD-paneel tonen", "Show a HUD panel"),
                T("Toon bijvoorbeeld de resterende brandstof.", "Display a gauge such as remaining fuel."));
            if (GuestLibrary.SupportsMenu(manifest))
                AddOption(ui, VehicleMenu, GuestLibrary.MenuPermission, T("Voertuigmenu", "Vehicle menu"),
                    T("Kies een icoon, categorie en acties in de garage.", "Set the garage icon, category and actions."));
        }
        if (permissions.Contains("hud.write"))
        {
            var game = Group(T("Spelgegevens", "Game data"), "WorldIcon");
            AddOption(game, WorldRead, "world.read", T("Level herkennen", "Identify the level"),
                T("Detecteer een levelwissel.", "Detect when the level changes."));
            AddOption(game, PlayerRead, "player.read", T("Speler opvragen", "Find the player"),
                T("Zoek het actieve personage.", "Find the active character."));
            AddOption(game, EntityRead, "entity.read", T("Positie uitlezen", "Read position"),
                T("Kies ook Speler opvragen voor de positie van je personage.",
                    "Select Find the player too for the character’s position."));
            AddOption(game, GadgetRead, GuestLibrary.GadgetReadPermission, T("Originele gadgets", "Original gadgets"),
                T("Lees bezit, toegewezen toetsen en geaccepteerde acties per gadget.",
                    "Read ownership, assigned slots and accepted actions for each gadget."));
        }
        var camera = Group("Camera", "FrameIcon");
        AddOption(camera, CameraRead, GuestLibrary.CameraReadPermission, T("Camera uitlezen", "Read the camera"),
            T("Lees positie, kijkrichting en beeldhoek.", "Get its position, direction and field of view."));
        AddOption(camera, CameraWrite, GuestLibrary.CameraWritePermission, T("Camera besturen", "Control the camera"),
            T("Verander het camerastandpunt of de beeldhoek.", "Change the viewpoint or field of view."));
        InitializeCommandOptions();
        foreach (var (key, option) in CommandOptions) basicOptions.Add(key, option);

        Add.Content = T("ID invoeren", "Enter ID");
        Pick.Content = T("Uit pakket…", "From package…");
        PackageHint.Text = T("De speler keurt elke mod apart goed.", "Players approve each mod separately.");
        Pick.ToolTip = T("Lees ID en versie uit een .sly3mod zonder installatie.",
            "Read the ID and version from a .sly3mod without installing it.");
        Empty.Text = T("Geen andere mods vereist", "No other mods required");
        EmptyHint.Text = T("Voeg hier alleen mods toe die nodig zijn om te spelen.",
            "Only add mods that must be present to play.");
        ServiceHint.Text = T("Alleen nodig voor mods die via C++ gegevens uitwisselen.",
            "Only needed for mods that exchange data through C++.");
        SetupOption(Provider, Provide, T("Service aanbieden", "Provide a service"),
            T("Laat andere mods je code aanroepen via SLY_SERVICE.",
                "Let other mods call your code through SLY_SERVICE."));
        basicOptions.Add(Provide, Provider);
        CallHeading.Text = T("Services van andere mods gebruiken", "Use services from other mods");
        NoCalls.Text = T("Voeg eerst een vereiste mod toe. Daarna kun je hier de service kiezen.",
            "Add a required mod first, then select its service here.");
        Manage.Content = T("Naar vereiste mods", "Manage required mods");
        Cancel.Content = T("Annuleren", "Cancel");
        Apply.Content = T("Toepassen", "Apply");
        Locate.Content = T("Naar veld", "Go to field");
        UndoHint.Text = T("Ongedaan maken met Ctrl+Z in de editor.", "Undo with Ctrl+Z in the editor.");
        UpdateExamplesButton(false);
        foreach (var dep in dependencies) AddRow(dep.Id, dep.Version, permissions.Contains(CallPrefix + dep.Id));
        ValidateRows();
    }

    private StackPanel Group(string title, string icon, Panel? host = null)
    {
        var heading = new DockPanel { Margin = new Thickness(9, 6, 8, 8) };
        if (host == null)
            Scroll.SizeChanged += (_, e) => heading.Margin = CompactRights(e.NewSize)
                ? new Thickness(9, 3, 8, 3) : new Thickness(9, 6, 8, 8);
        heading.Children.Add(new System.Windows.Shapes.Path
        {
            Data = (Geometry)FindResource(icon), Style = (Style)FindResource("GroupIcon")
        });
        heading.Children.Add(new TextBlock { Text = title, FontSize = 15, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
        var content = new StackPanel();
        content.Children.Add(heading);
        var group = new Border
        {
            Style = (Style)FindResource("Dock"), Margin = new Thickness(4, 0, 4, host == null ? 0 : 8),
            Padding = new Thickness(6), Child = content
        };
        AutomationProperties.SetName(group, title);
        (host ?? Groups).Children.Add(group);
        return content;
    }

    private void BindCodes(TextBlock block) =>
        block.SetBinding(VisibilityProperty, new Binding(nameof(CheckBox.IsChecked))
        {
            Source = Codes, Converter = new BooleanToVisibilityConverter()
        });

    private bool CompactRights(Size size) => size.Height < 20 * FontSize ||
        (size.Width < 44 * FontSize && size.Height < 26 * FontSize);

    private void AddOption(Panel group, CheckBox box, string key, string label, string hint)
    {
        basicOptions.Add(key, box);
        var detail = SetupOption(box, key, label, hint);
        // Keep all actions visible at the minimum size. Help stays available on hover and keyboard focus.
        Scroll.SizeChanged += (_, e) =>
        {
            bool compact = CompactRights(e.NewSize);
            detail.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
            box.Padding = compact ? new Thickness(8, 3, 8, 3) : new Thickness(8, 6, 8, 6);
            box.Margin = compact ? new Thickness(0) : new Thickness(0, 0, 0, 2);
        };
        group.Children.Add(box);
    }

    internal void OfferPermissions(GuestPermissionHints hints, Func<bool> current)
    {
        if (hints.Codes.Any(key => !basicOptions.ContainsKey(key) || permissions.Contains(key))) return;
        suggestedCodes = hints.Codes;
        suggestionCurrent = current;
        SelectPermissions.Content = T("Rechten aanvinken", "Select permissions");
        // Reuse the info row so the controls still fit in a compact dialog.
        RightsInfo.Margin = new Thickness(2, 0, 3, 5);
        UndoHint.ToolTip = UndoHint.Text;
        UndoHint.SetBinding(TextBlock.TextProperty, new Binding(nameof(Hint.Text)) { Source = Hint });
        Hint.Visibility = Visibility.Collapsed;
        PermissionNotice.Visibility = Visibility.Visible;
        UpdatePermissionNotice();
    }

    private void UpdatePermissionNotice()
    {
        if (suggestedCodes.Length == 0) return;
        var pending = suggestedCodes.Where(key => basicOptions[key].IsChecked != true).ToList();
        if (pending.Contains(GuestLibrary.UiInputPermission) && UiDraw.IsChecked != true &&
            !pending.Contains(GuestLibrary.UiDrawPermission))
            pending.Insert(pending.IndexOf(GuestLibrary.UiInputPermission), GuestLibrary.UiDrawPermission);
        SelectPermissions.Visibility = pending.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
        SuggestedRights.Text = pending.Count > 0
            ? T("Nodig", "Required") + " · " + string.Join(", ", pending)
            : T("Gekozen", "Selected") + " · " + string.Join(", ", suggestedCodes) + T(" · Kies Toepassen", " · Click Apply");
        AutomationProperties.SetHelpText(SelectPermissions, SuggestedRights.Text);
    }

    private bool CheckSuggestion()
    {
        if (!suggestionExpired && suggestionCurrent?.Invoke() == true) return true;
        suggestionExpired = true;
        ValidateRows();
        return false;
    }

    private void SelectSuggestedRights(object sender, RoutedEventArgs e)
    {
        if (!CheckSuggestion()) return;
        suggestionSelected = true;
        foreach (var code in suggestedCodes) basicOptions[code].IsChecked = true;
        if (suggestedCodes.Any(CommandOptions.ContainsKey))
        {
            CommandSearch.Clear();
            SelectedOnly.IsChecked = true;
            Pages.SelectedItem = CommandsTab;
            CommandScroll.ScrollToTop();
        }
        else if (suggestedCodes.Contains(Provide)) Pages.SelectedItem = ServicesTab;
    }

    private TextBlock SetupOption(CheckBox box, string key, string label, string hint, bool alwaysShowCode = false)
    {
        box.Style = (Style)FindResource("Option");
        box.Margin = new Thickness(0, 0, 0, 2);
        var description = new StackPanel();
        description.Children.Add(new TextBlock { Text = label, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
        var detail = new TextBlock { Text = hint, Style = (Style)FindResource("Detail"), Margin = new Thickness(0, 2, 0, 0) };
        if (hint.Length > 0) description.Children.Add(detail);
        var code = new TextBlock { Text = key, FontFamily = new FontFamily("Consolas"),
            Foreground = (Brush)FindResource("AccentHover"), TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 3, 0, 0) };
        if (!alwaysShowCode) BindCodes(code);
        description.Children.Add(code);
        box.Content = description;
        box.ToolTip = (hint.Length > 0 ? hint : label) + "\n" + key;
        ToolTipService.SetShowsToolTipOnKeyboardFocus(box, true);
        AutomationProperties.SetName(box, label);
        AutomationProperties.SetHelpText(box, hint + " " + key);
        box.IsChecked = permissions.Contains(key);
        box.Checked += ServiceChanged;
        box.Unchecked += ServiceChanged;
        return detail;
    }

    internal const string ProviderCode = "SLY_SERVICE(unsigned method, int value) { return value * 2; }";
    internal static string CallerCode(string target) =>
        $"int result = 0;\nint status = sly::call(\"{target}\", 1, 21, result);";

    private void UpdateExamplesButton(bool show)
    {
        ExamplesLabel.Text = show ? T("Terug naar instellingen", "Back to settings") : T("C++-voorbeelden", "C++ examples");
        ExampleIcon.Data = (Geometry)FindResource(show ? "UndoIcon" : "CodeIcon");
        AutomationProperties.SetName(Examples, ExamplesLabel.Text);
        AutomationProperties.SetName(ExampleCode, T("C++-voorbeelden", "C++ examples"));
        Pages.Visibility = show ? Visibility.Collapsed : Visibility.Visible;
        ExampleCode.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
    }

    private void HandleKey(object sender, KeyEventArgs e)
    {
        if (CommandsTab.IsSelected && Pages.IsVisible)
        {
            if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
            {
                CommandSearch.Focus();
                CommandSearch.SelectAll();
                e.Handled = true;
                return;
            }
            if (e.Key == Key.Escape && ClearCommands.IsEnabled)
            {
                ResetCommandFilter();
                e.Handled = true;
                return;
            }
            if (e.Key == Key.Enter && CommandSearch.IsKeyboardFocused)
            {
                CommandOptions.Values.FirstOrDefault(box => box.IsVisible)?.Focus();
                e.Handled = true;
                return;
            }
        }
        if (e.Key != Key.Escape || !ExampleCode.IsVisible) return;
        UpdateExamplesButton(false);
        Examples.Focus();
        e.Handled = true;
    }

    private void ToggleExamples(object sender, RoutedEventArgs e)
    {
        bool show = ExampleCode.Visibility != Visibility.Visible;
        UpdateExamplesButton(show);
        if (!show) return;

        var ids = rows.Where(row => row.Call.IsChecked == true).Select(row => row.Id.Text.Trim())
            .Where(GuestLibrary.ValidId).Distinct().ToArray();
        var target = ids.FirstOrDefault() ?? rows.Select(row => row.Id.Text.Trim()).FirstOrDefault(GuestLibrary.ValidId) ?? "provider-id";
        ExampleCode.Text = T("// Bovenaan src/main.cpp", "// At the top of src/main.cpp")
            + "\n#include <sly/sdk.h>\n\n";
        bool panel = HudPanel.IsChecked == true, menu = VehicleMenu.IsChecked == true;
        if (panel || menu)
        {
            ExampleCode.Text += "#include \"behavior.h\"\n"
                + (panel ? "#include <sly/panel.h>\n" : "")
                + (menu ? "#include <sly/menu.h>\n#include <sly/garage.h>\nusing namespace slyforge::behavior;\n" : "") + "\n"
                + T("// In sly_mod_update, na het lezen van in met sly_mod_read_frame",
                    "// In sly_mod_update, after reading in with sly_mod_read_frame") + "\n"
                + (menu ? T("// Heb je al een Register-blok? Voeg daar alleen de regel met supportsGarage toe.",
                            "// Already handling Register? Add just the supportsGarage line to the accepted result.")
                    + "\n" + GameApiCatalog.GarageExample + "\n\n" + GameApiCatalog.MenuExample + "\n\n" : "")
                + (panel ? GameApiCatalog.PanelExample + "\n\n" : "");
        }
        bool draw = UiDraw.IsChecked == true;
        if (draw)
            ExampleCode.Text += "#include <sly/ui.h>\n\n"
                + T("// In sly_mod_update", "// Inside sly_mod_update") + "\n"
                + (UiInput.IsChecked == true ? GameApiCatalog.UiInputExample : GameApiCatalog.UiDrawExample) + "\n\n";
        bool cameraRead = CameraRead.IsChecked == true, cameraWrite = CameraWrite.IsChecked == true;
        if (cameraRead || cameraWrite)
            ExampleCode.Text += T("// In sly_mod_update", "// Inside sly_mod_update") + "\n"
                + (cameraRead ? GameApiCatalog.CameraReadExample + "\n\n" : "")
                + (cameraWrite ? GameApiCatalog.CameraWriteExample + "\n\n" : "");
        if (WorldRead.IsChecked == true)
            ExampleCode.Text += T("// In sly_mod_update", "// Inside sly_mod_update") + "\n"
                + "sly_handle_t world{};\nif (sly::currentWorld(world) != SLY_OK) return;\n\n";
        if (PlayerRead.IsChecked == true)
            ExampleCode.Text += T("// In sly_mod_update", "// Inside sly_mod_update") + "\n"
                + (EntityRead.IsChecked == true ? GameApiCatalog.PositionExample : GameApiCatalog.PlayerExample) + "\n\n";
        else if (EntityRead.IsChecked == true)
            ExampleCode.Text += T("// Kies ook Speler opvragen voor een voorbeeld met de spelerpositie.",
                "// Select Find the player too for an example that reads player position.") + "\n\n";
        if (GadgetRead.IsChecked == true)
            ExampleCode.Text += T("// In sly_mod_update. Kies het gadgetnummer uit de gamevoorbeelden.",
                "// Inside sly_mod_update. Use the item ID from Game samples.") + "\n"
                + "sly::gadget::State gadget{};\nif (sly::gadget::state(33, gadget) != SLY_OK) return;\n\n";
        var commands = SelectedCommands().ToArray();
        if (commands.Length > 0) ExampleCode.Text += CommandExamples(commands);
        if (ServicesTab.IsSelected || Provider.IsChecked == true || ids.Length != 0)
            ExampleCode.Text += T("// Aanbieder: buiten andere functies", "// Provider: outside all other functions")
            + "\n" + ProviderCode + "\n\n"
            + T("// Aanroeper: in sly_mod_update, met het ID van de aanbieder", "// Caller: inside sly_mod_update, using the provider ID")
            + "\n" + CallerCode(target) + "\n"
            + T("// Gebruik result alleen als status == SLY_OK.", "// Use result only if status == SLY_OK.");
        else if (commands.Length == 0 && PlayerRead.IsChecked != true && EntityRead.IsChecked != true && WorldRead.IsChecked != true
            && GadgetRead.IsChecked != true && !panel && !menu && !draw && !cameraRead && !cameraWrite)
            ExampleCode.Text += T("// In sly_mod_update", "// Inside sly_mod_update") + "\n"
                + "unsigned version{};\nif (sly::version(version) != SLY_OK) return;";
        ExampleCode.ScrollToHome();
        if (ShowActivated && IsVisible) ExampleCode.Focus();
    }

    private void ServiceChanged(object sender, RoutedEventArgs args)
    {
        if (adjustingPermissions) return;
        if (ExampleCode.Visibility == Visibility.Visible) ToggleExamples(sender, args);
        adjustingPermissions = true;
        try
        {
            if (sender == UiInput && UiInput.IsChecked == true) UiDraw.IsChecked = true;
            if (sender == UiDraw && UiDraw.IsChecked != true) UiInput.IsChecked = false;
            UpdateCommandRequirements(sender);
        }
        finally { adjustingPermissions = false; }
        FilterCommands();
        ValidateRows();
    }

    private void OpenMods(object sender, RoutedEventArgs e)
    {
        UpdateExamplesButton(false);
        Pages.SelectedItem = ModsTab;
        if (ShowActivated) ModsTab.Focus();
    }

    private void FocusModField(Control target)
    {
        UpdateExamplesButton(false);
        Pages.SelectedItem = ModsTab;
        Pages.UpdateLayout();
        target.BringIntoView();
        if (ShowActivated) target.Focus();
    }

    private void AddBlank(object sender, RoutedEventArgs e)
    {
        if (rows.Count >= 16) return;
        var row = rows.FirstOrDefault(item => string.IsNullOrWhiteSpace(item.Id.Text)) ?? AddRow("", "");
        FocusModField(row.Id);
    }

    private async void ChoosePackage(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFileDialog { Filter = "SlyForge|*.sly3mod", Title = (string)Pick.Content };
        if (picker.ShowDialog(this) == true) await ImportPackage(picker.FileName);
    }

    internal async Task ImportPackage(string file)
    {
        Surface.IsEnabled = false;
        Row? added = null;
        try
        {
            var info = await Task.Run(() => GuestLibrary.Inspect(file));
            if (!IsVisible) return;
            if (info.Id == projectId)
            {
                SetStatus(T("Dit is je eigen mod. Kies een ander pakket.", "This is your own mod. Choose another package."), true);
                return;
            }
            if (rows.FirstOrDefault(row => row.Id.Text.Trim() == info.Id) is { } existing)
            {
                SetStatus(T("Deze mod staat al in de lijst.", "This mod is already listed."), false, existing.Id);
                return;
            }
            added = rows.FirstOrDefault(row => string.IsNullOrWhiteSpace(row.Id.Text)
                && row.Mode.SelectedIndex == 0 && string.IsNullOrEmpty(row.Version.Text) && row.Call.IsChecked != true);
            if (added == null) added = AddRow(info.Id, info.Version);
            else
            {
                added.Id.Text = info.Id;
                added.Mode.SelectedIndex = 1;
                added.Version.Text = info.Version;
            }
        }
        catch (Exception error) { SetStatus(error.Message, true); }
        finally { Surface.IsEnabled = true; }
        if (added != null && IsVisible) FocusModField(added.Id);
    }

    internal Row AddRow(string id, string version, bool call = false)
    {
        if (rows.Count >= 16) throw new InvalidOperationException(T("Maximaal 16 vereiste mods.", "Maximum 16 required mods."));
        var mode = new ComboBox
        {
            ItemsSource = new[] { T("Elke versie", "Any version"), T("Precies", "Exact"), T("Minstens", "At least") },
            SelectedIndex = version.Length == 0 ? 0 : version.StartsWith(">=", StringComparison.Ordinal) ? 2 : 1
        };
        var row = new Row(new TextBox { Text = id }, mode,
            new TextBox { Text = version.TrimStart('>', '='), IsEnabled = mode.SelectedIndex != 0 },
            new Button { Content = T("Verwijderen", "Remove") },
            new CheckBox { Style = (Style)FindResource("Option"), IsChecked = call });
        var grid = new Grid();
        AddField(T("Mod-ID", "Mod ID"), row.Id, new GridLength(2, GridUnitType.Star));
        AddField(T("Voorwaarde", "Requirement"), mode, new GridLength(138));
        AddField(T("Versie", "Version"), row.Version, new GridLength(1, GridUnitType.Star));
        AddField("", row.Remove, GridLength.Auto);
        var card = new Border { Child = grid, Style = (Style)FindResource("Dock"),
            Padding = new Thickness(10, 7, 10, 10), Margin = new Thickness(0, 0, 0, 6) };
        row.Id.ToolTip = T("Gebruik het ID uit het pakket, bijvoorbeeld team-jetpack.", "Use the ID in the package, such as team-jetpack.");
        row.Version.ToolTip = T("Drie getallen, bijvoorbeeld 1.2.0.", "Three numbers, such as 1.2.0.");
        var serviceName = new TextBlock { TextWrapping = TextWrapping.Wrap, FontWeight = FontWeights.SemiBold };
        row.Call.Content = serviceName;
        void SyncName()
        {
            var target = row.Id.Text.Trim();
            serviceName.Text = target.Length == 0 ? T("Vul eerst het mod-ID in", "Enter the mod ID first") : target;
            row.Call.IsEnabled = GuestLibrary.ValidId(target) && target != projectId;
            row.Call.ToolTip = row.Call.IsEnabled ? CallPrefix + target : null;
            AutomationProperties.SetName(row.Call, T("Service aanroepen van ", "Call the service of ") + serviceName.Text);
            AutomationProperties.SetName(row.Remove, T("Mod verwijderen ", "Remove mod ") + target);
        }
        SyncName();
        row.Call.Checked += ServiceChanged;
        row.Call.Unchecked += ServiceChanged;
        rows.Add(row);
        Rows.Children.Add(card);
        Calls.Children.Add(row.Call);
        mode.SelectionChanged += (_, _) => { row.Version.IsEnabled = mode.SelectedIndex != 0; ValidateRows(); };
        row.Id.TextChanged += (_, _) => { SyncName(); ValidateRows(); };
        row.Version.TextChanged += (_, _) => ValidateRows();
        row.Remove.Click += (_, _) =>
        {
            var index = rows.IndexOf(row);
            rows.RemoveAt(index);
            Rows.Children.Remove(card);
            Calls.Children.Remove(row.Call);
            ValidateRows();
            if (ShowActivated)
            {
                if (rows.Count == 0) Add.Focus();
                else rows[Math.Min(index, rows.Count - 1)].Remove.Focus();
            }
        };
        ValidateRows();
        return row;

        void AddField(string title, Control field, GridLength width)
        {
            var cell = new StackPanel { VerticalAlignment = VerticalAlignment.Bottom };
            if (title.Length > 0)
            {
                AutomationProperties.SetName(field, title);
                cell.Margin = new Thickness(0, 0, 8, 0);
                cell.Children.Add(new TextBlock { Text = title, Foreground = (Brush)FindResource("Muted"), Margin = new Thickness(0,0,0,3) });
            }
            field.MinHeight = 31;
            field.VerticalContentAlignment = VerticalAlignment.Center;
            cell.Children.Add(field);
            Grid.SetColumn(cell, grid.ColumnDefinitions.Count);
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = width });
            grid.Children.Add(cell);
        }
    }

    private Control? issueField;

    private void ShowInvalid(object sender, RoutedEventArgs e)
    {
        if (issueField != null) FocusModField(issueField);
    }

    private void SetStatus(string text, bool error, Control? field = null)
    {
        if (issueField != null) issueField.ClearValue(BorderBrushProperty);
        issueField = field;
        var tone = (Brush)FindResource(error ? "Warning" : "Muted");
        if (field != null && error) field.BorderBrush = tone;
        Feedback.Text = text;
        Feedback.Foreground = tone;
        Feedback.Visibility = text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        UndoHint.Visibility = text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        Locate.Visibility = field == null ? Visibility.Collapsed : Visibility.Visible;
    }

    private void ValidateRows()
    {
        if (suggestionExpired)
        {
            PermissionNotice.Visibility = Visibility.Collapsed;
            Hint.Visibility = Visibility.Visible;
            Apply.IsEnabled = false;
            SetStatus(T("Project gewijzigd. Sluit dit venster en bouw opnieuw.",
                "Project changed. Close this window and rebuild."), true);
            return;
        }
        UpdatePermissionNotice();
        EmptyCard.Visibility = NoCalls.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        ModScroll.Visibility = rows.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
        Count.Text = $"{rows.Count} / 16";
        Add.IsEnabled = Pick.IsEnabled = rows.Count < 16;
        Apply.IsEnabled = false;
        var dependencies = new JsonArray();
        // Preserve the ABI's mandatory pair. Each optional read is independent.
        var desired = permissions.Take(2).ToList();
        if (HudPanel.IsChecked == true) desired.Add(GuestLibrary.PanelPermission);
        if (VehicleMenu.IsChecked == true) desired.Add(GuestLibrary.MenuPermission);
        if (WorldRead.IsChecked == true) desired.Add("world.read");
        if (PlayerRead.IsChecked == true) desired.Add("player.read");
        if (EntityRead.IsChecked == true) desired.Add("entity.read");
        if (GadgetRead.IsChecked == true) desired.Add(GuestLibrary.GadgetReadPermission);
        if (CameraRead.IsChecked == true) desired.Add(GuestLibrary.CameraReadPermission);
        if (CameraWrite.IsChecked == true) desired.Add(GuestLibrary.CameraWritePermission);
        if (UiDraw.IsChecked == true) desired.Add(GuestLibrary.UiDrawPermission);
        if (UiInput.IsChecked == true) desired.Add(GuestLibrary.UiInputPermission);
        desired.AddRange(SelectedCommands());
        if (Provider.IsChecked == true) desired.Add(Provide);
        var seen = new HashSet<string>(StringComparer.Ordinal);
        for (int i = 0; i < rows.Count; i++)
        {
            var row = rows[i];
            string id = row.Id.Text.Trim(), version = row.Version.Text.Trim();
            if (id.Length == 0)
            {
                SetStatus(T($"Vul bij mod {i + 1} een ID in of verwijder die regel.",
                    $"Enter an ID for mod {i + 1} or remove that row."), false, row.Id);
                return;
            }
            var invalid = !GuestLibrary.ValidId(id) ? T("Gebruik een geldig mod-ID in kleine letters.", "Enter a valid lowercase mod ID.")
                : id == projectId ? T("Een mod kan zichzelf niet vereisen.", "A mod cannot require itself.")
                : !seen.Add(id) ? T("Dit ID staat al in de lijst.", "This ID is already listed.")
                : null;
            if (invalid != null)
            {
                SetStatus(T($"Rij {i + 1} · ", $"Row {i + 1} · ") + invalid, true, row.Id);
                return;
            }
            if (row.Mode.SelectedIndex != 0 && (version.Length == 0 || !char.IsAsciiDigit(version[0]) || !GuestLibrary.ValidConstraint(version)))
            {
                SetStatus(T($"Vul bij mod {i + 1} een versie in, bijvoorbeeld 1.2.0.",
                    $"Enter a version for mod {i + 1}, such as 1.2.0."), version.Length > 0, row.Version);
                return;
            }
            var item = new JsonObject { ["id"] = id };
            if (row.Mode.SelectedIndex != 0) item["version"] = (row.Mode.SelectedIndex == 2 ? ">=" : "") + version;
            dependencies.Add(item);
            if (row.Call.IsChecked == true) desired.Add(CallPrefix + id);
        }
        var doc = (JsonObject)manifest.DeepClone();
        if (dependencies.Count == 0) doc.Remove("dependencies");
        else doc["dependencies"] = dependencies;
        try
        {
            bool samePermissions = desired.ToHashSet(StringComparer.Ordinal).SetEquals(permissions);
            if (!samePermissions) doc["permissions"] = JsonSerializer.SerializeToNode(desired);
            GuestLibrary.ReadPermissions(doc);
            var parsed = GuestLibrary.ReadDependencies(doc);
            var prior = GuestLibrary.ReadDependencies(manifest);
            var unchanged = samePermissions && parsed.Length == prior.Length && parsed.Zip(prior).All(pair =>
                pair.First.Id == pair.Second.Id && pair.First.Version.TrimStart('=') == pair.Second.Version.TrimStart('='));
            Result = unchanged ? original : doc.ToJsonString(new JsonSerializerOptions
            {
                WriteIndented = true,
                Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping
            }) + "\n";
            if (Result.Length > 16384) throw new InvalidDataException(T("Het manifest is te groot.", "Manifest is too large."));
        }
        catch (InvalidDataException error) { SetStatus(error.Message, true); return; }
        Apply.IsEnabled = true;
        var changed = Result != original;
        SetStatus(changed && (Provider.IsChecked == true || rows.Any(row => row.Call.IsChecked == true)
            || (VehicleMenu.IsChecked == true && !permissions.Contains(GuestLibrary.MenuPermission)))
            ? T("Pas ook src/main.cpp aan. Zie de C++-voorbeelden.",
                "Update src/main.cpp too. See the C++ examples.") : "", false);
    }

    private void Confirm(object sender, RoutedEventArgs e)
    {
        if (suggestionSelected && !CheckSuggestion()) return;
        ValidateRows();
        if (Apply.IsEnabled) DialogResult = true;
    }
}
