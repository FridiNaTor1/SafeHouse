using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

public partial class MainWindow
{
    private GuestWorkspace? guestWorkspace;
    private long guestRevision;
    private CancellationTokenSource? guestCancellation;
    private sealed record PermissionProposal(int Session, long Revision, GuestPermissionHints Hints);
    private PermissionProposal? permissionProposal;
    private bool IsGuestProject => GuestWorkspace.IsGuest(project);

    private bool TryGuestAction(string action)
    {
        if (action == "patrol-routes")
        {
            OpenPatrols();
            return true;
        }
        if (action == "world-map")
        {
            OpenWorldMap();
            return true;
        }
        if (action == "model-bindings")
        {
            if (CanGenerateModelBindings) OpenModelBindings();
            return true;
        }
        if (action == "hud-designer")
        {
            if (HasVehicleHud || HasHudDesign) OpenHudDesigner();
            else OpenQuickStart(QuickGoal.Hud);
            return true;
        }
        if (IsGuestProject && action is "guestMain" or "guestManifest" or "guestApi")
        {
            OpenText(action == "guestManifest" ? GuestWorkspace.Manifest : GuestWorkspace.MainSource(project!));
            if (action == "guestApi" && current == "scripts") Try(() => CreateGameApiBrowser().ShowDialog());
            return true;
        }
        if(action=="check-guest-tools") { new GuestInspectionWindow(this,T).ShowDialog(); return true; }
        if(action=="inspect-wasm") { if(IsGuestProject) _=InspectActiveWasm(); return true; }
        if(action=="cancelGuest") { guestCancellation?.Cancel(); return true; }
        if(action is "newGuest" or "newCameraGuest" or "newUiWorkshopGuest") {
            bool camera = action == "newCameraGuest", workshop = action == "newUiWorkshopGuest";
            var picker=new SaveFileDialog { Filter="SlyForge C++|*.slyn", FileName=workshop ? "Pulse Workshop.slyn" :
                camera ? "SpeedCamera.slyn" : "Hello.slyn",DefaultExt=".slyn",
                Title=T("Kies een naam. SlyForge maakt een eigen submap.", "Choose a name. SlyForge creates a new subfolder.") };
            if(picker.ShowDialog(this)==true && ConfirmClose() && LeavePlatformMode()) {
                string name=Path.GetFileNameWithoutExtension(picker.FileName);
                var folder=Path.Combine(Path.GetDirectoryName(picker.FileName)!,name);
                var file=Path.Combine(folder,name+".slyn");
                Open(camera || workshop ? GuestWorkspace.Create(file,speedCamera:camera,uiWorkshop:workshop) :
                    CreateGuestStarter(file,Environment.UserName));
            }
            return true;
        }
        if(action=="openGuest") {
            var file=OpenFile(T("Open C/C++-mod","Open C/C++ mod"),"SlyForge C/C++|*.slyn");
            if(file!=null && ConfirmClose() && LeavePlatformMode()) {
                if(!GuestWorkspace.IsGuest(ProjectArchive.Load(file))) throw new InvalidDataException(
                    T("Open dit klassieke project via Bestand → Open project.", "Open this legacy project with File → Open project."));
                Open(file);
            }
            return true;
        }
        if(action is "buildGuest" or "buildToLibrary" || (IsGuestProject && (action is "export" or "export-sdk-project"))) {
            if(!IsGuestProject) LogBuild(T("Kies Bestand → Nieuwe mod → C++.", "Choose File → New mod → C++."),OutputLevel.Warning);
            else if(action=="buildToLibrary") BuildToLibrary();
            else if(action=="export") _=SaveGuestPackageAs();
            else _=BuildActiveGuest();
            return true;
        }
        return false;
    }

    private async Task InspectActiveWasm()
    {
        if(await BuildActiveGuest() is { } result && IsVisible)
            Try(()=>new GuestInspectionWindow(this,T,result).ShowDialog());
    }

    private void ReportGuestPermissions(PermissionProposal proposal, string? failure = null)
    {
        permissionProposal = proposal;
        var message = proposal.Hints.Message(T);
        if (failure != null) message += "\n" + failure;
        LogBuild(message, failure == null ? OutputLevel.Warning : OutputLevel.Error);
        Status.Text = (failure == null ? T("Rechten bekijken", "Review permissions") :
            T("Build gestopt · Rechten bekijken", "Build stopped · Review permissions")) +
            " · " + string.Join(", ", proposal.Hints.Codes);
        Status.ToolTip = message;
    }

