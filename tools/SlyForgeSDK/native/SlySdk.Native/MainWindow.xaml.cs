using System.Collections.ObjectModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using System.Xml;
using HelixToolkit.Wpf;
using ICSharpCode.AvalonEdit.Highlighting;
using ICSharpCode.AvalonEdit.Highlighting.Xshd;
using Microsoft.Win32;
using MoonSharp.Interpreter;

namespace SlySdk.Native;

public partial class MainWindow : Window
{
    private const string ScenePath = "data/NativeScene.json";
    private const string TextureMapPath = "data/NativeTexturePack.json";
    private static readonly string Local = SafeHouseInstallations.StudioData;
    private static readonly string Assets = Path.Combine(AppContext.BaseDirectory, "Assets");
    private readonly PreferencesStore preferences = new(Local);
    private static readonly string[] ScriptFiles = ["scripts/Mission.lua", "scripts/Preload.lua", "data/Mission.json"];
    private readonly List<SceneItem> scene = [];
    private readonly Dictionary<string, string> textureMappings = new(StringComparer.OrdinalIgnoreCase);
    private readonly List<BrowserItem> browser = [];
    private readonly Dictionary<Model3D, SceneItem> hitObjects = [];
    private readonly Dictionary<SceneItem, Model3DGroup> renderGroups = [];
    private readonly Dictionary<string, IReadOnlyList<GltfModels.Part>> shapes = new(StringComparer.Ordinal);
    private readonly Stack<SceneChange> undo = [];
    private readonly Stack<SceneChange> redo = [];
    private readonly Dictionary<string, ImageSource> thumbnails = new(StringComparer.OrdinalIgnoreCase);
    private readonly Brush checker = MakeChecker();
    private readonly IHighlightingDefinition lua;
    private readonly IHighlightingDefinition splice;
    private readonly IHighlightingDefinition jsonHighlighting;
    private readonly IHighlightingDefinition cppHighlighting;
    private readonly IHighlightingDefinition glslHighlighting;
    private readonly ViewportGizmo gizmo;
    private readonly UiLocalization localization;
    private Settings settings;
    private ProjectArchive? project;
    private string? projectPath, sourcePath;
    private SceneItem? selected;
    private Placement? displayedPlacement;
    private BitmapSource? texture;
    private BrowserItem? textureAsset;
    private string current = "home";
    private string? uiLanguage;
    private bool ready, loadingCode, selecting, updatingProjectTree;

