using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Media;
using Glyph = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void InitializeMenuIcons()
    {
        // An empty top-level MenuItem gets the leaf template and cannot open its first submenu.
        RefreshEditActions(EditActionsMenu, new RoutedEventArgs(MenuItem.SubmenuOpenedEvent, EditActionsMenu));
        var rowStyle = (Style)FindResource("ContextMenuItem");
        var glyphStyle = (Style)FindResource("Glyph");
        var menu = (Menu)FileMenu.Parent;
        foreach (var header in menu.Items.OfType<MenuItem>()) Decorate(header);
        // Edit commands are recreated for the active workspace by the XAML handler.
        EditActionsMenu.SubmenuOpened += (_, args) =>
        {
            if (args.OriginalSource == EditActionsMenu) Decorate(EditActionsMenu);
        };

        void Decorate(MenuItem parent)
        {
            foreach (var item in parent.Items.OfType<MenuItem>())
            {
                // The normal MenuItem template has no icon, shortcut or nested popup.
                // Keep the existing top-level template and scope the richer row to this menu.
                item.Style = rowStyle;
                string key = MenuGlyph(item);
                var shape = key.EndsWith("Icon", StringComparison.Ordinal)
                    ? (Geometry)FindResource(key) : Geometry.Parse(key);
                item.Icon = new Glyph
                {
                    Style = glyphStyle, Data = shape, StrokeThickness = 1.45,
                    Stroke = (Brush)FindResource(key switch
                    {
                        "PlayIcon" => "Good",
                        "StopIcon" or BreakpointShape => "Warning",
                        "MeshIcon" or "CodeIcon" or "WorldIcon" or "TextureIcon" or "CharacterIcon" or HammerShape => "AccentHover",
                        _ => "Text"
                    }),
                    IsHitTestVisible = false
                };
                if (item.ToolTip == null)
                {
                    item.SetBinding(ToolTipProperty, new Binding(nameof(MenuItem.Header)) { Source = item });
                    ToolTipService.SetInitialShowDelay(item, 900);
                }
                ToolTipService.SetShowOnDisabled(item, true);
                if (item.HasItems) Decorate(item);
            }
        }
    }

    private const string HammerShape = "M3 19 L12 10 15 13 6 22 Z M9 7 L13 3 17 3 21 7 18 10 19 11 15 15 10 10 11 9 Z";
    private const string BreakpointShape = "M12 3 A9 9 0 1 1 12 21 A9 9 0 1 1 12 3 M12 9 A3 3 0 1 1 12 15 A3 3 0 1 1 12 9";
    private const string LayersShape = "M2 7 L12 2 22 7 12 12 Z M2 12 L12 17 22 12 M2 17 L12 22 22 17";
    private const string SlidersShape = "M2 6 H8 M12 6 H22 M8 4 H12 V8 H8 Z M2 17 H13 M17 17 H22 M13 15 H17 V19 H13 Z";
    private const string GlobeShape = "M12 2 A10 10 0 1 1 12 22 A10 10 0 1 1 12 2 M2 12 H22 M12 2 C6 8 6 16 12 22 C18 16 18 8 12 2";
    private const string FontShape = "M3 8 V4 H21 V8 M12 4 V20 M8 20 H16";
    private const string ImportShape = "M12 2 V15 M7 10 L12 15 17 10 M3 15 V21 H21 V15";

    private string MenuGlyph(MenuItem item)
    {
        var key = item.Tag as string ?? (item.Name.Length > 0 ? item.Name : item.InputGestureText);
        return key switch
        {
            "component-builder" => "ObjectsIcon",
            "runtime-assist" => EventShape,
            "level-workshop" => "ViewportIcon",
            "rig-workshop" => "CharacterIcon",
            "live-development" => LiveCodeShape,
            "release-manager" => "ExportIcon",
            "Ctrl+." => "CodeIcon",
            "new" => "NewIcon",
            "open" or "native-open" or "native-build-settings" => "FolderIcon",
            "recover-model" => "MeshIcon",
            "RecoveryMenu" or "recover" => "M2 4 V10 H8 M2 10 A10 10 0 1 1 4 18 M8 13 L11 16 17 10",
            "save-copy" => "M4 4 H15 V8 M4 4 V16 H8 M8 8 H20 V20 H8 Z M12 9 V13 H16 V9",
            "recent" => "M4 10 A9 9 0 1 1 5 17 M4 4 V10 H10 M13 7 V13 L17 15",
            "save" => "SaveIcon",
            "export" => "ExportIcon",
            "guestLibrary" when item == LibraryTestMenu => "PlayIcon",
            "guestLibrary" => "M3 3 H8 V21 H3 Z M8 3 H13 V21 H8 M16 4 L21 20 M3 8 H13",
            "export-sdk-project" or "scene" => LayersShape,
            "pick-level" or "worlds" or "help-worlds" => "WorldIcon",
            "game-samples" => "M12 2 L21 7 12 12 3 7 Z M3 7 V17 L12 22 21 17 V7 M12 12 V22",
            "mod-examples" => "M3 3 H10 V10 H3 Z M14 3 H21 V10 H14 Z M3 14 H10 V21 H3 Z M14 17 H21 M17.5 14 V21",
            "shader-studio" or "new-shader" => "LightIcon",
            "logic-studio" => "ObjectsIcon",
            "campaign-studio" => "WorldIcon",
            "blank-project" => "NewIcon",
            "blank-sdk" or "scripts" or "runtime-lua" or "choose-cpp-language-server"
                or "help-scripts" or nameof(PlatformMenu) or "platform-mode" => "CodeIcon",
            "newCameraGuest" => "M2 7 H6 L8 4 H15 L17 7 H22 V20 H2 Z M16 13 A4 4 0 1 1 8 13 A4 4 0 1 1 16 13",
            "newJetpackGuest" => "M5 16 H2 V7 L5 3 8 7 V16 H5 M16 16 V7 L19 3 22 7 V16 Z M8 10 H16 M5 19 V22 M19 19 V22",
            "newDashboardGuest" or "overview" or "hud-designer" or "edit-value-form" => "OverviewIcon",
            "mobility-studio" or "newCoupeGuest" => "M3 11 L6 4 H18 L21 11 V18 H3 Z M3 11 H21 M5 18 V21 M19 18 V21 M6 14 H8 M16 14 H18",
            "Ctrl+Z" => "UndoIcon",
            "Ctrl+Y" => "RedoIcon",
            "Ctrl+C" => "CopyIcon",
            "Ctrl+X" => "M7 15 L20 3 M7 9 L20 21 M8 6 A3 3 0 1 1 2 6 A3 3 0 1 1 8 6 M8 18 A3 3 0 1 1 2 18 A3 3 0 1 1 8 18",
            "Ctrl+V" => "PasteIcon",
            "Ctrl+A" => "SelectIcon",
            "Del" => "M3 6 H21 M6 6 L7 21 H17 L18 6 M9 6 V3 H15 V6 M10 10 V17 M14 10 V17",
            "home" => "M2 11 L12 3 22 11 M5 9 V21 H10 V15 H14 V21 H19 V9",
            "assets" or nameof(ToolModels) or "help-models" => "MeshIcon",
            "inspect-wasm" => "CodeIcon",
            "focus-editor" => "ViewportIcon",
            "commands" or "Ctrl+K" or "Ctrl+F" or nameof(DevInspectMenu) => "SearchIcon",
            nameof(DevReloadMenu) => "M21 10 A9 9 0 1 0 19 18 M21 4 V10 H15 M10 8 L15 12 10 16 Z",
            "import" or "buildToLibrary" => ImportShape,
            "characters" or "player-model" => "CharacterIcon",
            "textures" or "choose-image-editor" => "TextureIcon",
            nameof(ToolGameplay) or "help-gadgets" => "LightIcon",
            "stock-gadget" => "M3 7 H21 V20 H3 Z M8 7 V3 H16 V7 M3 12 H21 M12 11 V14",
            "custom-gadgets" => "M3 7 H21 V20 H3 Z M8 7 V3 H16 V7 M9 13 H15 M12 10 V16",
            nameof(HudMessagePresetMenu) => "M3 3 H21 V16 H10 L5 21 V16 H3 Z M7 8 H17 M7 12 H13",
            "guestDependencies" => "M9 14 L15 8 M9 10 L5 14 A4 4 0 0 0 11 20 L15 16 M15 14 L19 10 A4 4 0 0 0 13 4 L9 8",
            "buildGuest" or "native-build" => HammerShape,
            "cancelGuest" or "lua-debug-stop" => "StopIcon",
            "playtest" or "native-test" or "lua-debug-start" or "lua-debug-continue" => "PlayIcon",
            "playtest-test-world" => "M3 5 H21 V19 H3 Z M10 8 L16 12 10 16 Z",
            "validate" or "check-guest-tools" => "M4 3 H20 V21 H4 Z M7 12 L11 16 17 9",
            "lua-debug-breakpoint" => BreakpointShape,
            "lua-debug-step" => "M5 4 L15 12 5 20 Z M19 4 V20",
            "game-settings" or nameof(ExternalSettings) or "native-configure" => SlidersShape,
            nameof(AppearanceSettings) or "default-font" => FontShape,
            "smaller" => "M2 20 L8 4 14 20 M5 14 H11 M15 8 H22",
            "larger" => "M2 20 L8 4 14 20 M5 14 H11 M15 8 H22 M18.5 4.5 V11.5",
            nameof(LanguageSettings) or "language-nl" or "language-en" => GlobeShape,
            nameof(GettingStartedMenu) or "help-api" => "BookIcon",
            _ when item.Header is "Game API…" => "CodeIcon",
            _ when item.Header is "Modelbouwer…" or "Model Builder…" => "MeshIcon",
            _ when item.Header is "Alles in beeld" or "Frame all" => "FrameIcon",
            _ when current is "scene" or "docs" => "CopyIcon",
            _ => "DocumentIcon"
        };
    }
}