    private async Task<GuestBuild.Result?> BuildActiveGuest(ProjectArchive? shaderStarter = null)
    {
        if(guestCancellation!=null || project is null || guestWorkspace is null || !IsGuestProject) return null;
        ClearExplorerProposal();
        PermissionProposal? proposal = null;
        string? assetSummary = null;
        var ws=guestWorkspace;
        int session=projectSession;
        long? checkingShaderRevision = null;
        using var cts=new CancellationTokenSource();
        guestCancellation=cts;
        lastValidationPassed=null;
        UpdatePlaytestControls();
        RefreshProjectOverview();
        InspectWasmMenu.IsEnabled=BuildToLibraryMenu.IsEnabled=BuildGuestMenu.IsEnabled=GuestCompileButton.IsEnabled=false;
        CancelGuestMenu.IsEnabled=true;
        OutputPane.ShowBuildLog();
        try {
            if (HasUnsupportedGuestChanges) throw new InvalidOperationException(UnsupportedGuestChanges);
            SyncNativeAtmosphere();
            if (nativeWorldSession is { Ready: true, Dirty: true } && !await SaveNativeWorldEdits()) return null;
            if (session != projectSession || guestWorkspace != ws) return null;
            cts.Token.ThrowIfCancellationRequested();
            WriteProject(ws.FileName,false);
            if (GuestLevelParts.MissingLevels(project) is { Length: > 0 } missing)
                throw new InvalidDataException(GuestMissingLevelMessage(missing));
            var revision = guestRevision;
            checkingShaderRevision = revision;
            var snapshot=project.Snapshot();
            if (shaderStarter != null && !ShaderLiveSource.Same(shaderStarter, snapshot))
                throw new InvalidOperationException(ShaderStarterWarning);
            var timer=System.Diagnostics.Stopwatch.StartNew();
            var result=await Task.Run(()=>GuestBuild.Build(ws,snapshot,cts.Token,
                text=>Dispatcher.InvokeAsync(()=>LogBuild(text)),
                (info, module) => {
                    if (info.Assets.Length > 0) assetSummary = GuestAssetSummary(info.Assets);
                    if (GuestPermissionHints.Detect(info, module) is { } hints)
                        proposal = new(session, revision, hints);
                }));
            if(session!=projectSession || modified || revision != guestRevision || nativeWorldSession is { Dirty: true }) {
                LogBuild(T("Project gewijzigd. Bouw opnieuw voor de test.", "Project changed. Rebuild before testing."),OutputLevel.Warning);
                return null;
            }
            ws.CheckDisk();
            lastValidationPassed=true;
            RecordPackageExport(result.Package,project);
            LogBuild($"WASM · {timer.Elapsed.TotalSeconds:0.00}s · {result.Package}\nSHA-256 {result.Sha256}");
            if (GuestBehavior.Kind(snapshot) is { } kind)
                LogBuild("mod.json + binaries/main.wasm + " + string.Join(", ", GuestBehavior.Assets(kind,snapshot.Manifest["id"]!.ToString(),GuestBehavior.Extended(snapshot))));
            else LogBuild("mod.json + binaries/main.wasm");
            if (assetSummary != null) LogBuild(assetSummary);
            if (result.HasLevelParts)
                LogBuild(T("Levelwijzigingen opgenomen · ", "Level edits included · ") +
                    string.Join(", ", snapshot.Entries.Keys.Where(GuestLevelObjectPath)
                        .Select(name => name[GuestLevelParts.Root.Length..])));
            if (result.Atmospheres.Length != 0)
                LogBuild(GuestAtmosphere.Summary(result.Atmospheres, T) + " · world.read, level.write");
            if (proposal != null) ReportGuestPermissions(proposal);
            return result;
        } catch(OperationCanceledException) {
            LogBuild(T("Build geannuleerd of time-out.", "Build cancelled or timed out."),OutputLevel.Warning);
        } catch(Exception error) {
            if (session==projectSession) lastValidationPassed=false;
            if (error is InvalidDataException && proposal is { Hints.BuildDetails.Length: > 0 } &&
                !cts.IsCancellationRequested && PermissionProposalCurrent(proposal))
                ReportGuestPermissions(proposal, error.Message);
            else LogBuild(error.Message,OutputLevel.Error);
            if (session == projectSession && checkingShaderRevision == guestRevision && project != null && GuestShaders.Present(project)
                && (ShaderLocations.IsMatch(error.Message) ||
                    error.Message.Contains("cannot check v2 pipelines", StringComparison.OrdinalIgnoreCase)))
                ReportShaderError(error.Message);
            var match=Regex.Match(error.Message,@"(?m)^(src|include)[/\\]([^:\r\n]+):(\d+):\d+: (?:fatal )?error:");
            if(match.Success && session==projectSession && int.TryParse(match.Groups[3].Value,out int line)) {
                var path=match.Groups[1].Value+"/"+match.Groups[2].Value;
                if(project?.Entries.ContainsKey(path)==true) { OpenText(path); EditorJump(line); }
            }
        } finally {
            guestCancellation=null;
            RefreshExplorerPermissions();
            UpdatePlaytestControls();
            RefreshProjectOverview();
            InspectWasmMenu.IsEnabled=BuildToLibraryMenu.IsEnabled=BuildGuestMenu.IsEnabled=GuestCompileButton.IsEnabled=true;
            CancelGuestMenu.IsEnabled=false;
        }
        return null;
    }