    public MainWindow()
    {
        InitializeComponent();
        OverviewPane.ActionRequested += Run;
        OutputPane.WorldRequested += () => InspectTestWorld(this, new RoutedEventArgs());
        OutputPane.CameraRequested += PreviewTestCamera;
        OutputPane.CameraResetRequested += () => cameraReset?.Cancel();
        OutputPane.LocationRequested += location => Try(() =>
        {
            if (projectSession != location.ProjectSession
                || (IsCheckoutSource(location.File) ? ResolveCheckoutSource(location.File) is null
                    : !SdkHeaders.Is(location.File) && project?.Entries.ContainsKey(location.File) != true)) return;
            OpenText(location.File);
            EditorJump(location.Line);
        });
        ScriptGraphPane.JumpRequested += EditorJump;
        ScriptGraphPane.ActiveFunctionChanged += SelectCaretFunction;
        InitializeLuaDebugger();
        localization = new UiLocalization(Shell);
        var assembly = typeof(MainWindow).Assembly;
        var version = assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion.Split('+')[0]
            ?? assembly.GetName().Version!.ToString(3);
        WelcomeVersion.Text = $"v{version}" + (SafeHouseInstallations.PairedRoot is null ? "" : " · Portable");
        SdkVersion.Text = $"SlyForge Studio {WelcomeVersion.Text}";
        Title = SdkVersion.Text;
        gizmo = new ViewportGizmo(Viewport);
        lua = LoadHighlighting("Lua.xshd");
        splice = LoadHighlighting("Splice.xshd");
        jsonHighlighting = LoadHighlighting("Json.xshd");
        cppHighlighting = LoadHighlighting("Cpp.xshd");
        glslHighlighting = LoadHighlighting("Glsl.xshd");
        settings = LoadSettings();
        if (IsSmokeTest())
        {
            ShowActivated = false;
            ShowInTaskbar = false;
            if (Environment.GetCommandLineArgs().Contains("--smoke-character-grid")) ConfigureCharacterGridSmoke();
        }
        SourceInitialized += (_, _) =>
        {
            var handle = new WindowInteropHelper(this).Handle;
            int enabled = 1;
            DwmSetWindowAttribute(handle, 20, ref enabled, sizeof(int));
            FitStartupWindow(handle);
        };
        PreviewKeyDown += (_, e) =>
        {
            if (EditorGame.HandleShortcut(e)) return;
            if (HandleExplorerFind(e)) return;
            if (HandleShaderShortcut(e)) return;
            if (TrySceneShortcut(e.Key, Keyboard.Modifiers, e.OriginalSource as DependencyObject, e.IsRepeat))
            {
                e.Handled = true;
                return;
            }
            if (TryToolbarShortcut(e)) return;
            if (TryShellShortcut(e)) return;
            if (Keyboard.Modifiers == ModifierKeys.None && CanFocusEditor
                && restoreWorkspaceLayout is not null && e.Key == Key.Escape)
            {
                e.Handled = true;
                ToggleEditorFocus();
                return;
            }
            if (e.Key == Key.Escape && CompactSourceSearch && current == "scripts" && BrowserDock.IsKeyboardFocusWithin)
            {
                SetGuestSearch(false);
                e.Handled = true;
                return;
            }
            if (Keyboard.Modifiers == ModifierKeys.None && TryLuaDebuggerKey(e.Key))
            {
                e.Handled = true;
                return;
            }
            if (Keyboard.Modifiers != ModifierKeys.Control) return;
            if (e.Key == Key.F && (InAssetLibrary || current is "worlds" or "scripts" or "docs"))
            {
                if (current == "worlds" && WorldChooser.IsVisible && LevelChooserFilter.IsEnabled)
                {
                    LevelChooserFilter.Focus();
                    LevelChooserFilter.SelectAll();
                    e.Handled = true;
                    return;
                }
                if (current == "worlds" && LiveWorldVisible && nativeWorldSession is { Ready: true })
                {
                    OpenWorldOutliner();
                    e.Handled = true;
                    return;
                }
                if (restoreWorkspaceLayout is not null) ToggleEditorFocus();
                if (CompactSourceSearch && current=="scripts") SetGuestSearch(true);
                var search = current == "worlds" && !showingWorldMap ? WorldObjectQuery : BrowserQuery;
                search.Focus();
                search.SelectAll();
                e.Handled = true;
                return;
            }
        };
        CodeEditor.TextArea.Caret.PositionChanged += (_, _) =>
        {
            var caret = CodeEditor.TextArea.Caret;
            CodePosition.Text = $"Ln {caret.Line}, Col {caret.Column}   UTF-8";
            if (current == "scripts" && !loadingCode) ScriptGraphPane.SelectLine(caret.Line);
        };
        CodeEditor.Options.HighlightCurrentLine = true;
        CodeEditor.TextArea.TextView.CurrentLineBackground = (Brush)FindResource("Selected");
        CodeEditor.TextArea.TextView.CurrentLineBorder = null;
        _ = new ScriptCompletion(CodeEditor, () => sourcePath is { } path && !IsLuaSource(path),
            () => settings.Language == "en", () => sourcePath == SafeHouseLuaMods.ProjectSource,
            () => !IsSpliceDocument && sourcePath is { } path && !GuestShaders.Source(path) && !IsNativeSource(path) && !IsCheckoutSource(path) && !IsRuntimeReference(path) && !SdkHeaders.Is(path),
            luaSources: () => project is { } archive
                ? ProjectScriptPaths().Where(IsLuaSource).Select(path => (path, archive.ReadText(path))) : [],
            currentPath: () => sourcePath,
            goToDefinition: (path, line) => { OpenText(path); EditorJump(line); });
        InitializeCppAssistance();
        InitializeRecovery();
        InitializeWorkspaceLayouts();
        InitializeShaderStage();
        ShaderPreview.GameSource = () => (activeInstallation, activeWorld, playtestRunning || rayCheck != null);
        ShaderBackend.SelectionChanged += (_, _) => { if (ShaderEditing) UpdateRayPanel(); };
        Closed += (_, _) => CancelShaderCheck();
        Closed += (_, _) => lutPanel?.Reading?.Cancel();
        Closed += (_, _) => CancelShaderImages();
        AssetCategories.SizeChanged += (_, _) => FitAssetButtons();
        GalleryButtons.SizeChanged += (_, _) => FitAssetButtons();
        Closing += CloseAfterWorldEditor;
        Closed += (_, _) => { textureInventoryRequest?.Cancel(); vehicleTileRequest?.Cancel(); scriptPreviewRequest?.Cancel(); nativeBuildCancellation?.Cancel(); StopNativeWorld(); };
        ready = true;
        ApplyPreferences();
        RefreshHome();
        InitializeMenuIcons();
        Log(T("SlyForge Studio is klaar.", "SlyForge Studio is ready."));
        Loaded += async (_, _) =>
        {
            Try(RefreshInstallations);
            var args = Environment.GetCommandLineArgs().Skip(1).ToArray();
            if (Array.FindIndex(args, IsSmokeArgument) is var index
                && index >= 0 && args.Length > index + 1)
            {
                var output = args[index + 1];
                Directory.CreateDirectory(output);
                try
                {
                    var profileIndex = Array.IndexOf(args, "--smoke-game-profile");
                    if (profileIndex >= 0)
                    {
                        installedGames = SafeHouseInstallations.PreferBundledRuntime(SafeHouseInstallations.DiscoverProfile(args[profileIndex + 1], null));
                        var game = installedGames.FirstOrDefault()
                            ?? throw new InvalidOperationException("The selected smoke profile has no installed Sly 3 data.");
                        UseInstallation(game);
                    }
                    switch (args[index])
                    {
                        case "--smoke-shader-studio": await SmokeShaderStudio(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-shader-ray": await SmokeShaderRay(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-shader-f5": await SmokeShaderF5(output, args[index + 2], args[index + 3],
                            args.Skip(index + 4).Contains("--live-glsl"), args.Skip(index + 4).Contains("--pipeline-v2"),
                            args.Skip(index + 4).Contains("--save-capture"), args.Skip(index + 4).Contains("--points"),
                            args.Skip(index + 4).Contains("--ray-query")); break;
                        case "--smoke-shader-replay": await SmokeShaderReplay(output, args[index + 2]); break;
                        case "--smoke-shader-position": await SmokeShaderPosition(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-studio-assistant": await SmokeAssistant(output); break;
                        case "--smoke-shader-cinematic": await SmokeCinematicExample(output); break;
                        case "--smoke-shader-stage": await SmokeShaderStage(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-shader-explorer": await SmokeShaderExplorer(output); break;
                        case "--smoke-shader-images": await SmokeShaderImages(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-shader-lut": await SmokeShaderLut(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-shader-capture": await SmokeShaderCapture(output, args[index + 2]); break;
                        case "--smoke-shader-v2": await SmokeShaderPipeline(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-shader-lights": await SmokeShaderLights(output, args[index + 2]); break;
                        case "--smoke-shader-shadows": await SmokeShaderShadows(output, args.Skip(index + 2).ToArray()); break;
                        case "--smoke-mesh-access-v1": SmokeMeshAccess(Path.Combine(AppContext.BaseDirectory, "Samples"),output); break;
                        case "--smoke-model-library-v1": await SmokeModelLibrary(output); break;
                        case "--smoke-vehicle-hud-v1": await SmokeVehicleHud(output); break;
                        case "--smoke-model-inspector-v1": await ModelBuilderWindow.SmokeModelInspector(this, output); break;
                        case "--smoke-level-clips-v1": await SmokeLevelClips(output); break;
                        case "--smoke-atmosphere-v1": await SmokeAtmosphere(output); break;
                        case "--smoke-water-light": await SmokeWaterLight(output,args.Skip(index+2).ToArray()); break;
                        case "--smoke-level-shell-v1": await SmokeLevelShell(output); break;
                        case "--smoke-handbook": await SmokeHandbook(Path.GetFullPath(output)); break;
                        case "--smoke-component-wizard-v2": await SmokeComponentWizardV2(output); break;
                        case "--smoke-rig-sources": await SmokeRigSources(output); break;
                        case "--smoke-rig-sources-game": await SmokeRigSourcesGame(output, args[index + 2]); break;
                        case "--smoke-mobility": SmokeMobilityStudio(output); break;
                        case "--smoke-explorer-workbench": await SmokeExplorerWorkbench(output); break;
                        case "--smoke-rig-drag": await SmokeRigDrag(output); break;
                        case "--smoke-source-inventory": await SmokeSourceInventory(output, args); break;
                        case "--smoke-blender-builder": await SmokeBlenderBuilder(output); break;
                        case "--smoke-mesh-browser-v2": await SmokeMeshBrowserV2(output); break;
                        case "--smoke-level-picker": await SmokeLevelPicker(output); break;
                        case "--smoke-mod-library-locations": await SmokeModLibraryLocations(output); break;
                        case "--smoke-animation-catalog": await SmokeAnimationCatalog(output); break;
                        case "--smoke-motion-other":
                            var motionGame = installedGames.First(g => g.Region.Equals(args[index + 2], StringComparison.OrdinalIgnoreCase));
                            await AnimationOther.Smoke(motionGame, output);
                            await AnimationOtherWindow.SmokeUi(motionGame, output, motionGame.Region.Equals("USA", StringComparison.OrdinalIgnoreCase));
                            break;
                        case "--smoke-project-steps": await SmokeProjectSteps(Path.GetFullPath(output)); break;
                        case "--smoke-campaign": await SmokeCampaign(output); break;
                        case "--smoke-universal-home": await SmokeUniversalHome(output); break;
                        case "--smoke-bentley-routes": await SmokeBentleyRoutes(output); break;
                        case "--smoke-texture-conflict": await SmokeTextureConflict(output); break;
                        case "--smoke-scene-tree-contract": SmokeSceneTreeContract(output); break;
                        case "--smoke-logic-backend": await LogicSmoke.Run(output); break;
                        case "--smoke-logic-studio": await SmokeLogicStudio(output, false); break;
                        case "--smoke-logic-guest": await SmokeLogicStudio(output, true); break;
                        case "--smoke-rig-span": await SmokeRigSpan(output,args[index + 2],args[index + 3],args[index + 4],args[index + 5]); break;
                        case "--smoke-logic-vehicle": SmokeLogicVehicle(output); break;
                        case "--smoke-library-solo": await SmokeSoloLibrary(output, args[index+2], args[index+3]); break;
                        case "--smoke-editor-input": await SmokeEditorPlayInput(output,args); break;
                        case "--smoke-model-blank-v1": await SmokeBlankModelBuilder(output); break;
                        case "--smoke-editor-play": await SmokeEditorPlay(output,args); break;
                        case "--smoke-actor-v1": await SmokeActorV1(output); break;
                        case "--smoke-ide-v1": await SmokeIdeV1(output); break;
                        case "--smoke-components-v1": await SmokeComponentsV1(output); break;
                        case "--smoke-live-v1": await SmokeLiveV1(output); break;
                        case "--smoke-runtime-v1": await SmokeRuntimeV1(output); break;
                        case "--smoke-release-v1": await SmokeReleaseV1(output); break;
                        case "--smoke-workbench-v1": await SmokeWorkbenchV1(output); break;
                        case "--smoke-level-v1": await SmokeLevelV1(output); break;
                        case "--smoke-model-studio": await SmokeModelStudio(output); break;
                        case "--smoke-rig-v1": await SmokeRigV1(output); break;
                        case "--smoke-viewport": await SmokeViewport(output); break;
                        case "--smoke-model-recovery": await SmokeModelRecovery(output); break;
                        case "--smoke-external-changes": await SmokeExternalChanges(output); break;
                        case "--smoke-gadget-code": await SmokeGadgetCode(Path.GetFullPath(output)); break;
                        case "--smoke-linked-models": await SmokeLinkedVehicles(Path.GetFullPath(output)); break;
                        case "--smoke-linked-assets": await SmokeLinkedVehicleAssets(Path.GetFullPath(output)); break;
                        case "--smoke-runtime-catalog": await SmokeRuntimeCatalog(Path.GetFullPath(output)); break;
                        case "--smoke-bundled-samples": await SmokeBundledSamples(Path.GetFullPath(output)); break;
                        case "--smoke-game-samples": await SmokeGameSamples(Path.GetFullPath(output)); break;
                        case "--smoke-gadget-samples": await SmokeGadgetSamples(Path.GetFullPath(output)); break;
                        case "--smoke-c-guest": await SmokeCGuest(Path.GetFullPath(output), args[index + 2]); break;
                        case "--smoke-shortcuts": await SmokeShortcuts(output); break;
                        case "--smoke-layouts": await SmokeLayouts(output); break;
                        case "--smoke-prefabs": await SmokePrefabs(output); break;
                        case "--smoke-breakable": await SmokeBreakable(Path.GetFullPath(output)); break;
                        case "--smoke-scene-context": await SmokeSceneContext(Path.GetFullPath(output)); break;
                        case "--smoke-guest-level": await SmokeGuestLevel(Path.GetFullPath(output), args[index + 2]); break;
                        case "--smoke-world-recovery": await SmokeWorldRecovery(output); break;
                        case "--smoke-recovery-writer": await SmokeRecoveryWriter(Path.GetFullPath(output), args[index + 2] == "guest"); break;
                        case "--smoke-recovery": await SmokeRecovery(Path.GetFullPath(output)); break;
                        case "--smoke-scene-tools": await SmokeSceneTools(output, args[index+2]); break;
                        case "--smoke-navigation": await SmokeWorkspaceNavigation(output, args.ElementAtOrDefault(index+2)); break;
                        case "--smoke-world-edits": await SmokeWorldEdits(output); break;
                        case "--smoke-world-meshes":
                            await SmokeWorldMeshes(output, args.Skip(index + 2).FirstOrDefault());
                            break;
                        case "--smoke-rig": await SmokeRig(output); break;
                        case "--smoke-character-variants": await SmokeCharacterVariants(output); break;
                        case "--smoke-assets": await SmokeAssets(output); break;
                        case "--smoke-model-textures": await SmokeModelTextures(output); break;
                        case "--smoke-texture-adjustments": await SmokeTextureAdjustments(Path.GetFullPath(output)); break;
                        case "--smoke-texturepack": await SmokeTexturePack(output); break;
                        case "--smoke-script-panels": await SmokeScriptPanels(output); break;
                        case "--smoke-splice": await SmokeOriginalSplice(output, args[index + 2], args[index + 3]); break;
                        case "--smoke-splice-symbols": await SmokeOriginalSplice(output, args[index + 2], args[index + 3], symbolsOnly: true); break;
                        case "--smoke-native-world-snapshot": await SmokeNativeWorldSnapshot(output, args[index + 2], args[index + 3], args[index + 4]); break;
                        case "--smoke-native-world-view": await SmokeNativeWorldView(output, args[index + 2]); break;
                        case "--smoke-project-creation": await SmokeProjectCreation(output); break;
                        case "--smoke-examples-v2": await SmokeExamplesV2(Path.GetFullPath(output)); break;
                        case "--smoke-beginner-examples": await SmokeBeginnerExamples(output); break;
                        case "--smoke-hello-world": await SmokeHelloWorld(output); break;
                        case "--smoke-guest-library-play":
                            installedGames = [SafeHouseInstallations.Parse(args[index + 4])];
                            await SmokeGuestLibraryUI(output, args[index + 2], args[index + 3], play: true);
                            break;
                        case "--smoke-live-camera":
                        case "--smoke-live-view":
                            await SmokeDependencyF5(output, args[index + 2], args[index + 3], inspect:true,
                                cameraPreview:args[index] == "--smoke-live-camera");
                            if (liveView != null || activePlayWindow != null || inspectorBusy)
                                throw new InvalidOperationException("Game view outlived its test.");
                            break;
                        case "--smoke-dev-inspect": await SmokeDependencyF5(output, args[index + 2], args[index + 3], inspect:true); break;
                        case "--smoke-dev-camera": await SmokeDependencyF5(output, args[index + 2], args[index + 3], inspect:true, cameraPreview:true); break;
                        case "--smoke-dev-reload": await SmokeLiveTest(output, args[index + 2]); break;
                        case "--smoke-free-roam": await SmokeFreeRoam(output, args[index + 2], args[index + 3], args[index + 4]); break;
                        case "--smoke-dependency-f5": await SmokeDependencyF5(output, args[index + 2], args[index + 3], args.ElementAtOrDefault(index+4)); break;
                        case "--smoke-guest-dependencies": await SmokeGuestDependencies(output, args[index + 2], args.ElementAtOrDefault(index + 3)); break;
                        case "--smoke-guest-library-ui": await SmokeGuestLibraryUI(output, args[index + 2], args[index + 3]); break;
                        case "--smoke-behavior-projects": await SmokeBehaviorProjects(output, args[index + 2], args[index + 3]); break;
                        case "--smoke-platform-mode": await SmokePlatformMode(output); break;
                        case "--smoke-alpha-projects": await SmokeAlphaProjects(output, args[index+2]); break;
                        case "--smoke-character-grid": await SmokeCharacterGrid(output); break;
                        case "--smoke-model-bindings": await SmokeModelBindings(output); break;
                        case "--smoke-cpp-editing": await SmokeCppEditing(output); break;
                        case "--smoke-guest-project": await GuestSmoke(output); break;
                        case "--smoke-native-source":
                            await SmokeNativeSource(output, args[index + 2], args.Contains("--smoke-native-edit-fixture"));
                            break;
                        case "--smoke-explorer": await SmokeExplorer(output); break;
                        case "--smoke-project-browser": await SmokeProjectBrowser(output); break;
                        case "--smoke-explorer-class": await SmokeExplorerClass(output); break;
                        case "--smoke-permission-hints": await SmokePermissionHints(output); break;
                        case "--smoke-authoring": await SmokeAuthoringNavigation(output); break;
                        case "--smoke-stock-gadget": await SmokeStockGadgetTuning(output); break;
                        case "--smoke-custom-gadgets":
                            var audioMarkerIndex = Array.IndexOf(args, "--smoke-gadget-wav-directory");
                            await SmokeCustomGadgets(output, audioMarkerIndex < 0 ? null : args[audioMarkerIndex + 1]);
                            break;
                        case "--smoke-jetpack-workspace": await SmokeJetpackWorkspace(output); break;
                        case "--smoke-value-forms": SmokeModValueForms(output); break;
                        case "--smoke-jetpack-walkthrough": await SmokeJetpackWalkthrough(output, args[index + 2], args[index + 3]); break;
                        case "--smoke-rig-playtest": await SmokeRigPlaytest(output, args[index + 2], args[index + 3]); break;
                        case "--smoke-player-model": await SmokePlayerModel(output, args[index + 2], args[index + 3]); break;
                        case "--smoke-lua-mod":
                            await SmokeLuaMod(output, args[index + 2], args[index + 3]);
                            break;
                        case "--smoke-lua-debugger":
                            await SmokeLuaDebugger(output, args[index + 2]);
                            break;
                        case "--smoke-workbench":
                            await SmokeWorkbench(output, args.Skip(index + 2).FirstOrDefault());
                            break;
                        default: await Smoke(output); break;
                    }
                    modified = false;
                    Application.Current.Shutdown(0);
                }
                catch (Exception issue) { File.WriteAllText(Path.Combine(output, "smoke-error.txt"), issue.ToString()); modified = false; Application.Current.Shutdown(1); }
            }
            else Try(() => OpenAtStartup(args.FirstOrDefault(value => value.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase))));
        };
    }

    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(nint window, int attribute, ref int value, int size);

    [DllImport("user32.dll")]
    private static extern nint MonitorFromWindow(nint window, uint flags);

    [DllImport("user32.dll", EntryPoint = "GetMonitorInfoW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetMonitorInfo(nint monitor, ref MonitorInfo info);

    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorInfo
    {
        public int Size;
        public int MonitorLeft, MonitorTop, MonitorRight, MonitorBottom;
        public int WorkLeft, WorkTop, WorkRight, WorkBottom;
        public int Flags;
    }

    private void FitStartupWindow(nint handle)
    {
        const uint nearestMonitor = 2;
        var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        if (!GetMonitorInfo(MonitorFromWindow(handle, nearestMonitor), ref info)) return;

        var dpi = VisualTreeHelper.GetDpi(this);
        var workWidth = Math.Max(1, (info.WorkRight - info.WorkLeft) / dpi.DpiScaleX - 12);
        var workHeight = Math.Max(1, (info.WorkBottom - info.WorkTop) / dpi.DpiScaleY - 12);
        MinWidth = Math.Min(MinWidth, workWidth);
        MinHeight = Math.Min(MinHeight, workHeight);
        Width = Math.Min(Width, workWidth);
        Height = Math.Min(Height, workHeight);
    }

    private void Command(object sender, RoutedEventArgs args)
    {
        if (sender is FrameworkElement { Tag: string action }) Run(action);
    }

    private void Run(string action) => Try(() =>
    {
        if (EditorGame.IsPlaying) return;
        if (TryDevelopmentAction(action) || TryGuestAction(action)) return;
        if (!platformDeveloperMode && (action.StartsWith("native-", StringComparison.Ordinal)
            || action is "jetpack-engine" or "vehicle-engine" or "help-gadget-runtime")) return;
        switch (action)
        {
            case "explorer-api": OpenGameApi(this, new RoutedEventArgs()); break;
            case "shader-lab": OpenShaderLab(); break;
            case "shader-studio": OpenShaderWorkspace(); break;
            case "new-shader": OpenQuickStart(QuickGoal.Shader); break;
            case "blank-sdk": OpenQuickStart(QuickGoal.Code); break;
            case "blank-project": OpenQuickStart(QuickGoal.Blank); break;
            case "mobility-studio": OpenMobilityStudio(); break;
            case "logic-studio": OpenLogicStudio(); break;
            case "campaign-studio": OpenCampaignStudio(); break;
            case "shader-project": OpenText(GuestShaders.Fragment); break;
            case "guestDependencies": EditGuestDependencies(); break;
            case "guestLibrary": OpenGuestLibrary(); break;
            case "platform-mode": TogglePlatformMode(); break;
            case "newJetpackGuest": ImportBehaviorProject("jetpack", "Survey Jetpack"); break;
            case "newDashboardGuest": ImportBehaviorProject("dashboard", "Jetpack Dashboard"); break;
            case "newCoupeGuest": ImportBehaviorProject("coupe", "Canal Coupe"); break;
            case "behavior-model": OpenBehaviorModel(); break;
            case "home": Show("home"); SetHubPage("start"); break;
            case "resume": Show(lastWorkspace); break;
            case "recover": OfferRecovery(null, automatic:false); break;
            case "recover-model":
                if (!OfferModelRecovery()) Log(T("Geen model om te herstellen.", "No model to recover."));
                break;
            case "save-copy": SaveProjectCopy(); break;
            case "disk-change": ResolveDiskChange(); break;
            case "recent": Show("home"); SetHubPage("projects"); break;
            case "game-settings": Show("home"); SetHubPage("game"); break;
            case "blender-studio": OpenBlenderStudio_Click(this, new RoutedEventArgs()); break;
            case "pick-level": PickLevel(); break;
            case "level-design-new": NewDesignedLevel(); break;
            case "level-design-edit": EditDesignedLevel(); break;
            case "guest-level-copy": _ = NewGuestLevelCopy(); break;
            case "shortcuts": EditShortcuts(); break;
            case "layouts": ShowLayoutPicker(this, new RoutedEventArgs()); break;
            case "commands": FindWorkspaceCommand(); break;
            case "builder": OpenModelBuilder(this, new RoutedEventArgs()); break;
            case "overview": Show("overview"); break;
            case "metadata": EditProjectMetadata(); break;
            case "new": NewProject(); break;
            case "open":
                if (OpenFile(T("Sly SDK-project of mod", "Sly SDK project or mod"),
                    T("Sly-projecten|*.slyn;*.sly3mod;*.zip", "Sly projects|*.slyn;*.sly3mod;*.zip")) is string file && ConfirmClose()) Open(file);
                break;
            case "save":
                SyncNativeAtmosphere();
                if (platformDeveloperMode && current == "scripts" && IsCheckoutSource(sourcePath)) SaveCurrentCheckoutSource();
                else if (nativeWorldSession is { Ready: true, Dirty: true }) CompleteNativeWorldAction("save");
                else Save(false);
                break;
            case "export":
                SyncNativeAtmosphere();
                if (nativeWorldSession is { Ready: true, Dirty: true }) CompleteNativeWorldAction("export");
                else if (IsJetpackProject) ExportJetpackMod();
                else if (HasLuaMod) ExportLuaMod();
                else if (ExportsDesignedLevel) ExportDesignedLevel();
                else if (HasGadgetEdits || HasCustomGadgetEdits || HasPlayerModelEdit || HasVehicleAppearance || worldEdits.Count > 0 || HasSpliceEdits
                    || SafeHouseNativeWorldProject.HasSaved(project) || SafeHouseNativeWorldProject.HasAtmosphere(project)) ExportWorldMod();
                else if (textureMappings.Count > 0) ExportTexturePack();
                else Save(true);
                break;
            case "runtime-lua": OpenLuaModStarter(); break;
            case "stock-gadget": OpenStockGadgets(); break;
            case "custom-gadgets": EditJetpackSettings(); break;
            case "game-samples": OpenGameSamples(); break;
            case "mod-examples": OpenBeginnerExamples(); break;
            case "jetpack-json": OpenJetpackDefinition(); break;
            case "jetpack-engine": OpenJetpackEngine(); break;
            case "native-open": BrowseNativeSource(); break;
            case "native-save": SaveCurrentCheckoutSource(); break;
            case "native-build-settings": ChooseNativeBuildDirectory(); break;
            case "native-configure": _ = ConfigureNativeCheckout(openJetpack: IsJetpackProject); break;
            case "native-build": _ = CompileNativeSource(); break;
            case "native-test":
                if (File.Exists(builtRuntime)) StartPlaytest(runtimeOverride: builtRuntime, runtimeDependencyDirectories: builtRuntimeDependencies);
                break;
            case "value-form":
                OpenModValueForm(current == "scripts" ? sourcePath : ProjectScriptPaths().FirstOrDefault(SafeHouseGadgetDefinitions.IsSource));
                break;
            case "edit-value-form": EditModValueForm(); break;
            case "jetpack-settings-current":
                if (sourcePath is { } gadgetSource && SafeHouseGadgetDefinitions.IsSource(gadgetSource))
                    EditJetpackSettings(Path.GetFileNameWithoutExtension(gadgetSource));
                break;
            case "jetpack-sly": _ = OpenJetpackSly(); break;
            case "player-model": OpenPlayerModel(); break;
            case "vehicle-model": OpenVehicleModel(); break;
            case "vehicle-settings": OpenVehicleSettings(); break;
            case "vehicle-engine": OpenVehicleEngine(); break;
            case "export-sdk-project": Save(true); break;
            case "scene": case "assets": case "textures": case "scripts": case "docs": case "worlds": Show(action); break;
            case "characters":
                if (current != "assets") Show("assets");
                AssetSource.SelectedIndex = 2;
                break;
            case "help-worlds": OpenHelpChapter("Worlds"); break;
            case "help-api": OpenHelpChapter("API"); break;
            case "help-models": OpenHelpChapter("Models"); break;
            case "help-scripts": OpenHelpChapter("Scripts"); break;
            case "help-gadgets": OpenHelpChapter("Gadgets"); break;
            case "help-gadget-runtime": OpenHelpChapter("GadgetRuntime"); break;
            case "mission": OpenText(ScriptFiles[0]); break;
            case "preload": OpenText(ScriptFiles[1]); break;
            case "json": OpenText(ScriptFiles[2]); break;
            case "import-script": ImportScript(); break;
            case "copy": CopyExample(); break;
            case "snippet":
                if (!CodeEditor.IsReadOnly)
                {
                    var template = sourcePath is { } path && !IsLuaSource(path)
                        ? "\"objective\": { \"id\": \"arrival\", \"complete\": false }"
                        : "\nlocal function on_event(context)\n  return context\nend\n";
                    CodeEditor.Document.Insert(CodeEditor.CaretOffset, template);
                }
                CodeEditor.Focus(); break;
            case "import": ImportModel(); break;
            case "add": AddSelectedAsset(); break;
            case "frame": FitModels(); break;
            case "transform": ApplyTransform(); break;
            case "position": if (selected is not null) XPos.Focus(); break;
            case "rotation": if (selected is not null) YRot.Focus(); break;
            case "scale": if (selected is not null) Size.Focus(); break;
            case "undo": case "redo":
                if (current == "worlds") TryNativeHistory(action);
                else if (current is "scene" or "scripts") ChangeHistory(action == "redo");
                break;
            case "validate": SyncNativeAtmosphere(); Validate(); break;
            case "playtest": RunPlaytestAction(); break;
            case "playtest-test-world": StartPlaytest(testWorld: true); break;
            case "lua-debug-start": StartLuaDebugger(); break;
            case "lua-debug-breakpoint": ToggleLuaBreakpoint(); break;
            case "lua-debug-continue": ResumeLuaDebugger(false); break;
            case "lua-debug-step": ResumeLuaDebugger(true); break;
            case "lua-debug-stop": CancelScriptPreview(); break;
            case "focus-editor": ToggleEditorFocus(); break;
            case "game-refresh": RefreshInstallations(); break;
            case "game-browse": BrowseInstallation(); break;
            case "world-live": Show("worlds"); ShowNativeWorldTab(); break;
            case "browse-worlds": BrowseWorlds(); break;
            case "level-scripts": OpenLevelScripts(); break;
            case "level-missions": OpenNativeMissionsWorkspace(); break;
            case "world-map":
                Show("worlds");
                ShowWorldTab(map: true);
                if (WorldPreviewImage.Source is null && worldRender is null) worldPreviewTask = LoadWorldPreview(force: false);
                break;
            case "world-objects": Show("worlds"); ShowWorldTab(map: false); break;
            case "world-preview-refresh": RefreshWorldPreview(); break;
            case "world-preview-edit": worldPreviewTask = LoadWorldPreview(force: true, withEdits: true); break;
            case "world-edit-move": QueueWorldMove(); break;
            case "world-edit-undo": RemoveLastWorldMove(); break;
            case "world-edit-export": Run("export"); break;
            case "smaller": ChangeScale(-1); break;
            case "larger": ChangeScale(1); break;
            case "default-font": settings.FontSize = 12; ApplyPreferences(); WriteSettings(); break;
            case "language-nl": case "language-en": settings.Language = action[^2..]; ApplyPreferences(); WriteSettings(); break;
            case "clear": OutputPane.Clear(); break;
            case "rgba": case "r": case "g": case "b": case "a": TextureChannel(action); break;
            case "choose-image-editor": ChooseImageEditor(); break;
            case "choose-cpp-language-server": ChooseCppLanguageServer(); break;
            case "texture-model": case "texture-mod": case "texture-game":
                if (current != "textures") Show("textures");
                AssetSource.SelectedIndex = action == "texture-model" ? ModelSource : action == "texture-mod" ? 0 : 1;
                break;
            case "texture-import": ImportTexture(); break;
            case "texture-edit": if (textureAsset is { } image) BeginTextureEdit(image); break;
            case "texture-apply": ApplySavedTexture(GetTextureEdit()); break;
            case "texture-page-back": PageGameTextures(-1); break;
            case "texture-page-next": PageGameTextures(1); break;
            case "asset-source-folder": ChoosePalMeshes(); break;
            case "texture-target": if (textureAsset is { } target) ChooseTextureTarget(target); break;
            case "texture-export": ExportTexturePack(); break;
            case "material-color": EditMaterialColor(); break;
            case "material-replace": ReplaceMaterialTexture(); break;
            case "material-edit":
                if (AssetTiles.SelectedItem is BrowserItem model && MaterialSwatches.SelectedItem is MaterialSwatch { Albedo: not null } material)
                    BeginTextureEdit(model, material);
                break;
            case "material-apply": ApplySavedTexture(GetMaterialEdit()); break;
            case "rig-link-pose":
                if (ActiveRigPose is { } modelForPose) OpenPlayerModel(modelForPose, fixedPose: true);
                break;
            case "rig-apply": ApplyRigJoint(); break;
            case "rig-export": ExportRigModel(); break;
            default:
                if (action.StartsWith(ScriptFileAction, StringComparison.Ordinal)) OpenText(action[ScriptFileAction.Length..]);
                break;
        }
    }, action is "validate" or "playtest" or "export" or "export-sdk-project" or "texture-export" or "world-edit-export");

    private bool InAssetLibrary => current is "assets" or "textures";

    private void Show(string page)
    {
        if (current == "worlds" && page == "worlds") return;
        var previousPage = current;
        if (InAssetLibrary && previousPage != page) StopGameBrowser();
        if (previousPage == "scripts" && page != "scripts") CancelShaderCheck();
        textureInventoryRequest?.Cancel();
        if (previousPage == "assets" && page == "textures" && AssetTiles.SelectedItem is BrowserItem { FromProject: true } mesh)
            textureModelPath = mesh.Value;
        if (previousPage == "assets" && page != "assets")
        {
            vehicleTileRequest?.Cancel();
            CancelLevelClips();
            SetRigTimelineSource(null);
        }
        var wasLibrary = InAssetLibrary;
        if (previousPage != page && restoreWorkspaceLayout is not null) ToggleEditorFocus();
        if (previousPage is "worlds" or "docs" || previousPage=="scripts" && Grid.GetColumn(PreviewDock)==2)
            RestoreWorldInspector();
        if (previousPage == "worlds") CancelWorldRender();
        gizmo.Detach();
        if (page == "home" && previousPage != "home") lastWorkspace = previousPage;
        current = page;
        if (previousPage == "scripts" && page != previousPage) LimitShaderConsole(false);
        if (previousPage == "assets" && page != "assets") RefreshPoseTarget();
        UpdateToolbarSelection();
        if (previousPage != page) LeaveWorkspaceLayout();
        SetScriptOutputLayout(page == "scripts");
        // The start page spans the output rows. Keep their splitter sizes for
        // the next workspace and avoid putting hidden controls in the tab order.
        if (previousPage == "home" || page == "home")
            OutputResize.Visibility = OutputWorkspace.Visibility = page == "home" ? Visibility.Collapsed : Visibility.Visible;
        Hub.Visibility = page == "home" ? Visibility.Visible : Visibility.Collapsed;
        Workspace.Visibility = page == "home" ? Visibility.Collapsed : Visibility.Visible;
        UpdateEditorFocusButton();
        if (previousPage == "overview" || page == "overview") SetOverviewLayout(page == "overview");
        if (page == "overview")
        {
            RefreshProjectOverview();
            SelectWorkspaceInTree(page);
            return;
        }
        if (previousPage == "overview" || wasLibrary != InAssetLibrary || (page == "docs") != (previousPage == "docs"))
        {
            BrowserColumn.Width = InAssetLibrary ? new GridLength(.78, GridUnitType.Star) : new GridLength(page == "docs" ? 247 : 184);
            PreviewColumn.Width = new GridLength(1, GridUnitType.Star);
        }
        if (page == "home") { RefreshHome(); return; }
        if (page == "docs")
        {
            Grid.SetColumnSpan(PreviewDock, 3);
            InspectorDock.Visibility = InspectorSplit.Visibility = Visibility.Collapsed;
        }
        SceneWorkspace.Visibility = page is "scene" or "assets" ? Visibility.Visible : Visibility.Collapsed;
        CharacterSourcePreview.Visibility = Visibility.Collapsed;
        TextureWorkspace.Visibility = page == "textures" ? Visibility.Visible : Visibility.Collapsed;
        WorldWorkspace.Visibility = page == "worlds" ? Visibility.Visible : Visibility.Collapsed;
        CodeWorkspace.Visibility = page is "scripts" or "docs" ? Visibility.Visible : Visibility.Collapsed;
        WorkspaceTabTitle.Visibility = page == "scripts" ? Visibility.Collapsed : Visibility.Visible;
        ScriptTabs.Visibility = page == "scripts" ? Visibility.Visible : Visibility.Collapsed;
        if (page=="scripts" && IsGuestProject) SetGuestSearch(false);
        AssetCategories.Visibility = AssetFooter.Visibility = AssetTiles.Visibility = InAssetLibrary ? Visibility.Visible : Visibility.Collapsed;
        BrowserRows.Visibility = InAssetLibrary || page == "scripts" ? Visibility.Collapsed : Visibility.Visible;
        ScriptFilesList.Visibility = ScriptResults.Visibility = page == "scripts" ? Visibility.Visible : Visibility.Collapsed;
        GalleryButtons.Visibility = InAssetLibrary ? Visibility.Visible : Visibility.Collapsed;
        GalleryImport.Visibility = GalleryAdd.Visibility = SurfacePreview.Visibility = page == "assets" ? Visibility.Visible : Visibility.Collapsed;
        ImportTextureButton.Visibility = page == "textures" ? Visibility.Visible : Visibility.Collapsed;
        AssetSourcePanel.Visibility = page == "assets" ? Visibility.Visible : Visibility.Collapsed;
        TextureSources.Visibility = page == "textures" ? Visibility.Visible : Visibility.Collapsed;
        if (InAssetLibrary && (previousPage != page || BrowsingOriginalCharacters))
        {
            selecting = true;
            var extension = page == "assets" ? ".glb" : ".png";
            var hasProjectAssets = project is { } archive && CountProjectAssets(archive, extension) > 0;
            AssetSource.SelectedIndex = page == "textures" && project is not null &&
                CountProjectAssets(project, ".glb") > 0 && (previousPage == "assets" || !hasProjectAssets)
                ? ModelSource : IsJetpackProject || hasProjectAssets ? 0 : 1;
            selecting = false;
        }
        GameTexturePages.Visibility = Visibility.Collapsed;
        gameTexturePage = 0;
        AssetEmpty.Visibility = Visibility.Collapsed;
        AssetInspector.Visibility = Visibility.Collapsed;
        UpdateRigPanel();
        AssetButtons.Visibility = page == "scene" ? Visibility.Visible : Visibility.Collapsed;
        UpdateLibraryLabels();
        WorkspaceTitle.Text = page switch
        {
            "assets" or "textures" => "Preview",
            "scripts" => "‹/›  Script Editor",
            "docs" => "≡  SDK.md",
            "worlds" => T("Wereldeditor", "Level editor"),
            _ => "◇  " + T("Scène-editor", "Scene editor")
        };
        selecting = true;
        BrowserQuery.Text = "";
        selecting = false;
        TransformPanel.Visibility = Visibility.Collapsed;
        TextureMappingPanel.Visibility = page == "textures" ? Visibility.Visible : Visibility.Collapsed;
        if (page == "textures") RefreshTexturePackRows();
        SymbolPanel.Visibility = page == "scripts" ? Visibility.Visible : Visibility.Collapsed;
        InspectorHeading.Text = "Inspector";
        InspectorName.Visibility = InspectorDetails.Visibility = page == "scripts" ? Visibility.Collapsed : Visibility.Visible;
        InspectorName.Text = InspectorDetails.Text = "";
        if (page is "scripts" or "docs")
        {
            if (page == "scripts" && project is null && !platformDeveloperMode) StartProject(T("Nieuw project", "New project"), "Creator", false, includeSourceExamples: false);
            if (page == "scripts")
            {
                if (platformDeveloperMode && settings.NativeSourceDirectory is null && TryDiscoverModRuntimeCheckout()) UpdateTree();
                UpdateScriptWorkspaceLanguage();
            }
            UseText(page == "docs" ? null : sourcePath is { } file ? ResolveModRuntimeKey(file) : PreferredScriptSource());
        }
        else assistance?.DocumentChanged();
        if (page == "scene") DrawScene();
        if (InAssetLibrary)
        {
            AssetTiles.SelectedItem = null;
            ClearAssetPreview();
        }
        RefreshBrowser();
        if (page == "scene") SetSelection(selected);
        else UpdateSceneSelectionControls();
        if (page == "worlds")
        {
            DisplayWorld(activeWorld);
            if (LiveWorldVisible && nativeWorldSession is not null) SetNativeWorldLayout();
            else
            {
                ShowWorldTab(showingWorldMap);
            }
        }
        SelectWorkspaceInTree(page);
        RestoreWorkspacePreset();
    }

    private void UpdateLibraryLabels()
    {
        BrowserHeading.Text = current switch
        {
            "assets" => T("Modellen en animatie", "Models and animation"),
            "textures" => T("Texturen", "Textures"),
            "scripts" => T("Zoek in scripts", "Script search"),
            "docs" => T("Documentatie", "Documentation"),
            "worlds" => T("Werelden", "Worlds"),
            _ => T("Scènehiërarchie", "Scene hierarchy")
        };
        BrowserPlaceholder.Text = current switch
        {
            "assets" when BrowsingOriginalCharacters => T("Zoek personages…", "Search characters…"),
            "assets" => T("Zoek modellen…", "Search meshes…"),
            "textures" => T("Zoek texturen…", "Search textures…"),
            "scripts" => T("Zoek in scripts…", "Search scripts…"),
            "worlds" => T("Zoek een wereld…", "Search worlds…"),
            _ => T("Zoeken…", "Search…")
        };
        System.Windows.Automation.AutomationProperties.SetName(BrowserQuery, BrowserPlaceholder.Text);
        var characters = BrowsingOriginalCharacters;
        MeshesCategory.Style = (Style)FindResource(current == "assets" && !characters ? "Primary" : typeof(Button));
        TexturesCategory.Style = (Style)FindResource(current == "textures" ? "Primary" : typeof(Button));
        CharactersCategory.Style = (Style)FindResource(characters ? "Primary" : typeof(Button));
        FitAssetButtons();
        CharacterAssetChoice.Visibility = current == "assets" ? Visibility.Visible : Visibility.Collapsed;
        SurfaceHeading.Text = T("Materiaal en UV", "Material and UV");
        MaterialSlotLabel.Text = T("Materiaal", "Material");
        MaterialUvOverlay.Content = T("UV op albedo", "UV overlay");
        MaterialColorButton.Content = T("Basiskleur…", "Base color…");
        MaterialReplaceButton.Content = T("Vervang PNG…", "Replace PNG…");
        MaterialEditButton.Content = T("Bewerk albedo…", "Edit albedo…");
        MaterialApplyButton.Content = TextureApplyButton.Content = T("Neem bewerking over", "Apply saved edit");
        TextureEditButton.Content = T("Bewerk in foto-editor…", "Edit in image editor…");
        ChooseImageEditorMenu.Header = T("Foto-editor kiezen…", "Choose image editor…");
        ChooseCppLanguageServerMenu.Header = T("C++-taalserver kiezen…", "Choose C++ language server…");
        UpdateTexturePackLabels();
        UpdateAssetSourceLabels();
        AssetInspectorHeading.Text = T("Eigenschappen", "Properties");
    }

    private void StartProject(string name, string author, bool demo, bool includeSourceExamples = true)
    {
        if (!LeavePlatformMode()) throw new InvalidOperationException(PlatformBusyMessage);
        project = ProjectArchive.Create(name, author, "");
        if (!inspectorPid.HasValue) OutputPane.ResetInspection();
        projectSession++;
        ResetAiProject();
        textureModelPath = null;
        ResetOverviewActivity();
        ResetScriptDocuments();
        projectPath = sourcePath = null;
        guestWorkspace = null;
        BindDocument(ProjectSession.Read(project), null);
        scene.Clear(); shapes.Clear(); thumbnails.Clear(); undo.Clear(); redo.Clear(); selected = null;
        textureMappings.Clear();
        worldEdits.Clear();
        if (includeSourceExamples)
        {
            project.SetText(ScriptFiles[0], MissionTemplate);
            project.SetText(ScriptFiles[1], "local Assets = {}\n\nfunction Assets.on_preload()\n    return { \"data/NativeScene.json\" }\nend\n\nreturn Assets\n");
            project.SetText(ScriptFiles[2], "{\n  \"id\": \"harbor-demo\",\n  \"objectives\": [\"arrival\"]\n}\n");
        }
        if (demo)
        {
            AddDemo("stone-parapet.glb", "Stone parapet", -2.0, 0, -2.0, 90, 1);
            AddDemo("stone-parapet.glb", "Canal wall", -2.0, 0, 1.4, 90, 1);
            AddDemo("wooden-crate.glb", "Wooden crate", -.15, 0, -.2, -15, 1);
            AddDemo("wooden-barrel.glb", "Wooden barrel", 1.2, 0, -.8, 0, .8);
            AddDemo("street-lantern.glb", "Street lantern", -1.7, 0, -.5, 0, 1);
            AddDemo("hanging-banner.glb", "Hanging banner", 1.2, 1.6, -2, 0, 1);
            AddDemo("vault-door.glb", "Vault door", .4, 0, -2.5, 0, .86);
        }
        UpdateTree(); modified = true;
        UpdatePlaytestControls();
        Title = $"{SdkVersion.Text} — {project.Name}";
        Log(T($"Project gemaakt · {project.Name}", $"Project created · {project.Name}"));
    }

    private void AddDemo(string file, string name, double x, double y, double z, double rotation, double size)
    {
        var binary = File.ReadAllBytes(Path.Combine(Assets, "Models", file));
        var asset = "assets/models/" + file;
        project!.Entries[asset] = binary;
        scene.Add(new SceneItem(Guid.NewGuid().ToString("N"), name, asset, new Placement(x, y, z, rotation, size)));
    }

    private void Save(bool export)
    {
        if (project is null) { Log(T("Maak of open eerst een project.", "Create or open a project first.")); return; }
        if (export) Validate(checkBuildTarget: false);
        var path = export ? null : projectPath;
        if (path is null)
        {
            var extension = export ? ".sly3mod" : ".slyn";
            var picker = new SaveFileDialog { Filter = export ? "Sly 3 mod|*.sly3mod" : T("Sly SDK-project|*.slyn", "Sly SDK project|*.slyn"), FileName = SafeName(project.Name) + extension, DefaultExt = extension, AddExtension = true };
            PortableProjects.Configure(picker);
            if (picker.ShowDialog(this) != true) return;
            path = picker.FileName;
        }
        // The system picker confirms replacement for an explicitly selected destination.
        string? replacement = !export && projectPath == null && File.Exists(path) ? ProjectArchive.FileHash(path) : null;
        WriteProject(path, export, replacement);
    }

    private void WriteProject(string file, bool export, string? approvedReplacement = null)
    {
        file = Path.GetFullPath(file);
        var snapshot = CaptureProject();
        if (export)
        {
            if (IsGuestProject) throw new InvalidOperationException(T("Kies Bouwen voor een WASM-pakket.", "Choose Build for a WASM package."));
            if (SameProject(file, projectPath)) throw new IOException("Choose a separate package file.");
            ProjectDisk.CheckDestination(file, export: true);
            snapshot.Save(file, includeEditor:false);
            RecordPackageExport(file);
            LogBuild(T($"SDK-projectpakket geëxporteerd · {file}", $"SDK project package exported · {file}"));
        }
        else
        {
            documentSession!.Write(snapshot, current, sourcePath);
            SaveDocument(file, snapshot, ProjectSession.Read(snapshot), approvedReplacement);
            RegisterRecent(file, project!.Name);
            RefreshProjectOverview();
            UpdateNativeSourceControls();
            Log(T($"Project opgeslagen · {file}", $"Project saved · {file}"));
        }
    }

    private void Open(string file)
    {
        if (TryOpenLogicProject(file)) return;
        if (TryOpenCampaignProject(file)) return;
        if (!LeavePlatformMode()) return;
        var disk = ProjectDisk.Open(file, name =>
        {
            var dialog = new OpenFolderDialog {
                Title = T($"Kies waar SlyForge een bewerkbare kopie maakt in de map {name}.",
                          $"Choose where to create an editable copy in the {name} folder.")
            };
            PortableProjects.Configure(dialog);
            return dialog.ShowDialog(this) == true ? dialog.FolderName : null;
        });
        if (disk == null) return;
        if (TryOpenMotionProject(disk)) return;
        var editable = file.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase);
        ActivateProject(disk.Archive, editable ? disk.PathName : null, disk.Session, disk.Guest,
            editable ? disk.Revision : null, editable && disk.Session.NeedsMigration, null);
    }

    private void ActivateProject(ProjectArchive archive, string? file, ProjectSession session,
        GuestWorkspace? workspace, string? revision, bool migrate, ProjectRecovery? recovered)
    {
        var entities = ReadProjectScene(archive);
        var edits = ReadWorldEdits(archive);
        var storedMappings = archive.ReadText(TextureMapPath);
        var mappings = string.IsNullOrWhiteSpace(storedMappings) ? [] :
            JsonSerializer.Deserialize<Dictionary<string, string>>(storedMappings) ?? [];
        project = archive;
        guestWorkspace = workspace;
        if (!inspectorPid.HasValue) OutputPane.ResetInspection();
        projectSession++;
        ResetAiProject();
        ResetOverviewActivity();
        ResetScriptDocuments();
        worldEdits = edits;
        textureMappings.Clear();
        foreach (var (target, asset) in mappings) textureMappings[target] = asset;
        projectPath = file;
        scene.Clear(); scene.AddRange(entities);
        shapes.Clear(); thumbnails.Clear(); undo.Clear(); redo.Clear(); selected = null; sourcePath = null;
        BindDocument(session, revision, migrate, recovered);
        modified = recovered != null || workspace?.HasInterruptedSave == true;
        // Select an installed edition for F5 without changing the project's export targets.
        if (ProjectInstallation(archive, activeInstallation) is { } compatible && compatible != activeInstallation)
        {
            activeInstallation = compatible;
            indexedTextureDirectory = null;
            UpdateInstallationControls();
            LogBuild(T($"Game voor deze mod · {GameLabel(compatible)}", $"Game for this mod · {GameLabel(compatible)}"));
        }
        UpdatePlaytestControls();
        Title = $"{SdkVersion.Text} — {archive.Name}";
        if (projectPath is not null) RegisterRecent(projectPath, archive.Name);
        ResetWorldSelection();
        UpdateTree();
        var savedGame = installedGames.FirstOrDefault(game => SafeHouseNativeWorldProject.Count(archive, game) > 0)
            ?? installedGames.FirstOrDefault(game => SafeHouseNativeWorldProject.HasAtmosphere(archive, game))
            ?? installedGames.FirstOrDefault(game => SafeHouseNativeWorldProject.HasPrefabData(archive, game));
        var savedWorld = savedGame?.Worlds.FirstOrDefault(world => SafeHouseNativeWorldProject.Count(archive, savedGame, world) > 0)
            ?? savedGame?.Worlds.FirstOrDefault(world => SafeHouseNativeWorldProject.HasAtmosphere(archive, savedGame, world))
            ?? savedGame?.Worlds.FirstOrDefault(world => SafeHouseNativeWorldProject.HasPrefabData(archive, savedGame, world));
        if (session.Workspace == "scripts" && session.ActiveDocument is { } active &&
            ProjectScriptPaths().Contains(active) && !IsCheckoutSource(active) && !IsRuntimeReference(active))
        {
            OpenText(active);
            if (IsGuestProject) SetGuestSearch(false);
        }
        else if (recovered != null && session.Workspace is "scene" or "assets" or "textures" or "overview")
        {
            Show(session.Workspace);
            if (session.Workspace == "scene") Dispatcher.InvokeAsync(FitModels, DispatcherPriority.Loaded);
        }
        else if (IsGuestProject)
        {
            OpenText(GuestWorkspace.MainSource(archive));
            SetGuestSearch(false);
        }
        else if (HasDesignedLevel) Show("worlds");
        else if (IsJetpackProject) ShowJetpackOverview();
        else if (SafeHouseWorldEditorModule.IsInstalled && savedGame is not null && savedWorld is not null)
        {
            if (activeInstallation != savedGame) UseInstallation(savedGame);
            Show("worlds");
            OpenWorldSelection(savedWorld);
            selecting = true;
            try { SyncWorldBrowserSelection(); }
            finally { selecting = false; }
        }
        else
        {
            Show(scene.Count > 0 ? "scene" : "overview");
            if (scene.Count > 0) Dispatcher.InvokeAsync(FitModels, DispatcherPriority.Loaded);
        }
        if (recovered != null)
            Log(T($"Werkversie hersteld · {archive.Name} · {ShortcutKey("save")} om op te slaan", $"Draft restored · {archive.Name} · {ShortcutKey("save")} to save"));
        else if (workspace?.HasInterruptedSave == true)
            Log(T("Onderbroken opslag hersteld. Controleer en bewaar je project.", "Interrupted save recovered. Review and save your project."));
        else Log(T($"Project geopend · {archive.Name}", $"Project opened · {archive.Name}"));
    }

    private void OpenRecent(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject clicked && ItemsControl.ContainerFromElement(RecentProjects, clicked)
            is ListBoxItem { DataContext: Recent item }) OpenRecentProject(item);
    }

    private void RegisterRecent(string file, string name)
    {
        settings.Recent.RemoveAll(item => string.Equals(item.Path, file, StringComparison.OrdinalIgnoreCase));
        settings.Recent.Insert(0, new Recent(name, file));
        if (settings.Recent.Count > 12) settings.Recent.RemoveRange(12, settings.Recent.Count - 12);
        WriteSettings();
    }

    private void UpdateTree()
    {
        UpdatePlatformControls();
        updatingProjectTree = true;
        try
        {
            PrepareExplorer();
            ProjectTree.Items.Clear();
            BuildExplorerTree();
        }
        finally { updatingProjectTree = false; }
        SelectWorkspaceInTree(current);
        FilterExplorer();
    }

    private TreeViewItem? worldTreeFolder, gameLevelsTree, activeLevelBranch;

    private TreeViewItem ExplorerNode(string label, string icon, string? action = null, string? tooltip = null, string color = "AccentHover")
    {
        var item = new TreeViewItem
        {
            Padding = new Thickness(4, 3, 3, 3),
            Header = new ExplorerEntry(label, (Geometry)FindResource(icon), (Brush)FindResource(color))
            {
                Wrapping = label.Length <= 96 ? TextWrapping.Wrap : TextWrapping.NoWrap
            },
            HeaderTemplate = (DataTemplate)ProjectTree.FindResource("ExplorerEntry"), Tag = action, ToolTip = tooltip ?? label
        };
        System.Windows.Automation.AutomationProperties.SetName(item, label);
        return item;
    }

    private void UpdateActiveWorldTree()
    {
        if (gameLevelsTree is null || Equals(activeLevelBranch?.Tag, activeWorld)) return;
        var updating = updatingProjectTree;
        updatingProjectTree = true;
        try
        {
            if (activeLevelBranch is not null) activeLevelBranch.Items.Clear();
            activeLevelBranch = null;
            activeLevelScripts = null;
            if (activeWorld is not { } world || activeInstallation is not { } game) return;
            var level = gameLevelsTree.Items.OfType<TreeViewItem>().FirstOrDefault(node => Equals(node.Tag, world));
            if (level is null) return;
            level.IsExpanded = gameLevelsTree.IsExpanded = true;
            if (WorldLiveTab.IsEnabled)
                level.Items.Add(ExplorerNode(T("3D-editor", "3D editor"), "ViewportIcon", "world-live", WorldLiveTab.ToolTip as string));
            level.Items.Add(ExplorerNode(T("Objecten", "Objects"), "ObjectsIcon", "world-objects",
                T("Doorzoek wereldgroepen en open hun originele Splice-scripts.", "Search world groups and open their original Splice scripts.")));
            if (File.Exists(game.RuntimePath))
                level.Items.Add(ExplorerNode(T("Kaartpreview", "Map preview"), "TextureIcon", "world-map"));
            AddLevelScriptsBranch(level);
            if (WorldLiveTab.IsEnabled)
                level.Items.Add(ExplorerNode(T("Missies", "Missions"), "ObjectsIcon", "level-missions"));
            activeLevelBranch = level;
            AddLiveSceneBranch(level);
        }
        finally { updatingProjectTree = updating; }
    }

    private void NavigateTree(object sender, RoutedPropertyChangedEventArgs<object> e)
    {
        if (ready) UpdateExplorerFooter();
        if (!ready || updatingProjectTree || e.NewValue is not TreeViewItem item) return;
        NavigateExplorer(item);
    }

    private void NavigateExplorer(TreeViewItem item)
    {
        if (NavigateShaderExplorer(item)) return;
        if (item.Tag is ExplorerAsset file) Try(() => PreviewExplorerAsset(file.Path));
        else if (item.Tag is SceneItem instance) Try(() => SelectExplorerSceneItem(instance));
        else if (item.Tag is SafeHouseInstallations.World world)
            Try(() => { Show("worlds"); if (activeWorld != world) OpenWorldSelection(world, preferEditor: true); else ShowNativeWorldTab(); });
        else if (item.Tag is "explorer-runtime") Try(() => OpenHelpChapter("Runtime"));
        else if (item.Tag is "help-wasm") Try(() => OpenHelpChapter("Wasm"));
        else if (item.Tag is string deferred && deferred is "new" or "open" or "shader-studio" or "custom-gadgets" or "jetpack-engine" or "explorer-api" or "guestDependencies" or "hud-designer" or "level-design-edit")
        {
            var session = projectSession;
            Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
            {
                if (session != projectSession || !item.IsSelected) return;
                if (deferred == "explorer-api") OpenGameApi(this, new RoutedEventArgs());
                else Run(deferred);
                if (session == projectSession) SelectWorkspaceInTree(current);
            }));
        }
        else if (item.Tag is string action) Run(action);
    }

    private void RefreshBrowser()
    {
        vehicleTileRequest?.Cancel();
        textureInventoryRequest?.Cancel();
        SyncExplorerAssets();
        browser.Clear();
        if (current == "textures")
        {
            RefreshTextureInventory();
        }
        else if (BrowsingPalMeshes || BrowsingOriginalCharacters) ReadLinkedGameModels();
        else if (InAssetLibrary)
        {
            if (project is not null)
            {
                foreach (var path in ProjectAssetPaths(project, ".glb").Order(StringComparer.OrdinalIgnoreCase))
                {
                    AddTile(Path.GetFileNameWithoutExtension(path), path, "Project", fromProject: true);
                }
            }
        }
        else if (current == "scene") browser.AddRange(scene.Select(item => new BrowserItem(item.Name, item.Id)));
        else if (current == "worlds") browser.AddRange(GetWorlds().Select(world =>
            new BrowserItem($"{world.Record:00}   {world.Code}" + (world.Code == "dvd_menu" ? T(" · DVD-menu", " · DVD menu") : ""),
                world.Record.ToString(CultureInfo.InvariantCulture))));
        else if (current == "docs") browser.AddRange(HelpChapters.Select(chapter => new BrowserItem(HelpTitle(chapter), chapter.Id)));
        FilterRows();
    }

    private void AddTile(string label, string path, string source, bool fromProject = false)
    {
        var item = new BrowserItem(label, path, Source: source, FromProject: fromProject);
        if (LinkedTile(item)) { AddVehicleTile(item); return; }
        browser.Add(item with { Thumbnail = AssetThumbnail(item) });
    }

    private List<BrowserItem> ReadPalModelCatalog(IReadOnlySet<string> linkedWorlds)
    {
        var models = new List<BrowserItem>();
        var catalogRoot = Path.Combine(Local, "PAL Catalog");
        if (IsSmokeTest() && Environment.GetEnvironmentVariable("SLYFORGE_QA_CATALOG") is { Length: >0 } fixture &&
            Path.IsPathFullyQualified(fixture)) catalogRoot = fixture;
        var catalog = Path.Combine(catalogRoot, "catalog.json");
        if (!File.Exists(catalog)) return models;
        Try(() =>
        {
            using var contents = JsonDocument.Parse(File.ReadAllText(catalog));
            foreach (var row in contents.RootElement.EnumerateArray())
            {
                if (!row.TryGetProperty("file", out var path) || !row.TryGetProperty("name", out var label)
                    || path.ValueKind != JsonValueKind.String || label.ValueKind != JsonValueKind.String) continue;
                if (!MatchesPalCatalogSource(row, linkedWorlds)) continue;
                var file = Path.GetFullPath(Path.Combine(catalogRoot, path.GetString()!));
                if (Path.GetRelativePath(catalogRoot, file).StartsWith("..", StringComparison.Ordinal) || !File.Exists(file)) continue;
                if (!Path.GetExtension(file).Equals(".glb", StringComparison.OrdinalIgnoreCase)
                    && !Path.GetExtension(file).Equals(".gltf", StringComparison.OrdinalIgnoreCase)) continue;
                var target = row.GetProperty("target").GetString()!;
                models.Add(new BrowserItem(label.GetString()!, file, Source: "Sly 3 PAL",
                    CatalogTarget: target["sly3:pal:".Length..]));
            }
        });
        return models;
    }

    private void FilterBrowser(object sender, TextChangedEventArgs e)
    {
        if (!ready || selecting) return;
        gameTexturePage = 0;
        FilterRows();
    }

    private void FilterRows()
    {
        var query = BrowserQuery.Text.Trim();
        if (InAssetLibrary)
        {
            var previous = AssetTiles.SelectedItem as BrowserItem;
            var matches = FilterAssetRows(query, out var total);
            selecting = true;
            AssetTiles.ItemsSource = PagedAssetSource ? CharacterRows(matches)
                : matches.Any(item => item.Vehicle != null) ? new ObservableCollection<BrowserItem>(matches) : matches;
            selecting = false;
            AssetTiles.SelectedItem = matches.FirstOrDefault(item => item.Value == previous?.Value) ?? matches.FirstOrDefault();
            if (matches.Length == 0) ClearAssetPreview();
            assetMatchTotal = total;
            UpdateAssetSummary(matches.Length);
            return;
        }
        selecting = true;
        if (current == "scripts")
        {
            FilterScriptFiles(query);
        }
        else if (current == "docs")
        {
            BrowserRows.ItemsSource = browser.Where(item => HelpMatches(item, query)).ToArray();
            BrowserRows.SelectedItem = BrowserRows.Items.Cast<BrowserItem>().FirstOrDefault(item => item.Value == helpChapter);
        }
        else
        {
            BrowserRows.ItemsSource = browser.Where(item => item.Label.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
            if (current == "scene") SyncSceneListSelection();
            else if (current == "worlds") SyncWorldBrowserSelection();
        }
        selecting = false;
    }

    private void SelectBrowser(object sender, SelectionChangedEventArgs e)
    {
        if (!ready || selecting || sender is not ListBox { SelectedItem: BrowserItem item }) return;
        Try(() =>
        {
            if (current == "scene") SetSelection(scene.FirstOrDefault(entity => entity.Id == item.Value));
            else if (current == "worlds" && int.TryParse(item.Value, out var record))
                OpenWorldSelection(GetWorlds().FirstOrDefault(world => world.Record == record));
            else if (InAssetLibrary)
            {
                ClearAssetPreview();
                if (item.Gallery is not null) BeginGamePreview(item);
                else if (item.Actor is { } actor) DisplayCharacterSource(item, actor);
                else if (current == "assets") PreviewAsset(item);
                else LoadTexture(item);
            }
            else if (current == "scripts") { OpenText(item.Value); if (item.Line != 0) EditorJump(item.Line); }
            else if (current == "docs") OpenHelpChapter(item.Value);
        });
    }

    private IReadOnlyList<GltfModels.Part> ReadAsset(BrowserItem item, bool collectInfluences = false)
    {
        if (LinkedTile(item))
            return item.Vehicle is { Parts: { } preview } link && CurrentVehicleTile(link)
                ? preview : throw new InvalidOperationException(LinkedModelHint);
        if (IsPalObj(item)) return ReadPalObj(item.Value);
        if (!item.FromProject)
            return GltfModels.Read(File.ReadAllBytes(item.Value), name => GltfModels.ReadSidecar(Path.GetDirectoryName(item.Value)!, name), collectInfluences);
        if (collectInfluences) return GltfModels.Read(project!.Entries[item.Value], collectInfluences: true);
        if (!shapes.TryGetValue(item.Value, out var parts))
        {
            parts = GltfModels.Read(project!.Entries[item.Value]);
            shapes[item.Value] = parts;
        }
        return parts;
    }

    private ImageSource? AssetThumbnail(BrowserItem item)
    {
        if (!LinkedTile(item) && thumbnails.TryGetValue(item.Value, out var saved)) return saved;
        try
        {
            ImageSource thumbnail;
            if (item.Value.EndsWith(".png", StringComparison.OrdinalIgnoreCase)) thumbnail = DecodeTexture(item, 144);
            else
            {
                var mesh = new Model3DGroup();
                foreach (var part in ReadAsset(item))
                {
                    var material = new DiffuseMaterial(CreateSurfaceBrush(part));
                    mesh.Children.Add(new GeometryModel3D(part.Geometry, material) { BackMaterial = material });
                }
                var model = new Model3DGroup(); model.Children.Add(mesh);
                model.Children.Add(new AmbientLight(Color.FromRgb(138, 142, 175)));
                model.Children.Add(new DirectionalLight(Colors.Wheat, new Vector3D(-3, -5, -4)));
                var bounds = mesh.Bounds;
                var center = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
                var radius = Math.Max(.15, new Vector3D(bounds.SizeX, bounds.SizeY, bounds.SizeZ).Length);
                var direction = new Vector3D(.8, .55, 1); direction.Normalize();
                var view = new Viewport3D { Camera = item.Vehicle?.Parts is { } parts
                    ? LinkedVehicleCamera(parts, center, 132, 98)
                    : new PerspectiveCamera(center + direction * radius * 1.65, -direction * radius * 1.65, new Vector3D(0, 1, 0), 52) };
                view.Children.Add(new ModelVisual3D { Content = model });
                var card = new Border { Background = (Brush)FindResource("Viewport"), Child = view };
                var size = new Size(132, 98); card.Measure(size); card.Arrange(new Rect(size));
                var bitmap = new RenderTargetBitmap(132, 98, 96, 96, PixelFormats.Pbgra32);
                bitmap.Render(card); bitmap.Freeze(); thumbnail = bitmap;
            }
            if (!IsGameTexture(item) && !LinkedTile(item)) thumbnails[item.Value] = thumbnail;
            return thumbnail;
        }
        catch (Exception issue) when (issue is IOException or InvalidOperationException or NotSupportedException or JsonException or KeyNotFoundException or ArgumentException) { return null; }
    }

    private void ClearAssetPreview()
    {
        CancelGameSelection();
        CancelLevelClips();
        UpdateSceneSelectionControls();
        SceneVisual.Content = null;
        CharacterSourcePreview.Visibility = Visibility.Collapsed;
        if (current == "assets") SceneWorkspace.Visibility = Visibility.Visible;
        Viewport.Children.Remove(SelectionBox);
        SetWireframe(null);
        rigPreview = null;
        SetRigTimelineSource(null);
        UpdateRigPanel();
        TextureImage.Source = null;
        InspectorName.ToolTip = null;
        TextureImage.Width = TextureImage.Height = double.NaN;
        texture = null;
        textureAsset = null;
        UvImage.Source = null;
        UvImage.ToolTip = null;
        UvEmpty.Text = "";
        MaterialSwatches.ItemsSource = null;
        MaterialTextureImage.Source = null;
        MaterialTextureHint.Text = "";
        UpdateTextureEditControls();
        GalleryAdd.IsEnabled = false;
        AssetInspector.Visibility = Visibility.Collapsed;
        AssetFacts.ItemsSource = null;
        InspectorName.Text = InspectorDetails.Text = "";
        InspectorDetails.ToolTip = null;
        WorkspaceTitle.Text = "Preview";
    }

    private void PreviewAsset(BrowserItem item, bool frame = true, bool announce = true,
        IReadOnlyList<GltfModels.Part>? prepared = null)
    {
        var linked = LinkedTile(item);
        if (linked && (item.Vehicle is not { Parts: not null } link || !CurrentVehicleTile(link)))
        {
            ShowVehicleTileStatus(item);
            return;
        }
        if (!frame && rigAnimationPose is not null)
        {
            RefreshRigAnimationVisual();
            return;
        }
        var parts = prepared ?? ReadAsset(item, collectInfluences: frame);
        var wireframe = WireFlag.IsChecked == true ? new Point3DCollection() : null;
        SceneVisual.Content = Render(parts, null, Matrix3D.Identity, wireframe);
        SetWireframe(wireframe);
        if (!frame) return;

        InspectorName.Text = item.Vehicle?.Name ?? (item.CatalogTarget is not null || item.Source == "Sly 3 PAL" ? item.Label : Path.GetFileName(item.Value));
        WorkspaceTitle.Text = $"Preview · {item.Label}";
        var bounds = SceneVisual.Content.Bounds;
        InspectorDetails.Text = $"{item.Source} · {Path.GetExtension(item.Value).TrimStart('.').ToUpperInvariant()}";
        if (linked) InspectorDetails.Text += "\n" + LinkedModelHint;
        AssetFacts.ItemsSource = new AssetFact[]
        {
            new("Vertices", parts.Sum(part => part.Geometry.Positions.Count).ToString("N0")),
            new(T("Driehoeken", "Triangles"), parts.Sum(part => part.Triangles).ToString("N0")),
            new(T("Onderdelen", "Parts"), parts.Count.ToString("N0")),
            new(T("Albedo-textures", "Albedo textures"), parts.Select(part => part.BaseColor?.Pixels).OfType<BitmapSource>().Distinct().Count().ToString("N0")),
            new(T("Afmeting", "Bounds"), $"{bounds.SizeX:0.00} × {bounds.SizeY:0.00} × {bounds.SizeZ:0.00} m")
        };
        AssetInspector.Visibility = Visibility.Visible;
        GalleryAdd.IsEnabled = !linked && (item.FromProject || IsPalObj(item) || IsGltf(item) || item.Value.EndsWith(".glb", StringComparison.OrdinalIgnoreCase));
        ShowMaterials(parts);
        if (!linked) ReadRigPreview(item, parts);
        UpdatePreviewEditButton();
        FitModels();
        if (announce) Log(T($"Asset geopend · {item.Label}", $"Asset opened · {item.Label}"));
    }

    private void RefreshAssetLanguage()
    {
        UpdateAssetSummary(AssetTiles.Items.Count);
        if (current == "textures") { RefreshTexturePackRows(); RefreshBrowser(); return; }
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem item && SceneVisual.Content is not null)
        {
            var camera = Viewport.Camera;
            PreviewAsset(item, announce: false);
            Viewport.Camera = camera;
        }
        else if (current == "assets" && AssetTiles.SelectedItem is BrowserItem { Vehicle: not null } linked)
            ShowVehicleTileStatus(linked);
        else if (BrowsingOriginalCharacters) RefreshBrowser();
        else if (current == "textures" && texture is { } bitmap && textureAsset is { } selected)
            ShowTextureDetails(selected, bitmap);
    }

    private void ImportModel()
    {
        if (OpenFile(T("Importeer GLB", "Import GLB"), "Binary glTF|*.glb") is not string file) return;
        AddExternal(file);
    }

    private void AddSelectedAsset()
    {
        if (current != "assets") { Show("assets"); return; }
        if (AssetTiles.SelectedItem is not BrowserItem item || LinkedTile(item)) return;
        if (item.FromProject)
        {
            PlaceModel(item.Value, item.Label);
            return;
        }
        if (IsPalObj(item) || IsGltf(item))
        {
            var data = ReadPortableModel(item);
            var parsed = GltfModels.Read(data);
            EnsureAssetProject();
            var asset = NextModelAsset(item.Label);
            project!.Entries[asset] = data;
            shapes[asset] = parsed;
            PlaceModel(asset, item.Label);
            return;
        }
        if (!item.Value.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)) return;
        AddExternal(item.Value);
    }

    private void AddExternal(string file)
    {
        var data = File.ReadAllBytes(file);
        if (data.Length > 128 * 1024 * 1024) throw new InvalidDataException(T("GLB is groter dan 128 MB.", "The GLB exceeds 128 MB."));
        var parsed = GltfModels.Read(data);
        if (project is null) StartProject(T("Nieuw project", "New project"), "Creator", false, includeSourceExamples: false);
        var asset = "assets/models/" + Guid.NewGuid().ToString("N")[..8] + "-" + SafeName(Path.GetFileNameWithoutExtension(file)) + ".glb";
        project!.Entries[asset] = data;
        shapes[asset] = parsed;
        PlaceModel(asset, Path.GetFileNameWithoutExtension(file));
        Log(T($"Model geïmporteerd · {Path.GetFileName(file)}", $"Model imported · {Path.GetFileName(file)}"));
    }

    private void DrawScene()
    {
        gizmo.Detach();
        var group = new Model3DGroup();
        hitObjects.Clear();
        renderGroups.Clear();
        var wireframe = WireFlag.IsChecked == true ? new Point3DCollection() : null;
        foreach (var item in scene)
        {
            if (!shapes.TryGetValue(item.Asset, out var parts))
            {
                if (project is null || !project.Entries.TryGetValue(item.Asset, out var bytes)) continue;
                parts = GltfModels.Read(bytes);
                shapes[item.Asset] = parts;
            }
            var displayed = Render(parts, item, Matrix(item.Place), wireframe);
            renderGroups[item] = displayed;
            group.Children.Add(displayed);
        }
        SceneVisual.Content = group;
        SetWireframe(wireframe);
        RefreshSelectionBox();
    }

    private void FitModels()
    {
        if (SceneVisual.Content?.Bounds is not { IsEmpty: false } bounds) return;
        var target = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem { Vehicle.Parts: { } parts })
        {
            Viewport.UpdateLayout();
            Viewport.Camera = LinkedVehicleCamera(parts, target, Viewport.Viewport.ActualWidth, Viewport.Viewport.ActualHeight);
            return;
        }
        var radius = Math.Max(.15, new Vector3D(bounds.SizeX, bounds.SizeY, bounds.SizeZ).Length / 2);
        var direction = new Vector3D(0.64, 0.45, 1);
        direction.Normalize();
        var distance = radius * 2.9;
        Viewport.Camera = new PerspectiveCamera(target + direction * distance, -direction * distance, new Vector3D(0, 1, 0), 52)
        {
            NearPlaneDistance = Math.Max(.005, radius / 100), FarPlaneDistance = Math.Max(150, radius * 60)
        };
        if (current == "assets")
        {
            Viewport.UpdateLayout();
            var margin = radius * .08;
            var paddedBounds = new Rect3D(bounds.X - margin, bounds.Y - margin, bounds.Z - margin,
                bounds.SizeX + 2 * margin, bounds.SizeY + 2 * margin, bounds.SizeZ + 2 * margin);
            Viewport.ZoomExtents(paddedBounds, 0);
        }
    }

