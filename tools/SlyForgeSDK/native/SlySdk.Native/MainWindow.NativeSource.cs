using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit.Document;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string NativeCheckoutPrefix = "safehouse/";
    private const string JetpackEngineFile = NativeCheckoutPrefix + "Sly3-Release/gadget.cpp";
    private static readonly UTF8Encoding NativeEncoding = new(false, true);
    private static readonly Regex CompilerLocation = new(
        @"^(?<file>.+?)(?::(?<line>\d+)(?::\d+)?\s*:|\((?<line>\d+)(?:,\d+)?\)\s*:)\s*(?<severity>fatal error|error|warning)\b",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private readonly Dictionary<string, NativeSourceDocument> checkoutDocuments = new(StringComparer.OrdinalIgnoreCase);
    private CancellationTokenSource? nativeBuildCancellation;
    private string? builtRuntime;
    private IReadOnlyList<string>? builtRuntimeDependencies;
    private NativeBuildDisplay? nativeContextBuild;
    private int checkoutGeneration;

    private static bool IsCheckoutSource(string? path) =>
        path?.StartsWith(NativeCheckoutPrefix, StringComparison.Ordinal) == true;

    private (string Source, string Build)? CurrentCppCheckout() =>
        platformDeveloperMode && IsCheckoutSource(sourcePath) && settings.NativeSourceDirectory is { } source && settings.NativeBuildDirectory is { } build
            ? (source, build) : null;

    private string? ResolveCheckoutSource(string? logical)
    {
        if (!platformDeveloperMode || !IsCheckoutSource(logical) || settings.NativeSourceDirectory is not { } directory) return null;
        var relative = logical![NativeCheckoutPrefix.Length..];
        if (Path.IsPathRooted(relative) || relative.Split('/', '\\').Any(part => part is "." or ".." or ""))
            return null;
        var absolute = Path.GetFullPath(Path.Combine(directory, relative));
        if (Path.GetExtension(absolute).ToLowerInvariant() is not (".cpp" or ".cc" or ".cxx" or ".c" or ".h" or ".hpp" or ".inl" or ".inc"))
            return null;
        return File.Exists(absolute) ? absolute : null;
    }

    private string? CheckoutSourceKey(string file)
    {
        if (settings.NativeSourceDirectory is not { } root) return null;
        var relative = Path.GetRelativePath(root, file).Replace('\\', '/');
        var key = NativeCheckoutPrefix + relative;
        return ResolveCheckoutSource(key) is null ? null : key;
    }

    private ScriptDocumentState GetCheckoutDocument(string path)
    {
        if (!platformDeveloperMode) throw new InvalidOperationException();
        if (checkoutDocuments.TryGetValue(path, out var document)) return document.Editor;
        var file = ResolveCheckoutSource(path) ?? throw new FileNotFoundException(
            T("C++-bronbestand ontbreekt in de gekoppelde SafeHouse-checkout.",
              "The C++ source file is missing from the connected SafeHouse checkout."), path);
        var bytes = File.ReadAllBytes(file);
        var bom = bytes.AsSpan().StartsWith(Encoding.UTF8.Preamble);
        var source = NativeEncoding.GetString(bytes.AsSpan(bom ? Encoding.UTF8.Preamble.Length : 0));
        var state = new ScriptDocumentState(new TextDocument(source));
        checkoutDocuments.Add(path, new NativeSourceDocument(file, state, bytes, source, bom));
        return state;
    }

    private void OpenJetpackEngine(bool jumpToFlight = true)
    {
        if (!platformDeveloperMode) return;
        if (settings.NativeSourceDirectory is null)
        {
            if (!ChooseNativeSourceDirectory()) return;
        }
        OpenText(JetpackEngineFile);
        if (!jumpToFlight) return;
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, () =>
        {
            if (current != "scripts" || sourcePath != JetpackEngineFile) return;
            var index = JetpackRuntimeSource.FindEntry(CodeEditor.Text);
            if (index >= 0) EditorJump(CodeEditor.Document.GetLineByOffset(index).LineNumber);
        });
    }

    private bool ChooseNativeSourceDirectory()
    {
        if (!platformDeveloperMode) return false;
        if (nativeBuildCancellation is not null) return false;
        var picker = new OpenFolderDialog
        {
            Title = T("Kies de SafeHouse-bronmap", "Choose the SafeHouse source folder"),
            InitialDirectory = settings.NativeSourceDirectory ?? "",
            Multiselect = false
        };
        return picker.ShowDialog(this) == true && LinkNativeCheckout(picker.FolderName, null);
    }

    private async Task ConfigureNativeCheckout(bool openJetpack = false)
    {
        if (nativeBuildCancellation is not null || !ChooseNativeSourceDirectory()) return;
        await ConfigureLinkedNativeCheckout();
        if (openJetpack && settings.NativeBuildDirectory is not null) OpenJetpackEngine();
    }

    private async Task ConfigureLinkedNativeCheckout()
    {
        if (!platformDeveloperMode) return;
        if (settings.NativeSourceDirectory is not { } source || nativeBuildCancellation is not null) return;
        using var stop = new CancellationTokenSource();
        nativeBuildCancellation = stop;
        UpdateNativeSourceControls();
        OutputPane.ShowBuildLog();
        LogBuild(T($"Configureer met de SlyForge-toolchain · {source}",
            $"Configuring with the SlyForge toolchain · {source}"));
        try
        {
            var configuration = await SafeHouseNativeBuild.ConfigureBundledAsync(source,
                new Progress<SafeHouseNativeBuild.BuildLine>(line => OutputPane.Append(line.Text,
                    line.IsError ? OutputLevel.Warning : OutputLevel.Info, build: true)), stop.Token);
            if (!LinkNativeCheckout(configuration.SourceDirectory, configuration.BuildDirectory, confirmed: true)) return;
            LogBuild(T($"C++-buildmap klaar · {configuration.BuildDirectory}", $"C++ build folder ready · {configuration.BuildDirectory}"));
        }
        catch (OperationCanceledException) { LogBuild(T("CMake-configuratie gestopt.", "CMake configuration cancelled.")); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            nativeBuildCancellation = null;
            UpdateNativeSourceControls();
        }
    }

    private void BrowseNativeSource()
    {
        if (!platformDeveloperMode) return;
        if (settings.NativeSourceDirectory is null)
        {
            if (IsJetpackProject) { OpenJetpackEngine(); return; }
            if (!ChooseNativeSourceDirectory()) return;
        }
        if (settings.NativeSourceDirectory is not { } source) return;
        var picker = new OpenFileDialog
        {
            Title = T("Open SafeHouse C++-bronbestand", "Open SafeHouse C++ source file"),
            InitialDirectory = Path.Combine(source, "Sly3-Release"),
            Filter = "C++ source|*.cpp;*.cc;*.cxx;*.c;*.h;*.hpp;*.inl;*.inc"
        };
        if (picker.ShowDialog(this) != true) return;
        var key = CheckoutSourceKey(picker.FileName) ?? throw new InvalidOperationException(T(
            "Kies een C++-bestand binnen de gekoppelde SafeHouse-checkout.",
            "Choose a C++ source file inside the connected SafeHouse checkout."));
        OpenText(key);
        CodeEditor.Focus();
    }

    private bool ChooseNativeBuildDirectory()
    {
        if (!platformDeveloperMode) return false;
        if (nativeBuildCancellation is not null) return false;
        var picker = new OpenFolderDialog
        {
            Title = T("Kies de SafeHouse CMake-buildmap (CMakeCache.txt)", "Choose the SafeHouse CMake build folder (CMakeCache.txt)"),
            InitialDirectory = settings.NativeBuildDirectory ?? (settings.NativeSourceDirectory is { } root
                ? Path.Combine(root, "build") : Path.GetDirectoryName(activeInstallation?.RuntimePath) ?? ""),
            Multiselect = false
        };
        if (picker.ShowDialog(this) != true) return false;
        var config = SafeHouseNativeBuild.ReadConfiguration(picker.FolderName);
        if (!LinkNativeCheckout(config.SourceDirectory, config.BuildDirectory)) return false;
        LogBuild(T($"SafeHouse C++ gekoppeld · {config.SourceDirectory}\nBuildmap · {config.BuildDirectory}",
            $"SafeHouse C++ connected · {config.SourceDirectory}\nBuild folder · {config.BuildDirectory}"));
        return true;
    }

    private bool LinkNativeCheckout(string cmakeSource, string? build, bool confirmed = false)
    {
        if (!platformDeveloperMode) return false;
        var source = string.Equals(Path.GetFileName(cmakeSource), "Sly3-Release", StringComparison.OrdinalIgnoreCase)
            && File.Exists(Path.Combine(cmakeSource, "gadget.cpp")) ? Path.GetDirectoryName(cmakeSource)! : cmakeSource;
        if (!File.Exists(Path.Combine(source, "Sly3-Release", "gadget.cpp")))
            throw new InvalidDataException(T("Deze SafeHouse-bron bevat Sly3-Release/gadget.cpp niet.",
                "This SafeHouse checkout does not contain Sly3-Release/gadget.cpp."));
        bool sameCheckout = string.Equals(settings.NativeSourceDirectory, source, StringComparison.OrdinalIgnoreCase);
        if (sameCheckout && build is null) return true;
        if (!sameCheckout)
        {
            if (!confirmed && !ConfirmNativeSourceDiscard()) return false;
            checkoutDocuments.Clear();
            if (IsCheckoutSource(sourcePath))
            {
                sourcePath = PreferredScriptSource();
                if (current == "scripts") UseText(sourcePath);
            }
        }
        settings.NativeSourceDirectory = source;
        settings.NativeCMakeSourceDirectory = cmakeSource;
        settings.NativeBuildDirectory = build;
        builtRuntime = null;
        nativeContextBuild = null;
        checkoutGeneration++;
        WriteSettings();
        UpdateNativeSourceControls();
        return true;
    }

    private bool ConfirmNativeSourceDiscard() =>
        !checkoutDocuments.Values.Any(document => document.Dirty)
        || MessageBox.Show(this, T("Niet-opgeslagen wijzigingen in de SafeHouse C++-bron verlaten?",
            "Leave unsaved changes in SafeHouse C++ source?"), "SlyForge", MessageBoxButton.YesNo,
            MessageBoxImage.Question, MessageBoxResult.No) == MessageBoxResult.Yes;

    private void SaveCheckoutSource(NativeSourceDocument document)
    {
        if (!platformDeveloperMode) return;
        if (!document.Dirty) return;
        if (!File.ReadAllBytes(document.File).AsSpan().SequenceEqual(document.OriginalBytes))
            throw new IOException(T($"Het bestand is intussen buiten de SDK gewijzigd. Open de actuele bron voordat je verder werkt.\n{document.File}",
                $"The file changed outside the SDK. Open the current source before continuing.\n{document.File}"));
        var source = document.Editor.Source.Text;
        var text = NativeEncoding.GetBytes(source);
        var bytes = document.Bom ? Encoding.UTF8.Preamble.ToArray().Concat(text).ToArray() : text;
        var temp = Path.Combine(Path.GetDirectoryName(document.File)!, $".slyforge-{Guid.NewGuid():N}.tmp");
        try
        {
            File.WriteAllBytes(temp, bytes);
            File.Replace(temp, document.File, null);
        }
        finally { File.Delete(temp); }
        document.OriginalBytes = bytes;
        document.OriginalSource = source;
        LogBuild(T($"C++ opgeslagen · {document.File}", $"C++ saved · {document.File}"));
    }

    private void SaveCurrentCheckoutSource()
    {
        if (!platformDeveloperMode) return;
        if (nativeBuildCancellation is not null || sourcePath is not { } path
            || !checkoutDocuments.TryGetValue(path, out var document)) return;
        SaveCheckoutSource(document);
        UpdateNativeSourceControls();
    }

    private void UpdateNativeSourceControls()
    {
        UpdatePlatformControls();
        bool scripts = current == "scripts";
        bool linked = platformDeveloperMode && scripts && IsCheckoutSource(sourcePath);
        bool archived = scripts && !linked && sourcePath is { } item && IsNativeSource(item);
        bool busy = nativeBuildCancellation is not null;
        NativeSourceButton.Visibility = platformDeveloperMode && scripts ? Visibility.Visible : Visibility.Collapsed;
        NativeSourceButton.Content = linked ? T("Open enginebron…", "Open engine source…") : "SafeHouse C++…";
        NativeSourceButton.ToolTip = T("Open bewerkbare enginebron uit de gekoppelde SafeHouse-checkout.",
            "Open editable engine source from the connected SafeHouse checkout.");
        NativeSaveButton.Visibility = NativeCompileButton.Visibility = linked ? Visibility.Visible : Visibility.Collapsed;
        NativeSaveButton.Content = T("Bewaar enginebron", "Save engine source");
        NativeSaveButton.ToolTip = ShortcutTip("Bewaar dit bronbestand in de SafeHouse-checkout · Ctrl+S",
            "Save the current source file in the SafeHouse checkout · Ctrl+S");
        NativeSaveButton.IsEnabled = linked && !busy && sourcePath is { } path
            && checkoutDocuments.TryGetValue(path, out var active) && active.Dirty;
        ToolTipService.SetShowOnDisabled(NativeSaveButton, true);
        SaveProjectButton.ToolTip = linked ? NativeSaveButton.ToolTip : ShortcutTip("Project opslaan · Ctrl+S", "Save project · Ctrl+S");
        if (linked && sourcePath is { } key)
        {
            var unsaved = checkoutDocuments.TryGetValue(key, out var selected) && selected.Dirty;
            HelpFileLabel.Text = (unsaved ? "●  " : "") + key[NativeCheckoutPrefix.Length..].Replace("/", " / ");
        }
        NativeCompileButton.Content = busy ? T("Stop compilatie", "Cancel build") : T("Compileer runtime", "Build runtime");
        NativeCompileButton.ToolTip = T("Bewaar geopende C++-wijzigingen en compileer Sly3-Release met CMake.",
            "Save open C++ edits and build Sly3-Release with CMake.");
        NativeTestButton.Visibility = linked && !busy && File.Exists(builtRuntime) ? Visibility.Visible : Visibility.Collapsed;
        NativeTestButton.Content = T("Test build", "Test build");
        NativeTestButton.ToolTip = T("Playtest dit modproject met de zojuist gecompileerde runtime.",
            "Playtest this mod project with the newly compiled runtime.");
        NativeBuildMenu.Header = NativeCompileButton.Content;
        NativeBuildSettingsMenu.Header = T("Koppel SafeHouse-buildmap…", "Connect SafeHouse build folder…");
        NativeBuildSettingsMenu.IsEnabled = !busy;
        NativeConfigureMenu.Header = T("Configureer SafeHouse-bron…", "Configure SafeHouse source…");
        NativeConfigureMenu.IsEnabled = !busy && SafeHouseNativeBuild.HasBundledToolchain;
        NativeTestMenu.Header = T("Test gecompileerde runtime", "Test compiled runtime");
        NativeTestMenu.IsEnabled = !busy && File.Exists(builtRuntime);
        if (linked) CodeEditor.IsReadOnly = busy;
        UpdateNativeContextStrip(linked, archived, busy);
    }

    private void UpdateNativeContextStrip(bool linked, bool archived, bool busy)
    {
        NativeSourceContext.Visibility = linked || (archived && !IsGuestProject) ? Visibility.Visible : Visibility.Collapsed;
        if ((!linked && !archived) || sourcePath is not { } path) return;
        NativeProjectSaveButton.Visibility = archived ? Visibility.Visible : Visibility.Collapsed;
        NativeProjectExportButton.Visibility = archived && !IsGuestProject ? Visibility.Visible : Visibility.Collapsed;
        NativeContextOutput.Visibility = NativeContextBuildFolder.Visibility = linked ? Visibility.Visible : Visibility.Collapsed;
        if (archived)
        {
            var archive = projectPath;
            if (IsGuestProject)
            {
                var language = GuestWorkspace.UsesC(path, project!.Entries.Keys) ? "C" : "C++";
                NativeContextTitle.Text = CodeSourceLanguage.Text = language + " · WebAssembly";
                NativeContextTitle.ToolTip = T($"Bron van je {language}-mod", $"Your {language} mod source");
                NativeContextSourcePath.Text = path;
                NativeContextSourcePath.ToolTip = archive is null ? path : Path.Combine(Path.GetDirectoryName(archive)!, path);
                NativeContextBuild.Text = T("Modbuild · wasm32", "Mod build · wasm32");
                NativeContextBuild.ToolTip = NativeContextBuild.Text;
                NativeProjectSaveButton.Content = T("Bewaar mod", "Save mod");
                NativeProjectSaveButton.ToolTip = ShortcutTip("Bewaar de modbestanden · Ctrl+S", "Save mod files · Ctrl+S");
                return;
            }
            NativeContextTitle.Text = CodeSourceLanguage.Text = T("C++ · Projectbron", "C++ · Project source");
            NativeContextTitle.ToolTip = T("Deze bron hoort bij het .slyn-project.", "This source belongs to the .slyn project.");
            NativeContextSourcePath.Text = (archive is null ? T("Nieuw .slyn-project", "New .slyn project") : Path.GetFileName(archive)) + " / " + path;
            NativeContextSourcePath.ToolTip = archive is null ? path : $"{archive}\n{path}";
            NativeContextBuild.Text = T("Opslag in .slyn · SDK-pakket bevat de bewerkbare bron",
                "Saved in .slyn · SDK package carries the editable source");
            NativeContextBuild.ToolTip = T("Bronarchief. Kies Bestand → Nieuwe mod → C++ om WebAssembly te bouwen.",
                "Source archive. Choose File → New mod → C++ to build WebAssembly.");
            NativeProjectSaveButton.Content = T("Sla .slyn op", "Save .slyn");
            NativeProjectSaveButton.ToolTip = ShortcutTip("Bewaar de C++-bron bij het project · Ctrl+S", "Save the C++ source with the project · Ctrl+S");
            NativeProjectExportButton.Content = T("SDK-bronpakket…", "SDK source package…");
            NativeProjectExportButton.ToolTip = T("Exporteer een SDK-projectpakket met C++ als bronbestand.",
                "Export an SDK project package containing C++ as source files.");
            return;
        }

        NativeContextTitle.Text = CodeSourceLanguage.Text = T("C++ · SafeHouse-checkout", "C++ · SafeHouse checkout");
        NativeContextTitle.ToolTip = T("De editor werkt rechtstreeks op de gekoppelde enginebron.", "The editor works directly with the connected engine source.");
        var physical = checkoutDocuments.GetValueOrDefault(path)?.File ?? ResolveCheckoutSource(path);
        NativeContextSourcePath.Text = physical ?? path;
        NativeContextSourcePath.ToolTip = NativeContextSourcePath.Text;
        var build = ReadNativeContextBuild();
        var target = SafeHouseNativeBuild.TargetName + (build?.Configuration is { } configuration ? $" ({configuration})" : "");
        var directory = build?.Directory ?? T("Kies een CMake-buildmap.", "Choose a CMake build folder.");
        NativeContextBuild.Text = $"CMake · {target} · {directory}";
        NativeContextBuild.ToolTip = build?.Issue is { } issue ? $"{NativeContextBuild.Text}\n{issue}" : NativeContextBuild.Text;
        var output = File.Exists(builtRuntime) ? builtRuntime : File.Exists(build?.Runtime) ? build.Runtime : null;
        NativeContextOutput.Text = T("Uitvoer", "Output") + " · " + (output is null
            ? T("Sly3-Release.exe na compilatie", "Sly3-Release.exe after build")
            : $"{Path.GetFileName(output)} · {Path.GetDirectoryName(output)}");
        NativeContextOutput.ToolTip = output ?? T("Na een geslaagde build staat hier het pad van de uitvoer.",
            "The executable path appears here after a successful build.");
        NativeContextBuildFolder.Content = T("Buildmap…", "Build folder…");
        NativeContextBuildFolder.ToolTip = T("Kies een SafeHouse CMake-buildmap en koppel de bijbehorende bron.",
            "Choose a SafeHouse CMake build folder and connect its source.");
        NativeContextBuildFolder.IsEnabled = !busy;
    }

    private NativeBuildDisplay? ReadNativeContextBuild()
    {
        if (settings.NativeBuildDirectory is not { } directory) return null;
        if (nativeContextBuild is { } cached && cached.Directory == directory) return cached;
        try
        {
            var config = SafeHouseNativeBuild.ReadConfiguration(directory, settings.NativeCMakeSourceDirectory ?? settings.NativeSourceDirectory);
            return nativeContextBuild = new(directory, config.BuildConfiguration,
                SafeHouseNativeBuild.FindRuntime(config, config.BuildConfiguration), null);
        }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            return nativeContextBuild = new(directory, null, null, issue.Message);
        }
    }

    private async Task CompileNativeSource()
    {
        if (!platformDeveloperMode) return;
        if (nativeBuildCancellation is { } running) { running.Cancel(); return; }
        try
        {
            if (settings.NativeBuildDirectory is null)
            {
                if (SafeHouseNativeBuild.HasBundledToolchain)
                {
                    if (settings.NativeSourceDirectory is null && !ChooseNativeSourceDirectory()) return;
                    await ConfigureLinkedNativeCheckout();
                    if (settings.NativeBuildDirectory is null) return;
                }
                else if (!ChooseNativeBuildDirectory()) return;
            }
            var configuration = SafeHouseNativeBuild.ReadConfiguration(settings.NativeBuildDirectory!,
                settings.NativeCMakeSourceDirectory ?? settings.NativeSourceDirectory);
            await BuildCheckout(configuration);
        }
        catch (OperationCanceledException) { LogBuild(T("C++-compilatie gestopt.", "C++ build cancelled.")); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
    }

    private async Task BuildCheckout(SafeHouseNativeBuild.Configuration configuration)
    {
        if (!platformDeveloperMode) return;
        foreach (var document in checkoutDocuments.Values) SaveCheckoutSource(document);
        using var stop = new CancellationTokenSource();
        nativeBuildCancellation = stop;
        builtRuntime = null;
        var generation = checkoutGeneration;
        UpdateNativeSourceControls();
        OutputPane.ShowBuildLog();
        LogBuild(T($"Compileer Sly3-Release · {configuration.BuildDirectory}",
            $"Building Sly3-Release · {configuration.BuildDirectory}"));
        try
        {
            var progress = new Progress<SafeHouseNativeBuild.BuildLine>(line =>
            {
                if (generation == checkoutGeneration) ShowNativeBuildLine(configuration, line);
            });
            try { await SafeHouseNativeBuild.PrepareIntelliSenseAsync(configuration, progress, stop.Token); }
            catch (InvalidDataException issue) { LogBuild(issue.Message, OutputLevel.Warning); }
            var result = await SafeHouseNativeBuild.BuildAsync(configuration, progress, stop.Token);
            if (!result.Succeeded)
            {
                LogBuild(T($"C++-compilatie mislukt · exitcode {result.ExitCode}",
                    $"C++ build failed · exit code {result.ExitCode}"), OutputLevel.Error);
                return;
            }
            builtRuntime = result.RuntimePath;
            builtRuntimeDependencies = builtRuntime is null ? null : SafeHouseNativeBuild.RuntimeDependencyDirectories(configuration, builtRuntime);
            LogBuild(builtRuntime is null
                ? T("C++ gecompileerd. CMake gaf geen testbare Windows-runtime terug.",
                    "C++ compiled. CMake returned no Windows runtime to test.")
                : T($"C++-compilatie geslaagd · {builtRuntime}", $"C++ build succeeded · {builtRuntime}"));
        }
        finally
        {
            nativeBuildCancellation = null;
            nativeContextBuild = null;
            UpdateNativeSourceControls();
        }
    }

    private void ShowNativeBuildLine(SafeHouseNativeBuild.Configuration configuration, SafeHouseNativeBuild.BuildLine line)
    {
        var match = CompilerLocation.Match(line.Text);
        var level = match.Success
            ? match.Groups["severity"].Value.Contains("error", StringComparison.OrdinalIgnoreCase) ? OutputLevel.Error : OutputLevel.Warning
            : line.IsError ? OutputLevel.Warning : OutputLevel.Info;
        OutputLocation? location = null;
        if (match.Success && int.TryParse(match.Groups["line"].Value, NumberStyles.None, CultureInfo.InvariantCulture, out int row))
        {
            var file = match.Groups["file"].Value;
            try
            {
                var absolute = Path.GetFullPath(file, configuration.BuildDirectory);
                var key = CheckoutSourceKey(absolute) ?? CheckoutSourceKey(Path.GetFullPath(file, configuration.SourceDirectory));
                if (key is not null) location = new(key, row, projectSession);
            }
            catch (Exception issue) when (issue is ArgumentException or NotSupportedException) { }
        }
        OutputPane.Append(line.Text, level, build: true, location);
    }

    private sealed record NativeBuildDisplay(string Directory, string? Configuration, string? Runtime, string? Issue);

    private sealed class NativeSourceDocument(string file, ScriptDocumentState editor, byte[] bytes, string source, bool bom)
    {
        public string File { get; } = file;
        public ScriptDocumentState Editor { get; } = editor;
        public bool Bom { get; } = bom;
        public byte[] OriginalBytes { get; set; } = bytes;
        public string OriginalSource { get; set; } = source;
        public bool Dirty => Editor.Source.Text != OriginalSource;
    }
}
