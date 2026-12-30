using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Mark = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string EventShape = "M6 3 A3 3 0 1 1 6 9 A3 3 0 1 1 6 3 M18 3 A3 3 0 1 1 18 9 A3 3 0 1 1 18 3 M6 15 A3 3 0 1 1 6 21 A3 3 0 1 1 6 15 M6 9 V15 M6 13 C16 13 18 13 18 9";
    private const string LiveCodeShape = "M1 12 H6 L10 3 14 21 18 12 H23";
    private bool HasEventEntryPoint => IsGuestProject && guestWorkspace != null &&
        project?.Entries.ContainsKey(GuestWorkspace.CppMain) == true;
    private bool CanUseIdeActions => current == "scripts" && !CodeEditor.IsReadOnly &&
        sourcePath is { } path && (IsNativeSource(path) || IsCheckoutSource(path));

    private MenuItem[] DevelopmentMenus() =>
        [ComponentProjectMenu, EventBindingMenu, LevelWorkshopMenu, RigWorkshopMenu, LiveWorkspaceMenu, ReleaseWorkflowMenu];

    private void SetDevelopmentLabels()
    {
        Set(ComponentProjectMenu, T("Projectbouwer…", "Project Builder…"), T("Nieuwe C++-mod uit onderdelen", "New C++ mod from components"));
        Set(EventBindingMenu, T("Events koppelen…", "Bind events…"), T("C++-functies en rechten", "C++ callbacks and permissions"));
        Set(LevelWorkshopMenu, T("Levelobjecten bewerken…", "Edit level objects…"), T("3D · AI en botsingen", "3D · AI and collisions"));
        Set(RigWorkshopMenu, T("Model- en animatiestudio…", "Model & Animation Studio…"), T("GLB · Skelet en tijdlijn", "GLB · Rig and timeline"));
        Set(LiveWorkspaceMenu, T("Live ontwikkelen…", "Live development…"), T("Code en assets testen", "Test code and assets"));
        Set(ReleaseWorkflowMenu, T("Releasebeheer…", "Release Manager…"), T("Versie en .sly3mod-pakket", "Version and .sly3mod package"));
        static void Set(MenuItem item, string title, string tip) { item.Header = title; item.ToolTip = tip; }
    }

    private void RefreshDevelopmentActions()
    {
        if (!ready) return;
        bool free = guestCancellation == null;
        ComponentProjectMenu.IsEnabled = WelcomeComponentsButton.IsEnabled = free;
        RigWorkshopMenu.IsEnabled = WelcomeRigButton.IsEnabled = free;
        EventBindingMenu.Visibility = HasEventEntryPoint ? Visibility.Visible : Visibility.Collapsed;
        EventBindingMenu.IsEnabled = free && HasEventEntryPoint;
        ReleaseWorkflowMenu.Visibility = IsGuestProject ? Visibility.Visible : Visibility.Collapsed;
        ReleaseWorkflowMenu.IsEnabled = free && IsGuestProject && guestWorkspace != null;
        if (current == "overview")
            foreach (var b in OverviewPane.DevelopmentStrip.Children.OfType<Button>())
                b.IsEnabled = b.Tag as string == "live-development" || free;
    }

    private bool TryDevelopmentAction(string key)
    {
        switch (key)
        {
            case "component-builder": OpenComponentBuilder(); break;
            case "runtime-assist": OpenRuntimeAssist(); break;
            case "ide-actions": OpenIdeActions(); break;
            case "level-workshop": OpenLevelWorkshop(); break;
            case "rig-workshop": if (guestCancellation == null) OpenRigWorkshop(); break;
            case "live-development": OpenLiveDevelopment(); break;
            case "release-manager": OpenReleaseManager(); break;
            default: return false;
        }
        return true;
    }

    private void ShowDevelopmentStrip()
    {
        var strip = OverviewPane.DevelopmentStrip;
        strip.Children.Clear();
        strip.Visibility = IsGuestProject && guestWorkspace != null ? Visibility.Visible : Visibility.Collapsed;
        if (strip.Visibility != Visibility.Visible) return;
        Add("guestMain", T("Code openen","Edit code"), "CodeIcon", GuestWorkspace.MainSource(project!));
        if (HasVehicleHud || HasHudDesign)
            Add("hud-designer", HasVehicleHud ? T("HUD en garage","HUD and garage") : T("HUD-ontwerper", "HUD Designer"), "OverviewIcon", HudDesignerAction);
        if (HasEventEntryPoint) AddMenu(EventBindingMenu);
        Add("guestDependencies", T("Rechten","Permissions"), "ExplorerShieldIcon", T("Rechten en vereiste mods","Permissions and required mods"));
        AddMenu(LiveWorkspaceMenu);
        AddMenu(ReleaseWorkflowMenu);
        void AddMenu(MenuItem menu) => Add((string)menu.Tag, ((string)menu.Header).TrimEnd('…'), MenuGlyph(menu), (string)menu.ToolTip);
        void Add(string key, string label, string glyph, string tip)
        {
            var button = new Button { Tag = key, ToolTip = tip, Margin = new Thickness(0,0,6,5), Padding = new Thickness(9,5,9,5),
                IsEnabled = guestCancellation == null || key == "live-development" };
            var row = new StackPanel { Orientation = Orientation.Horizontal };
            row.Children.Add(new Mark { Data = glyph.EndsWith("Icon",StringComparison.Ordinal) ? (Geometry)FindResource(glyph) : Geometry.Parse(glyph),
                Style = (Style)FindResource("Glyph"), Stroke = (Brush)FindResource("AccentHover"), Width=16, Height=16, Margin=new Thickness(0,0,7,0) });
            row.Children.Add(new TextBlock { Text=label, VerticalAlignment=VerticalAlignment.Center });
            button.Content = row;
            AutomationProperties.SetName(button, label);
            button.Click += Command;
            strip.Children.Add(button);
        }
    }
}