    private Model3DGroup Render(IReadOnlyList<GltfModels.Part> parts, SceneItem? item, Matrix3D transform, Point3DCollection? wireframe = null)
    {
        var group = new Model3DGroup { Transform = new MatrixTransform3D(transform) };
        foreach (var part in parts)
        {
            bool showUv = UvFlag.IsChecked == true && part.Geometry.TextureCoordinates.Count == part.Geometry.Positions.Count;
            var brush = CreateSurfaceBrush(part);
            Material material = showUv ? new EmissiveMaterial(checker)
                : UnlitFlag.IsChecked == true ? new EmissiveMaterial(brush) : new DiffuseMaterial(brush);
            if (wireframe is not null)
            {
                AddWireframe(part.Geometry, transform, wireframe);
                material = new DiffuseMaterial(Brushes.Transparent);
            }
            var model = new GeometryModel3D(part.Geometry, material) { BackMaterial = material };
            group.Children.Add(model);
            if (item is not null) hitObjects[model] = item;
        }
        return group;
    }

    internal static Brush CreateSurfaceBrush(GltfModels.Part part)
    {
        if (part.BaseColor is not { } texture) return new SolidColorBrush(part.Color);
        // Keep the entire atlas in UV space regardless of each primitive's coordinate range.
        var brush = new ImageBrush(texture.Pixels)
        {
            Stretch = Stretch.Fill, TileMode = texture.Tiling,
            Viewport = new Rect(0, 0, 1, 1), ViewportUnits = BrushMappingMode.Absolute
        };
        brush.Freeze();
        return brush;
    }