    private async Task SmokeGuestInspection(string output,GuestBuild.Result build)
    {
        if (InspectWasmMenu.Visibility != Visibility.Visible || !CheckGuestToolsMenu.IsEnabled)
            throw new InvalidOperationException("Guest inspection commands missing.");
        foreach (bool english in new[]{true,false})
        {
            string Local(string nl,string en) => english ? en : nl;
            var dialog = new GuestInspectionWindow(this,Local,english ? build : null) { ShowActivated=false };
            try
            {
                if(!english) dialog.Width=dialog.MinWidth;
                dialog.Show();
                await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
                await dialog.Check.WaitAsync(TimeSpan.FromSeconds(75));
                if (!dialog.Results.IsVisible || dialog.Imports.Children.Count < 2 || dialog.Exports.Children.Count < 4 ||
                    !dialog.Copy.IsEnabled || (english && dialog.Hash.Text!=build.Sha256))
                    throw new InvalidOperationException("WASM inspection failed. "+dialog.Detail.Text);
                CaptureValueForm(dialog,output,english ? "module-en.png" : "tools-nl.png");
            }
            finally { dialog.Close(); }
        }
    }

    private async Task GuestSmoke(string output)
    {
        if (Environment.GetCommandLineArgs().Contains("--hud-designer-only"))
        {
            await SmokeHudDesigner(output);
            return;
        }
        string file=GuestWorkspace.Create(Path.GetFullPath(Path.Combine(output,"C++ test","Example.slyn")));
        Open(file);
        if(!IsGuestProject || sourcePath!="src/main.cpp" || CodeEditor.IsReadOnly || platformDeveloperMode)
            throw new InvalidOperationException("Guest route failed.");
        foreach(var name in new[]{"include/message.hpp","src/message.cpp","src/main.cpp"}) {
            OpenText(name);
            CodeEditor.AppendText("\n// editor check\n");
        }
        WriteProject(file,false);
        Open(file);
        foreach(var name in new[]{"include/message.hpp","src/message.cpp","src/main.cpp"}) {
            OpenText(name);
            if(!CodeEditor.Text.Contains("// editor check") || CodeEditor.SyntaxHighlighting is null)
                throw new InvalidOperationException("Edit or highlighting failed: "+name);
        }
        OpenText(GuestWorkspace.Manifest);
        var sample = project!;
        ApplyProjectMetadata(sample, new ProjectDetails(sample.Name, sample.Author, "1.1.0", sample.Description, null, null));
        if (!CodeEditor.Text.Contains("1.1.0") || sample.Version != "1.1.0")
            throw new InvalidOperationException("Manifest and project versions diverged.");
        CodeEditor.Undo();
        if (sample.Version != "1.0.0") throw new InvalidOperationException("Version undo failed.");
        OpenText("src/main.cpp");
        await SmokeSourceWindows(output);
        if (sourcePath != GuestWorkspace.Manifest) throw new InvalidOperationException("The saved manifest tab did not reopen.");
        OpenText("src/main.cpp");
        await SmokeGuestToolbar(output);
        await SmokeGuestApi(output);
        var entries=GameApiCatalog.Create(true);
        if (!entries.Any(entry=>entry.Area==GameApiCatalog.Language.Guest && entry.Matches("sly_mod_submit_frame behavior.coupe"))
            || !entries.Any(entry=>entry.Area==GameApiCatalog.Language.Guest && entry.Matches("material.setRoughness") && entry.Example.Length>0 && entry.Permission=="render.material.write"))
            throw new InvalidOperationException("Game API availability or search failed.");
        if (Environment.GetEnvironmentVariable("SLYFORGE_SMOKE_CLANGD") is { Length: >0 } clangd)
        {
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(25));
            OpenText("src/message.cpp");
            UpdateSymbols();
            OpenText("src/main.cpp");
            SymbolQuery.Text = "update";
            while (!SymbolRows.Items.Cast<CodeSymbol>().Any(x => x.Cpp && x.Name == "sly_mod_update"))
                await Task.Delay(100, timeout.Token);
            if (SymbolRows.Items.Count != 1) throw new InvalidOperationException("Stale C++ symbol list.");
            SymbolQuery.Clear();
            while (!SymbolRows.Items.Cast<CodeSymbol>().Any(x=>x.Cpp && x.Name=="sly_mod_update"))
                await Task.Delay(100,timeout.Token);
            SymbolRows.SelectedItem=SymbolRows.Items.Cast<CodeSymbol>().Single(x=>x.Name=="sly_mod_update");
            if (!CodeEditor.Document.GetText(CodeEditor.Document.GetLineByOffset(CodeEditor.CaretOffset)).Contains("sly_mod_update("))
                throw new InvalidOperationException("Symbol jump failed.");
            await Capture(Path.Combine(output,"cpp-symbols.png"));
            using var server=await CppLanguageServer.StartAsync(clangd,timeout.Token);
            const string test="src/main.cpp";
            var files = new Dictionary<string,string> {
                [test]="#include <sly/sdk.h>\n#include \"local.hpp\"\nint check() { return local_api(); }\nvoid test() { sly::hud:: }",
                ["include/local.hpp"]="inline int local_api() { return 7; }"
            };
            await server.SyncAsync(files,test,timeout.Token);
            var definition=await server.QueryAsync("textDocument/definition",test,2,23,timeout.Token);
            var completions=await server.QueryAsync("textDocument/completion",test,3,24,timeout.Token);
            File.WriteAllText(Path.Combine(output,"clangd.txt"),definition+"\n"+completions);
            if(!definition.ToString().Contains("local.hpp") || !completions.ToString().Contains("message"))
                throw new InvalidOperationException("Guest cross-file navigation or SDK completion failed.");
        }
        var result=await BuildActiveGuest() ?? throw new InvalidOperationException("Build failed.");
        await SmokeGuestInspection(output,result);
        GuestBuild.Stage(result,Path.GetFullPath(Path.Combine(output,"Staged")));
        var saved=Path.GetFullPath(Path.Combine(output,"Shared.sly3mod"));
        CopyGuestPackage(result,saved);
        if(GuestWorkspace.Hash(File.ReadAllBytes(saved))!=result.Sha256) throw new InvalidOperationException("Export hash changed.");
        try
        {
            CopyGuestPackage(result with { Sha256 = new string('0',64) },saved);
            throw new InvalidOperationException("Stale export accepted.");
        }
        catch (InvalidDataException) { }
        await SmokeLuaLibraryBundle(output);
        var library = new GuestLibraryWindow(this, T, "Europe", build: result);
        library.Show();
        try
        {
            var root=Path.GetFullPath(Path.Combine(output,"ReviewMods"));
            Directory.CreateDirectory(root);
            await library.LoadFolder(root);
            if(!library.Install.IsVisible || !library.Install.IsEnabled || library.Launch.IsEnabled ||
               library.Fingerprint.Text!=(await Task.Run(()=>GuestLibrary.Inspect(result.Package))).Digest || (await Task.Run(()=>GuestLibrary.List(root))).Length!=0)
                throw new InvalidOperationException("Build to library did not review the exact package before install.");
            try
            {
                await Task.Run(()=>GuestLibrary.InspectBuild(result with { Sha256 = new string('0',64) }));
                throw new InvalidOperationException("Unexpected package accepted after build.");
            }
            catch (InvalidDataException) { }
        }
        finally { library.Close(); }
        string previous=CodeEditor.Text;
        CodeEditor.AppendText("missing_type broken;\n");
        if(await BuildActiveGuest()!=null || GuestWorkspace.Hash(File.ReadAllBytes(result.Package))!=result.Sha256)
            throw new InvalidOperationException("Failed build published output.");
        OpenText("src/main.cpp");
        CodeEditor.Text=previous;
        if((await BuildActiveGuest())?.Sha256!=result.Sha256) throw new InvalidOperationException("Rebuild mismatch.");
        await SmokeUiWorkshop(output);
        await SmokeHudDesigner(output);
        File.WriteAllText(Path.Combine(output,"guest-pass.txt"),"WPF guest create/edit/reopen/compile/invalid/rebuild "+result.Sha256);
    }
}