    private const int WireframePointLimit = 300_000;

    private static void AddWireframe(MeshGeometry3D geometry, Matrix3D transform, Point3DCollection wireframe)
    {
        var triangles = geometry.TriangleIndices;
        var vertices = geometry.Positions;
        var edges = new HashSet<ulong>();
        for (int index = 0; index + 2 < triangles.Count && wireframe.Count < WireframePointLimit; index += 3)
        {
            AddEdge(triangles[index], triangles[index + 1]);
            AddEdge(triangles[index + 1], triangles[index + 2]);
            AddEdge(triangles[index + 2], triangles[index]);
        }

        void AddEdge(int first, int second)
        {
            if (first == second || wireframe.Count >= WireframePointLimit) return;
            var key = ((ulong)Math.Min(first, second) << 32) | (uint)Math.Max(first, second);
            if (!edges.Add(key)) return;
            wireframe.Add(transform.Transform(vertices[first]));
            wireframe.Add(transform.Transform(vertices[second]));
        }
    }

    private void SetWireframe(Point3DCollection? points)
    {
        if (points is null && Lines.Points is not { Count: > 0 }) return;
        points ??= new Point3DCollection();
        points.Freeze();
        Lines.Points = points;
    }

    private void SelectViewport(object sender, MouseButtonEventArgs e)
    {
        if (current != "scene" || gizmo.IsManipulating) return;
        Viewport.Focus();
        SelectSceneAt(e.GetPosition(Viewport.Viewport));
    }

    private void SelectSceneAt(Point position, System.Windows.Controls.Viewport3D? surface = null)
    {
        SceneItem? hit = null;
        VisualTreeHelper.HitTest(surface ?? Viewport.Viewport, null, result =>
        {
            if (result is not RayMeshGeometry3DHitTestResult ray || !hitObjects.TryGetValue(ray.ModelHit, out hit)) return HitTestResultBehavior.Continue;
            return HitTestResultBehavior.Stop;
        }, new PointHitTestParameters(position));
        SetSelection(hit);
    }

    private void ViewportMode(object sender, RoutedEventArgs e)
    {
        if (!ready) return;
        if (GridFlag.IsChecked == true && !Viewport.Children.Contains(WorldGrid)) Viewport.Children.Add(WorldGrid);
        if (GridFlag.IsChecked == false) Viewport.Children.Remove(WorldGrid);
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem { Actor: null } item &&
            (item.Gallery is null || SceneVisual.Content is not null)) Try(() => PreviewAsset(item, frame: false));
        else if (current == "scene") Try(DrawScene);
    }

    private void SetSelection(SceneItem? item)
    {
        selected = item;
        displayedPlacement = item?.Place;
        TransformPanel.Visibility = item is null ? Visibility.Collapsed : Visibility.Visible;
        InspectorName.Text = item?.Name ?? T("Scène", "Scene");
        InspectorDetails.Text = item is null ? "" : Path.GetFileName(item.Asset);
        if (item is not null)
        {
            XPos.Text = Format(item.Place.X); YPos.Text = Format(item.Place.Y); ZPos.Text = Format(item.Place.Z);
            YRot.Text = Format(item.Place.Rotation); Size.Text = Format(item.Place.Scale);
        }
        RefreshSelectionBox();
        SyncSceneListSelection();
        UpdateSceneSelectionControls();
    }

    private void RefreshSelectionBox()
    {
        gizmo.Detach();
        Viewport.Children.Remove(SelectionBox);
        if (current != "scene" || selected is not { } item || !shapes.TryGetValue(item.Asset, out var parts)) return;
        var box = Rect3D.Empty;
        foreach (var part in parts) box.Union(part.Geometry.Bounds);
        if (box.IsEmpty) return;
        var transform = new MatrixTransform3D(Matrix(item.Place));
        SelectionBox.BoundingBox = transform.TransformBounds(box);
        Viewport.Children.Add(SelectionBox);
        if (WireFlag.IsChecked != true && renderGroups.TryGetValue(item, out var model))
            gizmo.Attach(model, matrix =>
            {
                var place = ViewportGizmo.PlacementFromMatrix(matrix);
                ApplyTransform(item, new Placement(place.X, place.Y, place.Z, place.YawDegrees, place.Scale));
            });
    }

    private void ApplyTransform()
    {
        if (selected is null || displayedPlacement is null) return;
        var next = new Placement(Number(XPos.Text), Number(YPos.Text), Number(ZPos.Text), Number(YRot.Text), Number(Size.Text));
        if (next.Scale <= 0 || next.Scale > 1000) throw new InvalidDataException(T("De schaal moet groter zijn dan nul en maximaal 1000 zijn.",
            "Scale must be greater than zero and at most 1000."));
        ApplyTransform(selected, next);
    }

    private Stream OpenTexture(BrowserItem item) => item.FromProject
        ? new MemoryStream(project!.Entries[item.Value], writable: false)
        : File.OpenRead(item.Value);

    private BitmapImage DecodeTexture(BrowserItem item, int decodeWidth = 0)
    {
        using var source = OpenTexture(item);
        var bitmap = new BitmapImage();
        bitmap.BeginInit();
        bitmap.CacheOption = BitmapCacheOption.OnLoad;
        if (decodeWidth > 0) bitmap.DecodePixelWidth = decodeWidth;
        bitmap.StreamSource = source;
        bitmap.EndInit();
        bitmap.Freeze();
        return bitmap;
    }

    private void LoadTexture(BrowserItem item, BitmapSource? prepared = null)
    {
        var bitmap = prepared ?? item.Usage?.Pixels ?? DecodeTexture(item);
        texture = bitmap;
        textureAsset = item;
        UpdateTextureEditControls();
        TextureImage.Width = bitmap.PixelWidth;
        TextureImage.Height = bitmap.PixelHeight;
        TextureZoom.Value = 1;
        TextureChannel("rgba");
        _ = Dispatcher.InvokeAsync(() => {
            if (ReferenceEquals(texture, bitmap) && current == "textures") FitSelectedTexture(this, new RoutedEventArgs());
        }, System.Windows.Threading.DispatcherPriority.Loaded);
        ShowTextureDetails(item, bitmap);
        HighlightTextureMapping(item);
        Log(T($"Texture geopend · {InspectorName.Text}", $"Texture opened · {InspectorName.Text}"));
    }

    private void ShowTextureDetails(BrowserItem item, BitmapSource bitmap)
    {
        if (item.Usage is { } usage)
        {
            ShowModelTextureDetails(item, usage);
            return;
        }
        InspectorName.Text = item.FromProject ? $"{item.Label}.png" : Path.GetFileName(item.Value);
        InspectorName.ToolTip = item.Value;
        WorkspaceTitle.Text = $"Preview · {item.Label}";
        var byteCount = item.FromProject ? project!.Entries[item.Value].Length : new FileInfo(item.Value).Length;
        InspectorDetails.Text = string.IsNullOrEmpty(item.Source) ? "PNG" : $"{item.Source} · PNG";
        AssetFacts.ItemsSource = new AssetFact[]
        {
            new(T("Resolutie", "Resolution"), $"{bitmap.PixelWidth} × {bitmap.PixelHeight}"),
            new(T("Pixelformaat", "Pixel format"), bitmap.Format.ToString()),
            new(T("Bestand", "File size"), $"{byteCount:N0} bytes")
        };
        AssetInspector.Visibility = Visibility.Visible;
    }

    private void ChooseTextureTarget(BrowserItem replacement)
    {
        CheckTextureRegion();
        if (IsGameTexture(replacement))
        {
            if (OpenFile(T("Kies een vervangende PNG", "Choose a replacement PNG"), "PNG|*.png") is string png)
            {
                RegisterTextureMapping(Path.GetFileName(replacement.Value), new BrowserItem(Path.GetFileNameWithoutExtension(png), png));
                LoadTexture(replacement);
            }
            return;
        }
        var data = activeInstallation!.DataDirectory;
        var picker = new OpenFileDialog { Title = T("Selecteer de originele SafeHouse-texture", "Select the original SafeHouse texture"), Filter = "PNG|*.png", CheckFileExists = true };
        picker.InitialDirectory = Path.Combine(data, "Textures");
        if (picker.ShowDialog(this) != true) return;
        RegisterTextureMapping(Path.GetFileName(picker.FileName), replacement);
    }

    private void RegisterTextureMapping(string target, BrowserItem replacement)
    {
        CheckTextureRegion();
        if (!SafeHouseTexturePack.IsTextureName(target))
            throw new InvalidDataException(T("Selecteer een originele SafeHouse-texture met formaat <breedte>x<hoogte>_<hash>.png.",
                "Choose an original SafeHouse texture named <width>x<height>_<hash>.png."));
        var pixels = replacement.FromProject ? project!.Entries[replacement.Value] : ReadEditPng(replacement.Value);
        if (project is null) StartProject(T("Texturepack", "Texture pack"), "Creator", false, includeSourceExamples: false);
        // A texture is keyed by its original dimensions and hash. Only advertise both editions
        // if both extractions provide the same target, including when a project was created offline.
        if (project!.Regions.Count > 1 && !project.Regions.All(region => installedGames.Any(game =>
            game.Region == region && File.Exists(Path.Combine(game.DataDirectory, "Textures", target)))))
            project.Manifest["regions"] = new JsonArray(activeInstallation!.Region);
        var asset = "assets/textures/" + target.ToLowerInvariant();
        project!.Entries[asset] = pixels;
        thumbnails.Remove(asset);
        textureMappings[target] = asset;
        if (current == "textures") RefreshTexturePackRows(target);
        modified = true;
        UpdatePlaytestControls();
        Log(T($"Texture gekoppeld · {Path.GetFileName(replacement.Value)} → {target}", $"Texture mapped · {Path.GetFileName(replacement.Value)} → {target}"));
    }

    private void CheckTextureRegion()
    {
        if (activeInstallation is null)
            throw new InvalidOperationException(T("Kies op het startscherm eerst een SafeHouse-installatie.", "Choose a SafeHouse installation on the welcome screen first."));
        if (project is not null && !project.Regions.Contains(activeInstallation.Region, StringComparer.OrdinalIgnoreCase))
            throw new InvalidOperationException(T("Kies op het startscherm de SafeHouse-regio van dit project.", "Select this project's SafeHouse region on the welcome screen."));
    }

    private void ExportTexturePack()
    {
        if (project is not { } archive || textureMappings.Count == 0) throw new InvalidOperationException(T("Koppel eerst een vervanging aan een game-texture.",
            "Map a replacement to a game texture first."));
        if (textureMappings.Values.Any(asset => !archive.Entries.ContainsKey(asset)))
            throw new InvalidDataException(T("Vervang of ontkoppel de ontbrekende PNG's voordat je exporteert.",
                "Replace or unmap missing PNGs before exporting."));
        if (ChooseModExportPath(archive, texturePack: true) is { } destination) WriteTexturePack(destination);
    }

    private void WriteTexturePack(string file)
    {
        var replacements = textureMappings.ToDictionary(pair => pair.Key, pair => project!.Entries[pair.Value], StringComparer.OrdinalIgnoreCase);
        SafeHouseTexturePack.Save(file, project!.Manifest, replacements, SafeHouseModCover.ReadFrom(project!));
        RecordPackageExport(file);
        LogBuild(T($"SafeHouse-texturepack geëxporteerd · {replacements.Count} textures · {file}",
            $"SafeHouse texture pack exported · {replacements.Count} textures · {file}"));
    }

    private void TextureChannel(string channel)
    {
        if (texture is null) return;
        foreach (var button in new[] { ChannelRgba, ChannelRed, ChannelGreen, ChannelBlue, ChannelAlpha })
            button.Style = (Style)FindResource(channel == (string)button.Tag ? "Primary" : typeof(Button));
        if (channel == "rgba") { TextureImage.Source = texture; return; }
        var bitmap = new FormatConvertedBitmap(texture, PixelFormats.Bgra32, null, 0);
        var stride = bitmap.PixelWidth * 4;
        var bytes = new byte[bitmap.PixelHeight * stride];
        bitmap.CopyPixels(bytes, stride, 0);
        var component = channel switch { "r" => 2, "g" => 1, "b" => 0, _ => 3 };
        for (int index = 0; index < bytes.Length; index += 4)
        {
            bytes[index] = bytes[index + 1] = bytes[index + 2] = bytes[index + component];
            bytes[index + 3] = 255;
        }
        TextureImage.Source = BitmapSource.Create(bitmap.PixelWidth, bitmap.PixelHeight, bitmap.DpiX, bitmap.DpiY, PixelFormats.Bgra32, null, bytes, stride);
    }

    private static Brush MakeChecker()
    {
        var image = new DrawingGroup();
        Color[] colors = [Color.FromRgb(41, 38, 61), Color.FromRgb(151, 129, 199), Color.FromRgb(94, 139, 173), Color.FromRgb(167, 127, 124)];
        for (var y = 0; y < 8; y++) for (var x = 0; x < 8; x++)
            image.Children.Add(new GeometryDrawing(new SolidColorBrush(colors[(x + y) % 2 == 0 ? 0 : (x + 2 * y) % 3 + 1]), null, new RectangleGeometry(new Rect(x, y, 1, 1))));
        var brush = new DrawingBrush(image)
        {
            Viewport = new Rect(0, 0, 1, 1), ViewportUnits = BrushMappingMode.Absolute,
            Stretch = Stretch.Fill, TileMode = TileMode.Tile
        };
        brush.Freeze(); return brush;
    }

    private void OpenText(string file)
    {
        if (!CanOpenSource(file)) return;
        if (project is null && !IsCheckoutSource(file) && !IsRuntimeReference(file)) StartProject(T("Nieuw project", "New project"), "Creator", false, includeSourceExamples: false);
        if (current != "scripts") Show("scripts");
        if (current != "scripts") return;
        file = ResolveModRuntimeKey(file);
        if (sourcePath != file || CodeEditor.Document != activeScriptDocument?.Source) UseText(file);
        if (BrowserQuery.Text.Length == 0) FilterRows();
        SelectWorkspaceInTree("scripts");
    }

    private void UseText(string? file)
    {
        if (!CanOpenSource(file)) return;
        var document = file is null ? null : GetScriptDocument(file);
        loadingCode = true;
        var docs = current == "docs";
        if (!docs)
        {
            sourcePath = file;
            // Show("scripts") runs before the first file is known. Tab changes can also stay on this page.
            if (current == "scripts") UpdateWorkspaceHighlight();
        }
        var reference = IsRuntimeReference(file) || SdkHeaders.Is(file);
        CodeEditor.IsReadOnly = file is null || reference;
        CodeEditor.WordWrap = wrapSource;
        CodeEditor.Visibility = file is null ? Visibility.Collapsed : Visibility.Visible;
        HandbookView.Visibility = docs ? Visibility.Visible : Visibility.Collapsed;
        ScriptStartView.Visibility = !docs && file is null ? Visibility.Visible : Visibility.Collapsed;
        CodePosition.Visibility = file is null ? Visibility.Collapsed : Visibility.Visible;
        if (docs) RenderHandbook();
        else if (file is null) UpdateScriptStarter();
        HelpFileLabel.Visibility = docs ? Visibility.Collapsed : Visibility.Visible;
        HelpFileLabel.Text = docs ? $"Help / {helpChapter}.{settings.Language}.md"
            : file?.Replace("/", " / ") ?? T("Maak of importeer een bronbestand", "Create or import a source file");
        var nativeSplice = file is not null && SafeHouseSpliceScripts.IsSource(file);
        var checkout = IsCheckoutSource(file);
        var nativeCpp = file is not null && (checkout || reference || IsNativeSource(file));
        var glsl = GuestShaders.Source(file);
        var gadgetJson = file is not null && SafeHouseGadgetDefinitions.IsSource(file);
        GadgetSourceSettings.Visibility = !docs && gadgetJson ? Visibility.Visible : Visibility.Collapsed;
        OpenModValuesButton.Visibility = !docs && file is not null && ModValueForm.IsTarget(file) ? Visibility.Visible : Visibility.Collapsed;
        OpenModValuesButton.Content = T("Waardenformulier…", "Values form…");
        OpenModValuesButton.ToolTip = T("Bewerk de velden via het formulier van dit project.", "Edit the fields using this project’s form.");
        ImportScriptButton.Visibility = NewSourceButton.Visibility = docs || checkout || reference ? Visibility.Collapsed : Visibility.Visible;
        InsertButton.Visibility = file is null || glsl || nativeSplice || nativeCpp || gadgetJson || file == GuestWorkspace.Manifest ? Visibility.Collapsed : Visibility.Visible;
        CodeSourceLanguage.Text = docs ? "Markdown" : file is null ? "" : nativeSplice ? "Splice · Sly 3"
            : file == GuestShaders.Pipeline ? "JSON · Shader Studio" : glsl ? "GLSL · Shader Studio" : SdkHeaders.Is(file) ? T("C++ · SDK · alleen-lezen", "C++ · SDK · read-only")
            : checkout ? T("C++ · SafeHouse-checkout", "C++ · SafeHouse checkout") : nativeCpp ? T("C++ · Projectbron", "C++ · Project source")
            : gadgetJson ? "JSON · SafeHouse Jetpack"
            : file == SafeHouseLuaMods.ProjectSource ? "Lua · SafeHouse API 1" : IsLuaSource(file) ? "Lua 5.2" : "JSON";
        CodeEditor.SyntaxHighlighting = file is null ? null : file == GuestShaders.Pipeline ? jsonHighlighting : glsl ? glslHighlighting : nativeSplice ? splice : nativeCpp
            ? cppHighlighting : IsLuaSource(file) ? lua : jsonHighlighting;
        if (!docs)
            ScriptTabItems.ItemsSource = (file is null ? VisibleScriptFiles() : VisibleScriptFiles().Append(file).Distinct(StringComparer.Ordinal))
                .Select(path => new SourceTab(Path.GetFileName(path), path, file == path)).ToArray();
        SetCodeDocument(document, "");
        ShowShaderBar(!docs && glsl);
        SetSourceSearchMode();
        UpdateSourceTools();
        CopyButton.Visibility = docs && firstHandbookExample is not null ? Visibility.Visible : Visibility.Collapsed;
        CopyButton.Content = T("Kopieer eerste voorbeeld", "Copy first example");
        WorkspaceTitle.Text = docs ? $"≡  {HelpTitle(HelpChapters.Single(chapter => chapter.Id == helpChapter))}" : T("‹/›  Scripteditor", "‹/›  Script Editor");
        loadingCode = false;
        UpdateSymbols();
        UpdateScriptGraphSource();
        UpdateLuaDebuggerControls();
        UpdateSpliceEditorControl();
        UpdateNativeSourceControls();
        assistance?.DocumentChanged();
    }

    private void CodeChanged(object sender, EventArgs e)
    {
        if (!ready || loadingCode || CodeEditor.IsReadOnly || sourcePath is null || !CanOpenSource(sourcePath)) return;
        if (IsCheckoutSource(sourcePath))
        {
            builtRuntime = null;
            UpdateNativeSourceControls();
            QueueScriptAnalysis();
            return;
        }
        ApplySourceEdit(sourcePath, CodeEditor.Document);
    }

    private static IHighlightingDefinition LoadHighlighting(string name)
    {
        using var resource = Application.GetResourceStream(new Uri(name, UriKind.Relative)).Stream;
        using var reader = XmlReader.Create(resource);
        return HighlightingLoader.Load(reader, HighlightingManager.Instance);
    }

    private void EditorJump(int line)
    {
        line = Math.Clamp(line, 1, CodeEditor.Document.LineCount);
        CodeEditor.ScrollToLine(line);
        CodeEditor.CaretOffset = CodeEditor.Document.GetLineByNumber(line).Offset;
        CodeEditor.Focus();
        CodeEditor.TextArea.Caret.BringCaretToView();
    }
    private void CopyExample()
    {
        if (current == "docs" && firstHandbookExample is { } code) CopyHandbookExample(code);
    }

    private void Validate(bool checkBuildTarget = true)
    {
        if (project is null) { LogBuild(T("Open eerst een project.", "Open a project first."), OutputLevel.Warning); return; }
        if (checkBuildTarget && IsGuestProject)
        {
            _ = BuildActiveGuest();
            return;
        }
        if (checkBuildTarget && IsJetpackProject)
        {
            if (!jetpackValidationRunning) jetpackValidation = ValidateJetpackPackage();
            return;
        }
        lastValidationPassed = false;
        try
        {
            var parser = new Script(CoreModules.None);
            foreach (var file in ProjectScriptPaths())
            {
                if (SafeHouseSpliceScripts.IsSource(file) || IsNativeSource(file)) continue;
                try
                {
                    var source = project.ReadText(file);
                    if (source.Length == 0) continue;
                    if (IsLuaSource(file)) parser.LoadString(source, null, file);
                    else using (JsonDocument.Parse(source)) { }
                }
                catch (Exception issue) when (issue is SyntaxErrorException or JsonException or DecoderFallbackException)
                {
                    throw new InvalidDataException($"{file}: {issue.Message}", issue);
                }
            }
            ValidateProjectScene(project, scene);
            if (checkBuildTarget && SafeHouseNativeWorldProject.HasAtmosphere(project))
            {
                if (activeInstallation is not { } game || !SafeHouseNativeWorldProject.HasAtmosphere(project, game))
                    throw new InvalidDataException(T("Kies de editie met de bewaarde levelomgeving.", "Choose the edition with the saved level environment."));
                CheckWorldEditRegion(game);
                _ = SafeHouseNativeWorldProject.AtmospherePackageEntries(game, project.Entries).Count();
            }
            _ = SafeHouseGadgetDefinitions.Read(project);
            _ = SafeHousePlayerModelMod.Read(project);
            _ = SafeHouseVehicleAppearance.Read(project);
            lastValidationPassed = true;
        }
        finally { RefreshProjectOverview(); }
        LogBuild(T($"Controle geslaagd · {scene.Count} scène-objecten · Lua/JSON syntactisch geldig.",
            $"Validation passed · {scene.Count} scene objects · Lua and JSON syntax valid."));
        if (SafeHouseSpliceScripts.Origins(project).Length > 0)
            LogBuild(T("Controleer originele Splice-bronnen in de editor. Een runtime-export valideert alle gewijzigde Splice-bronnen.",
                "Check original Splice sources in the editor. A runtime export validates all changed Splice sources."));
        if (ProjectScriptPaths().Any(IsNativeSource))
            LogBuild(IsGuestProject
                ? T("Kies Bouwen om de mod te compileren.", "Choose Build to compile the mod.")
                : T("Project-C++ blijft bewerkbare bron in .slyn en SDK-pakketten.",
                    "Project C++ stays editable source in .slyn and SDK packages."));
    }

    private async Task Smoke(string output)
    {
        Directory.CreateDirectory(output);
        previewCache = new SafeHouseWorldPreviewCache(Path.Combine(output, "world-cache"));
        Run("larger");
        if (FontSize != 13) throw new InvalidOperationException("Instellingsmenu wijzigde de lettergrootte niet.");
        Run("language-en");
        if (SettingsMenu.Header.ToString() != "_Settings" || LanguageEn.IsChecked != true
            || FileMenu.Header.ToString() != "_File" || ProjectExplorerHeading.Text != "Project Explorer"
            || (string)SaveProjectButton.ToolTip != "Save project · Ctrl+S" || WireFlag.Content.ToString() != "Wireframe"
            || UnlitFlag.Content.ToString() != "Unlit")
            throw new InvalidOperationException("Engels geselecteerd maar niet toegepast op menu, werkbalk en editor.");
        await Capture(Path.Combine(output, "00-welcome-en.png"));
        Run("language-nl"); Run("default-font");
        if (FileMenu.Header.ToString() != "_Bestand" || ProjectExplorerHeading.Text != "Projectverkenner")
            throw new InvalidOperationException("Nederlands werd niet hersteld.");
        await Capture(Path.Combine(output, "01-start.png"));
        foreach (var install in installedGames.ToArray())
        {
            UseInstallation(install);
            Show("worlds");
            if (BrowserRows.Items.Count != install.Worlds.Count || !BottomTarget.Text.Contains(GameLabel(install), StringComparison.Ordinal))
                throw new InvalidOperationException("De SDK-wereldlijst volgt de actieve installatie niet.");
            var sampleWorld = install.Worlds.FirstOrDefault(world => world.Code == "v_ext") ?? install.Worlds[0];
            BrowserRows.SelectedItem = BrowserRows.Items.Cast<BrowserItem>().Single(item => item.Value == sampleWorld.Record.ToString(CultureInfo.InvariantCulture));
            if (activeWorld != sampleWorld || !WorldMapPane.IsVisible)
                throw new InvalidOperationException("Een kaart opent niet rechtstreeks in de kaartweergave.");
            await worldIndexTask;
            await worldPreviewTask;
            if (File.Exists(install.RuntimePath) && sampleWorld.Code == "v_ext"
                && WorldPreviewImage.Source is not BitmapSource { PixelWidth: 1200, PixelHeight: 720 })
                throw new InvalidOperationException("De kaartweergave bevat geen originele SafeHouse-render. " + WorldPreviewStatus.Text);
            await Capture(Path.Combine(output, $"world-preview-{install.Region}.png"));
            if (install.Region == "Europe")
            {
                var previousWidth = BrowserColumn.Width;
                var previousHeight = Shell.RowDefinitions[4].Height;
                Run("focus-editor");
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                if (BrowserColumn.ActualWidth != 0 || OutputPane.IsVisible || !WorldMapPane.IsVisible || activeWorld != sampleWorld)
                    throw new InvalidOperationException("De vergrote wereldeditor verliest de kaart of toont de zijpanelen.");
                await Capture(Path.Combine(output, "world-expanded-Europe.png"));
                Run("focus-editor");
                if (!OutputPane.IsVisible || BrowserColumn.Width != previousWidth || Shell.RowDefinitions[4].Height != previousHeight)
                    throw new InvalidOperationException("De vergrote editor herstelt de paneelindeling niet.");
            }
            ShowWorldTab(map: false);
            if (openWorld is null || openWorld.Code != sampleWorld.Code || openWorld.Groups.Length < 2 || !WorldContents.IsVisible
                || WorldGroups.SelectedItem is not SafeHouseWorldBridge.Group { ObjectCount: > 0 } group)
                throw new InvalidOperationException("De gekoppelde SafeHouse-editorcore levert geen wereldgroepen aan Sly SDK.");
            var otherGroup = openWorld.Groups.First(candidate => candidate != group && candidate.ObjectCount > 0);
            var sampleObject = otherGroup.Objects.First();
            WorldObjectQuery.Text = sampleObject.Oid.ToString(CultureInfo.InvariantCulture);
            WorldObjects.SelectedItem = WorldObjects.Items.Cast<WorldObjectRow>().First(row => row.Group == otherGroup && row.Object == sampleObject);
            if (!InspectorDetails.Text.Contains($"OID {sampleObject.Oid}", StringComparison.Ordinal) || !InspectorDetails.Text.Contains(otherGroup.DisplayName, StringComparison.Ordinal))
                throw new InvalidOperationException("Een origineel object bereikt de wereldinspector niet.");
            WorldObjectQuery.Clear();
            await Capture(Path.Combine(output, $"worlds-{install.Region}.png"));
        }
        StartProject("Harbor Workshop", "Sly SDK", true);
        Show("scene");
        FitModels();
        var crate = scene.Single(item => item.Name == "Wooden crate");
        SetSelection(crate);
        ApplyTransform(crate, crate.Place with { X = 0.39 });
        ChangeHistory(false); ChangeHistory(true);
        if (Math.Abs(crate.Place.X - 0.39) > 0.00001 || hitObjects.Count < 6) throw new InvalidOperationException("GLB-selectie of transform heeft niet gewerkt.");
        var wireTimer = Stopwatch.StartNew();
        WireFlag.IsChecked = true;
        ViewportMode(WireFlag, new RoutedEventArgs());
        var wireMilliseconds = wireTimer.ElapsedMilliseconds;
        File.WriteAllText(Path.Combine(output, "wireframe-ms.txt"), $"{wireMilliseconds} ms · {Lines.Points.Count} points");
        if (Lines.Points.Count == 0 || !Lines.Points.IsFrozen)
            throw new InvalidOperationException("Wireframe moet één voltooide collectie aan de viewport geven.");
        WireFlag.IsChecked = false;
        ViewportMode(WireFlag, new RoutedEventArgs());
        if (Lines.Points.Count != 0) throw new InvalidOperationException("Wireframe blijft zichtbaar na uitschakelen.");
        await Capture(Path.Combine(output, "02-scene.png"));
        Show("assets");
        AssetSource.SelectedIndex = 0;
        if (ProjectTree.Items[0] is TreeViewItem root)
        {
            var meshes = root.Items.OfType<TreeViewItem>().SelectMany(folder => folder.Items.OfType<TreeViewItem>())
                .Single(item => item.Tag is "assets");
            updatingProjectTree = true;
            meshes.IsSelected = true;
            updatingProjectTree = false;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (meshes.Template.FindName("NodeSurface", meshes) is not Border { Background: SolidColorBrush selectionBrush }
                || selectionBrush.Color != Color.FromRgb(57, 44, 102))
                throw new InvalidOperationException("De projectboom gebruikt geen leesbare donkere selectie.");
        }
        if (FindName("AssetTiles") is not ListBox tiles || !tiles.IsVisible)
            throw new InvalidOperationException("De assetswerkruimte mist het zichtbare miniatuurraster.");
        BrowserQuery.Text = "vault-door";
        if (tiles.Items.Count != 1 || tiles.Items[0] is not BrowserItem { Thumbnail: not null })
            throw new InvalidOperationException("Het miniatuurraster vindt geen unieke vault-door.");
        tiles.SelectedIndex = 0;
        if (SceneVisual.Content.Bounds.IsEmpty || InspectorName.Text != "vault-door.glb")
            throw new InvalidOperationException("Een rasterselectie opent het GLB niet in preview en inspector.");
        BrowserQuery.Text = "qqq-asset-niet-bestaand";
        if (tiles.Items.Count != 0 || !AssetEmpty.IsVisible || SceneVisual.Content is not null)
            throw new InvalidOperationException("Een lege zoekopdracht laat een verouderde assetpreview staan.");
        BrowserQuery.Clear();
        tiles.SelectedItem = tiles.Items.Cast<BrowserItem>().Single(item => item.Label == "vault-door");
        var sourceModel = (BrowserItem)tiles.SelectedItem;
        var slot = ((MaterialSwatch)MaterialSwatches.SelectedItem).Index!.Value;
        var editedTint = Color.FromRgb(99, 164, 116);
        ApplyMaterial(sourceModel, slot, editedTint, null);
        if (ReadAsset(sourceModel).First(part => part.MaterialIndex == slot).Color != editedTint)
            throw new InvalidOperationException("De aangepaste basiskleur ontbreekt in het projectmodel.");
        await Capture(Path.Combine(output, "03-assets.png"));
        var originalEntries = project!.Entries.Count;
        var originalObjects = scene.Count;
        Run("add");
        if (scene.Count != originalObjects + 1 || project.Entries.Count != originalEntries || scene[^1].Asset != "assets/models/vault-door.glb")
            throw new InvalidOperationException("Het plaatsen van een projectmodel moet dezelfde bron gebruiken.");
        project.Entries["assets/textures/dark-wood-albedo.png"] = File.ReadAllBytes(Path.Combine(Assets, "Textures", "dark-wood-albedo.png"));
        Show("textures");
        AssetSource.SelectedIndex = 0;
        if (texture is not { PixelWidth: 512 }) throw new InvalidOperationException("Originele kittexture ontbreekt.");
        TextureChannel("r");
        if (activeInstallation is { } testInstallation && Directory.Exists(Path.Combine(testInstallation.DataDirectory, "Textures")))
        {
            AssetSource.SelectedIndex = 1;
            BrowserQuery.Text = "000daebd420aebeb";
            await pendingBrowserSelection;
            if (tiles.Items.Count != 1 || !IsGameTexture(textureAsset))
                throw new InvalidOperationException("De originele gametexture ontbreekt in de SDK-catalogus.");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            tiles.UpdateLayout();
            if (tiles.ItemContainerGenerator.ContainerFromIndex(0) is not ListBoxItem gameTile)
                throw new InvalidOperationException("De originele texturetegel is onbereikbaar.");
            SetTextureFileMenu(gameTile, null!);
            if (gameTile.ContextMenu.Items[0] is not MenuItem { IsEnabled: true })
                throw new InvalidOperationException("De texturetegel mist het contextmenu voor de foto-editor.");
            var original = File.ReadAllBytes(textureAsset!.Value);
            textureEdit = CreateTextureEdit(textureAsset, null, original);
            var replacement = Path.Combine(Assets, "Textures", "dark-wood-albedo.png");
            File.Copy(replacement, textureEdit.Path, overwrite: true);
            ApplySavedTexture(GetTextureEdit());
            if (!File.ReadAllBytes(Path.Combine(testInstallation.DataDirectory, "Textures",
                    "128x128_000daebd420aebeb.png")).AsSpan().SequenceEqual(original)
                || textureAsset is not { FromProject: true } || texture is not { PixelWidth: 512 })
                throw new InvalidOperationException("De texturebewerking is niet als aparte projectlaag bewaard.");
        }
        const string Target = "128x128_000daebd420aebeb.png";
        if (activeInstallation is not null)
        {
            RegisterTextureMapping(Target, new BrowserItem("dark-wood-albedo", Path.Combine(Assets, "Textures", "dark-wood-albedo.png")));
            var textureMod = Path.Combine(output, "Harbor-Workshop-Textures.sly3mod");
            WriteTexturePack(textureMod);
            using var zip = System.IO.Compression.ZipFile.OpenRead(textureMod);
            if (zip.GetEntry("files/Textures/" + Target) is not { Length: > 0 }) throw new InvalidOperationException("Native texture-export ontbreekt.");
        }
        await Capture(Path.Combine(output, "04-textures.png"));
        OpenText(ScriptFiles[0]);
        CodeEditor.Document.Insert(CodeEditor.Document.TextLength, "\n-- Native opslagtest\n");
        Validate();
        await Capture(Path.Combine(output, "05-scripts.png"));
        Show("docs");
        OpenHelpChapter("Scripts");
        if (BrowserRows.Items.Count != HelpChapters.Length || !HandbookView.IsVisible || CodeEditor.IsVisible || CopyButton.Visibility != Visibility.Visible)
            throw new InvalidOperationException("De ingebouwde hoofdstukken of kopieerbare voorbeelden ontbreken.");
        BrowserQuery.Text = "Splice";
        if (!BrowserRows.Items.Cast<BrowserItem>().Any(item => item.Value == "Scripts"))
            throw new InvalidOperationException("De documentatiezoekfunctie kan Splice niet vinden.");
        BrowserQuery.Clear();
        await Capture(Path.Combine(output, "06-documentatie.png"));
        var saved = Path.Combine(output, "Harbor-Workshop.slyn");
        var mod = Path.Combine(output, "Harbor-Workshop.sly3mod");
        WriteProject(saved, false); WriteProject(mod, true);
        Open(saved);
        if (scene.Single(item => item.Name == "Wooden crate").Place.X != 0.39 || !project!.ReadText(ScriptFiles[0]).Contains("Native opslagtest", StringComparison.Ordinal))
            throw new InvalidOperationException("Projectroundtrip verloor transform of broncode.");
        if (ProjectArchive.Load(mod).Entries.ContainsKey("editor/session.json")
            || (activeInstallation is not null && !textureMappings.ContainsKey(Target))) throw new InvalidOperationException("Projectroundtrip of export van editorgegevens is niet correct.");
        if (GltfModels.Read(project!.Entries[sourceModel.Value]).First(part => part.MaterialIndex == slot).Color != editedTint)
            throw new InvalidOperationException("Het project verloor de bewerkte GLB bij het heropenen.");
        Width = 1280; Height = 720;
        Show("home");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (RecentProjects.ItemContainerGenerator.ContainerFromIndex(0) is not ListBoxItem recent)
            throw new InvalidOperationException("Het opgeslagen project ontbreekt in Recente projecten.");
        SetRecentProjectMenu(recent, null!);
        if (recent.ContextMenu.Items.Count != 5)
            throw new InvalidOperationException("De contextacties voor recente projecten ontbreken.");
        await Capture(Path.Combine(output, "07-start-1280.png"));
        Show("textures");
        AssetSource.SelectedIndex = 0;
        BrowserQuery.Text = Target;
        if (activeInstallation is not null && (tiles.Items.Count != 1 || texture is not { PixelWidth: 512 } || textureAsset is not { FromProject: true }))
            throw new InvalidOperationException("De opgeslagen projecttexture ontbreekt in het raster.");
        BrowserQuery.Clear();
        await Capture(Path.Combine(output, "08-textures-1280.png"));
        if (installedGames.FirstOrDefault(game => game.Region == "Europe") is { } palInstall) UseInstallation(palInstall);
        Run("characters");
        await AwaitCharacterLibrary();
        if (tiles.Items.Cast<BrowserItem>().FirstOrDefault(item => item.Label == "Doberman Guard") is { } pal)
        {
            tiles.SelectedItem = pal;
            if (SceneVisual.Content?.Bounds.IsEmpty != false)
                throw new InvalidOperationException("Een lokaal PAL-model opent niet vanuit het raster.");
            if (Path.GetFileName(pal.Value).Contains(".textured-", StringComparison.Ordinal)
                && (MaterialTextureImage.Source is not BitmapSource { PixelWidth: 256, PixelHeight: 128 }
                    || SceneVisual.Content is not Model3DGroup model
                    || !model.Children.OfType<GeometryModel3D>().Any(mesh =>
                        mesh.Material is DiffuseMaterial { Brush: ImageBrush { ViewportUnits: BrushMappingMode.Absolute } })))
                throw new InvalidOperationException("De Doberman-preview toont de originele PAL-albedo niet in materiaalpaneel en viewport.");
            RigFlag.IsChecked = true;
            ShowRigLines(this, new RoutedEventArgs());
            if (rigPreview is not { Skins: > 0, Joints.Length: > 0 } || !RigPanel.IsVisible || RigLines.Points.Count < 2)
                throw new InvalidOperationException("Het echte Doberman-skelet ontbreekt in de SDK.");
            await Capture(Path.Combine(output, "09-pal-asset-1280.png"));
            RigFlag.IsChecked = false;
            ShowRigLines(this, new RoutedEventArgs());
            if (MaterialSwatches.SelectedItem is MaterialSwatch { Index: int material, Albedo: not null })
            {
                var albedo = File.ReadAllBytes(Path.Combine(Assets, "Textures", "purple-fabric-albedo.png"));
                var copy = ApplyMaterial(pal, material, null, albedo);
                if (GltfModels.Read(project.Entries[copy]).First(part => part.MaterialIndex == material).BaseColor?.SourcePixels.PixelWidth != 512)
                    throw new InvalidOperationException("Het oorspronkelijke glTF-model is niet als draagbare GLB met vervangende texture opgeslagen.");
            }
        }
        if (activeInstallation is { Region: "Europe" } && FindPalMeshDirectory() is not null)
        {
            AssetSource.SelectedIndex = 1;
            BrowserQuery.Text = "v_door_apt";
            if (tiles.Items.Cast<BrowserItem>().FirstOrDefault(IsPalObj) is not { } door)
                throw new InvalidOperationException("De SDK vindt het oorspronkelijke Venetiaanse OBJ-model niet.");
            tiles.SelectedItem = door;
            await pendingBrowserSelection;
            var mesh = ReadAsset(door);
            if (mesh.Sum(part => part.Triangles) == 0 || !GalleryAdd.IsEnabled)
                throw new InvalidOperationException("Een origineel PAL-mesh opent niet of de plaatsknop ontbreekt.");
            await Capture(Path.Combine(output, "10-pal-obj-1280.png"));
            Run("add");
            if (scene.Last().Name != door.Label
                || GltfModels.Read(project!.Entries[scene.Last().Asset]).Sum(part => part.Triangles) != mesh.Sum(part => part.Triangles))
                throw new InvalidOperationException("De PAL-mesh gaat verloren bij plaatsing als GLB.");
        }
        await SmokeWorldEdits(output);
        File.WriteAllText(Path.Combine(output, "smoke-pass.txt"), "PASS · WPF · NL/EN · original worlds and focus mode · editable materials and local OBJ placement · PNG work copy and texture pack · original files untouched · recent project menu · searchable handbook and Lua/JSON · .slyn and .sly3mod");
    }

    private async Task Capture(string path)
    {
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        await Task.Delay(300);
        var dpi = VisualTreeHelper.GetDpi(Shell);
        var bitmap = new RenderTargetBitmap((int)(Shell.ActualWidth * dpi.DpiScaleX), (int)(Shell.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
        bitmap.Render(Shell);
        var encoder = new PngBitmapEncoder(); encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var stream = File.Create(path); encoder.Save(stream);
    }

    private void RefreshHome()
    {
        RefreshWelcomeLanguage();
        SetHubPage(hubPage);
        RecentProjects.ItemsSource = settings.Recent.ToArray();
        UpdateInstallationControls();
    }

    private void Log(string message, bool error = false) =>
        AppendOutput(message, error ? OutputLevel.Error : OutputLevel.Info, false);

    private void LogBuild(string message, OutputLevel level = OutputLevel.Info) => AppendOutput(message, level, true);

    private void AppendOutput(string message, OutputLevel level, bool build)
    {
        Status.Text = message;
        Status.ToolTip = null;
        OutputPane.Append(message, level, build);
    }

    private void Try(Action action, bool build = false)
    {
        try { action(); }
        catch (OperationCanceledException issue) { Log(issue.Message); }
        catch (Exception issue) { AppendOutput(issue.Message, OutputLevel.Error, build); }
    }
    private string? OpenFile(string title, string filter) {
        var picker = new OpenFileDialog { Title = title, Filter = filter, CheckFileExists = true };
        PortableProjects.Configure(picker);
        return picker.ShowDialog(this) == true ? picker.FileName : null;
    }
    private bool ConfirmClose()
    {
        if (!CanCloseNativeWorld() || !LeavePlatformMode()) return false;
        if (modified && !ConfirmUnsavedProject()) return false;
        if (LiveWorldVisible) ShowWorldTab(map: true);
        StopNativeWorld();
        return true;
    }
    private Settings LoadSettings()
    {
        if (IsSmokeTest()) return new();
        var result = preferences.Load(out var warning);
        if (warning != null) Loaded += (_, _) => Log(warning, true);
        return result;
    }
    private static bool IsSmokeArgument(string argument) => argument is "--smoke-actor-v1" or "--smoke-model-studio" ||
        argument is "--smoke-shader-shadows" or "--smoke-studio-assistant" ||
        argument is "--smoke-rig-drag" ||
        argument is "--smoke-source-inventory" ||
        argument is "--smoke-blender-builder" ||
        argument is "--smoke-mesh-browser-v2" ||
        argument is "--smoke-level-picker" ||
        argument is "--smoke-mod-library-locations" ||
        argument is "--smoke-animation-catalog" ||
        argument is "--smoke-motion-other" ||
        argument is "--smoke-project-steps" ||
        argument is "--smoke-campaign" ||
        argument is "--smoke-universal-home" ||
        argument is "--smoke-bentley-routes" ||
        argument is "--smoke-texture-conflict" ||
        argument is "--smoke-scene-tree-contract" ||
        argument is "--smoke-logic-backend" ||
        argument is "--smoke-logic-studio" ||
        argument is "--smoke-logic-guest" ||
        argument is "--smoke-rig-span" ||
        argument is "--smoke-logic-vehicle" ||
        argument is "--smoke-library-solo" ||
        argument is "--smoke-handbook" ||
        argument is "--smoke-component-wizard-v2" ||
        argument is "--smoke-rig-sources" ||
        argument is "--smoke-rig-sources-game" ||
        argument is "--smoke-mobility" ||
        argument is "--smoke-explorer-workbench" ||
        argument is "--smoke-shader-ray" ||
        argument is "--smoke-shader-lut" or "--smoke-shader-images" or "--smoke-shader-explorer" or "--smoke-shader-stage" ||
        argument is "--smoke-shader-studio" or "--smoke-shader-f5" or "--smoke-shader-capture" or "--smoke-shader-v2" or "--smoke-shader-lights" or "--smoke-shader-replay" or "--smoke-shader-position" or "--smoke-shader-cinematic" ||
        argument is "--smoke-level-shell-v1" or "--smoke-editor-play" or "--smoke-editor-input" or "--smoke-model-blank-v1" ||
        argument is "--smoke-atmosphere-v1" or "--smoke-water-light" ||
        argument is "--smoke-level-clips-v1" ||
        argument is "--smoke-model-inspector-v1" ||
        argument is "--smoke-vehicle-hud-v1" ||
        argument is "--smoke-model-library-v1" ||
        argument is "--smoke-mesh-access-v1" ||
        argument is "--smoke-ide-v1" or "--smoke-components-v1" or "--smoke-live-v1" or "--smoke-runtime-v1" or "--smoke-release-v1" ||
        argument is "--smoke-workbench-v1" or "--smoke-level-v1" or "--smoke-rig-v1" ||
        argument is "--smoke-project-browser" or "--smoke-explorer-class" or "--smoke-permission-hints" or "--smoke-model-textures" or "--smoke-linked-assets" or "--smoke-linked-models" or "--smoke-gadget-code" or "--smoke-runtime-catalog" or "--smoke-bundled-samples" or "--smoke-game-samples" or "--smoke-gadget-samples" or "--smoke-c-guest" or "--smoke-external-changes" or "--smoke-shortcuts" or "--smoke-layouts" or "--smoke-dev-reload" or "--smoke-cpp-editing" or "--smoke-model-bindings" or "--smoke-character-grid" or "--smoke-alpha-projects" ||
        argument is "--smoke-guest-level" or "--smoke-prefabs" or "--smoke-breakable" or "--smoke-scene-context" or "--smoke-live-view" or "--smoke-live-camera" or "--smoke-viewport" or "--smoke-model-recovery" or "--smoke-world-recovery" or "--smoke-recovery" or "--smoke-recovery-writer" or "--smoke" or "--smoke-character-variants" or "--smoke-scene-tools" or "--smoke-navigation" or "--smoke-dev-inspect" or "--smoke-dev-camera" or "--smoke-free-roam" or "--smoke-dependency-f5" or "--smoke-guest-dependencies" or "--smoke-guest-library-ui" or "--smoke-guest-library-play" or "--smoke-behavior-projects" or "--smoke-platform-mode" or "--smoke-guest-project" or "--smoke-native-source" or "--smoke-world-edits" or "--smoke-world-meshes" or "--smoke-rig" or "--smoke-workbench" or "--smoke-script-panels" or "--smoke-assets"
            or "--smoke-texturepack" or "--smoke-lua-mod" or "--smoke-lua-debugger" or "--smoke-splice" or "--smoke-splice-symbols"
            or "--smoke-native-world-snapshot" or "--smoke-native-world-view" or "--smoke-project-creation" or "--smoke-explorer" or "--smoke-authoring" or "--smoke-stock-gadget"
            or "--smoke-custom-gadgets" or "--smoke-jetpack-workspace" or "--smoke-value-forms" or "--smoke-jetpack-walkthrough" or "--smoke-player-model" or "--smoke-rig-playtest"
            or "--smoke-texture-adjustments"
            or "--smoke-examples-v2" or "--smoke-beginner-examples" or "--smoke-hello-world";
    private static bool IsSmokeTest() => Environment.GetCommandLineArgs().Any(IsSmokeArgument);
    private void WriteSettings()
    {
        if (IsSmokeTest()) return;
        if (preferences.Save(settings) is { } warning) Log(warning, true);
    }
    private string T(string nl, string en) => settings.Language == "en" ? en : nl;
    private void ChangeScale(int amount) { settings.FontSize = Math.Clamp(settings.FontSize + amount, 10, 16); ApplyPreferences(); WriteSettings(); }
    private void ApplyPreferences()
    {
        FontSize = settings.FontSize; CodeEditor.FontSize = settings.FontSize + 1;
        ApplyExplorerTypography();
        FitAssetButtons();
        if (uiLanguage == settings.Language) return;
        uiLanguage = settings.Language;
        localization.Apply(uiLanguage == "en");
        if (nativeWorldSession is { } session) Try(() => WriteNativeWorldLanguage(session));
        OutputPane.SetLanguage(uiLanguage == "en");
        ScriptGraphPane.SetLanguage(uiLanguage == "en");
        UpdateScriptPreviewControls();
        UpdateOverviewLanguage();
        UpdateToolbarLanguage();
        UpdateSceneSelectionControls();
        UpdateNativeSourceControls();
        UpdateActionTooltips();
        ExportSdkProjectMenu.Header = T("Deel SDK-projectpakket…", "Share SDK project package…");
        RuntimeLuaMenu.Header = T("Lua-wereldhook toevoegen", "Add Lua world hook");
        HudMessagePresetMenu.Header = T("HUD-bericht maken…", "Create HUD message…");
        StockGadgetMenu.Header = T("Origineel gadget bewerken…", "Edit original gadget…");
        CustomGadgetMenu.Header = T("Eigen gadgets…", "Custom gadgets…");
        ModValueFormMenu.Header = T("Ontwerp waardenformulier…", "Design values form…");
        PlayerModelMenu.Header = T("Speelbaar model…", "Playable model…");
        UpdateEditorFocusButton();
        LanguageNl.IsChecked = settings.Language == "nl";
        LanguageEn.IsChecked = settings.Language == "en";
        RefreshHome(); UpdateTree(); UpdateLibraryLabels();
        if (current == "docs") { RefreshBrowser(); UseText(null); }
        if (current == "scene") WorkspaceTitle.Text = "◇  " + T("Scène-editor", "Scene editor");
        if (current == "worlds")
        {
            WorkspaceTitle.Text = T("Wereldeditor", "Level editor");
            DisplayWorld(activeWorld);
        }
        if (current == "scripts")
        {
            WorkspaceTitle.Text = T("‹/›  Scripteditor", "‹/›  Script Editor");
            UpdateScriptWorkspaceLanguage();
            ShowShaderBar(GuestShaders.Source(sourcePath));
            if (ScriptStartView.IsVisible) UpdateScriptStarter();
            UpdateSymbols();
            FilterRows();
        }
        if (current == "worlds")
        {
            WorkspaceTitle.Text = T("▦  Wereldcatalogus", "▦  World browser");
            DisplayWorld(activeWorld);
        }
        if (InAssetLibrary) RefreshAssetLanguage();
        RefreshLayoutLabels();
        RefreshShortcutLabels();
    }

    private static string Format(double value) => value.ToString("0.###", CultureInfo.InvariantCulture);
    private double Number(string value) => (double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var result)
        || double.TryParse(value, NumberStyles.Float, CultureInfo.GetCultureInfo(settings.Language), out result)) && double.IsFinite(result)
        ? result : throw new InvalidDataException(T("Voer een geldig getal in, bijvoorbeeld 1,25.", "Enter a valid number, such as 1.25."));
    private static string SafeName(string value) => Regex.Replace(value, @"[^\p{L}\p{Nd}_-]+", "-").Trim('-') is { Length: > 0 } name ? name : "sly-project";
    private static Matrix3D Matrix(Placement place) { var matrix = Matrix3D.Identity; matrix.Scale(new Vector3D(place.Scale, place.Scale, place.Scale)); matrix.Rotate(new Quaternion(new Vector3D(0, 1, 0), place.Rotation)); matrix.Translate(new Vector3D(place.X, place.Y, place.Z)); return matrix; }

    private sealed record ExplorerEntry(string Label, Geometry Icon, Brush Color)
    {
        public string Detail { get; init; } = "";
        public FontWeight Weight { get; init; } = FontWeights.Normal;
        public bool Pinned { get; init; }
        public TextWrapping Wrapping { get; init; }
    }
    private sealed record BrowserItem(string Label, string Value, int Line = 0, ImageSource? Thumbnail = null, string Source = "",
        bool FromProject = false, string? CatalogTarget = null, SafeHouseCharacterIndex.Actor? Actor = null, VehicleTile? Vehicle = null, TextureUse? Usage = null)
    {
        public string Description => Usage is null ? Label : string.Join("\n", Usage.Users.Select(u => u.Label));
        public bool IsSourceRecord => Actor is not null;
        public GameTile? Gallery { get; init; }
        private readonly ImageSource? originalThumbnail = Thumbnail;
        public ImageSource? Thumbnail { get => Gallery?.Image ?? originalThumbnail; init => originalThumbnail = value; }
    }
    private sealed record AssetFact(string Label, string Value);
    private sealed record Placement(double X, double Y, double Z, double Rotation, double Scale);
    private sealed class SceneItem(string id, string name, string asset, Placement place)
    {
        public string Id { get; set; } = id;
        public string Name { get; set; } = name;
        public string Asset { get; set; } = asset;
        public Placement Place { get; set; } = place;
    }
    private const string MissionTemplate = """
        -- Mission.lua · Harbor Workshop
        -- Scriptvoorbeeld voor SDK-validatie.

        local Mission = {}
        local Objective = {
            ARRIVAL = "arrival",
            INSPECT = "inspect_harbor",
            EXIT = "return_to_dock"
        }

        local function new_state()
            return {
                current = Objective.ARRIVAL,
                complete = false,
                progress = 0
            }
        end

        function Mission.on_start(context)
            local state = new_state()
            return state
        end

        function Mission.on_objective(state, id)
            if id == Objective.ARRIVAL then
                state.current = Objective.INSPECT
            elseif id == Objective.INSPECT then
                state.current = Objective.EXIT
            else
                state.complete = true
            end
            state.progress = state.progress + 1
            return state
        end

        return Mission
        """;
}
