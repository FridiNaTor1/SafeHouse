using System.IO;
using System.Windows;
using AtmosphereStore = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Keep the three entry points for F5 and the standard manifest required by GuestLibrary.
    internal const string BlankCpp = """
        #include <sly/sdk.h>

        int sly_mod_init() {
            return SLY_OK;
        }
        void sly_mod_update(float) {}
        void sly_mod_shutdown() {}
        """;

    private static ProjectArchive CreateEmptyGuest(string name, string author)
    {
        var mod = GuestWorkspace.CreateStarter(name, author: author);
        mod.Entries.Remove("src/message.cpp");
        mod.Entries.Remove("include/message.hpp");
        mod.SetText(GuestWorkspace.CppMain, BlankCpp + "\n");
        return mod;
    }

    private void OpenQuickStart(QuickGoal? suggested = null)
    {
        if (guestCancellation != null || playtestRunning || savingNativeWorld)
        {
            Log(T("Wacht tot de lopende actie klaar is om een project te maken.",
                  "Wait for the current operation to finish before starting a project."));
            return;
        }
        var picker = new QuickStartWindow(this, ShortcutTip, settings.Recent, ShaderStarterTitles.Where(title => ShaderSample(title) != null));
        if (suggested.HasValue) picker.ShowSetup(suggested.Value);
        if (picker.ShowDialog() != true) return;
        switch (picker.Goal)
        {
            case QuickGoal.Advanced: AdvancedProject(); return;
            case QuickGoal.Original: PickOriginalOverhead(); return;
            case QuickGoal.Model: Run("builder"); return;
            case QuickGoal.Rig: Run("rig-workshop"); return;
            case QuickGoal.Vehicle: OpenMobilityStudio(); return;
            case QuickGoal.Campaign: OpenCampaignStudio(createNew: true); return;
            case QuickGoal.Logic: Run("logic-studio"); return;
            case QuickGoal.Blender: Run("blender-studio"); return;
        }
        if (!StartQuickProject(picker)) return;
        Log(picker.Hint);
        if (picker.Goal == QuickGoal.World) EditDesignedLevel();
        if (picker.Goal == QuickGoal.Hud) OpenHudDesigner();
        if (picker.Goal == QuickGoal.Blank) Show("overview");
        if (picker.IsAtmosphere) EditVeniceStarter();
        else if (picker.Goal == QuickGoal.Shader) OpenShaderWorkspace();
    }

    private ProjectArchive CreateShaderProject(string name, string author, QuickVariant kind)
    {
        var choice = QuickStartWindow.ShaderTemplates.SingleOrDefault(x => x.Variant == kind);
        if (choice.Title != null && ShaderSample(choice.Title) is { } sample)
        {
            var template = ReadShaderSample(sample);
            template.Manifest["name"] = name;
            template.Manifest["author"] = author;
            return template;
        }
        if (kind is not (QuickVariant.Neutral or QuickVariant.Look))
            throw new FileNotFoundException(choice.Title ?? kind.ToString());
        var shader = GuestShaders.Starter(name, author);
        if (kind == QuickVariant.Neutral)
            shader.SetText(GuestShaders.Fragment, "vec3 sfShade(vec3 rgb, vec2 uv) {\n    return rgb;\n}\n");
        return shader;
    }

    private void OpenShaderWorkspace()
    {
        if (project != null && IsGuestProject && GuestShaders.Present(project))
        {
            var target = project.Entries.ContainsKey(GuestShaders.Fragment) ? GuestShaders.Fragment :
                GuestShaders.Stages.FirstOrDefault(project.Entries.ContainsKey) ?? GuestShaders.Pipeline;
            OpenText(target);
            if (ShaderEditing) { shaderView = ShaderView.Preview; LayoutShaderView(true); }
            return;
        }
        if (project != null && !IsGuestProject && (activeInstallation == null && HasPairedVeniceProfile(project) ||
            AfterglowProfiles.Worlds.Count(w => AfterglowProfiles.Paired(project,w)) > 1))
        {
            EditVeniceStarter();
            return;
        }
        OpenQuickStart(QuickGoal.Shader);
    }

    private bool StartQuickProject(QuickStartWindow picker)
    {
        var file = picker.FileName;
        CheckNewFolder();
        if (picker.Goal == QuickGoal.World && picker.Design != null)
            return CreateFromTemplate(file, picker.Design, picker.TemplateName);

        if (!ConfirmClose()) return false;
        CheckNewFolder();
        string author = Environment.UserName;
        switch (picker.Goal)
        {
            case QuickGoal.Code:
                var mod = picker.Bare
                    ? CreateEmptyGuest(Path.GetFileNameWithoutExtension(file), author)
                    : GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file), author: author);
                Open(GuestWorkspace.CreateRecovered(mod, file));
                if (!picker.Bare && SameProject(projectPath, file)) OpenText("src/message.cpp");
                break;
            case QuickGoal.Hud:
                Open(CreateHudProject(file, author));
                break;
            case QuickGoal.Blank:
                StartProject(Path.GetFileNameWithoutExtension(file), author, demo:false, includeSourceExamples:false);
                WriteProject(file, export:false);
                break;
            case QuickGoal.Shader when picker.IsAtmosphere:
                var profile = VeniceProfile(picker.ShaderKind);
                StartProject(Path.GetFileNameWithoutExtension(file), author, demo:false, includeSourceExamples:false);
                ResetWorldSelection();
                project!.Manifest["category"] = "world";
                if (picker.ShaderKind == QuickVariant.AfterglowWorlds)
                    AfterglowProfiles.AddToNewProject(project, profile);
                else SetVeniceProfile(project, profile);
                if (activeInstallation?.Worlds.FirstOrDefault(w => w == VeniceCanal) is { } canal)
                {
                    Show("worlds");
                    DisplayWorld(canal);
                    SyncWorldBrowserSelection();
                }
                else Show("overview");
                WriteProject(file, export:false);
                break;
            case QuickGoal.Shader:
                var shader = CreateShaderProject(Path.GetFileNameWithoutExtension(file), author, picker.ShaderKind);
                Open(GuestWorkspace.CreateRecovered(shader, file));
                break;
            default: throw new InvalidOperationException();
        }
        return SameProject(projectPath, file);

        void CheckNewFolder()
        {
            ProjectDisk.CheckDestination(file);
            if (Path.Exists(Path.GetDirectoryName(file)))
                throw new IOException(T("De projectmap bestaat al. Kies een nieuwe naam.",
                    "The project folder already exists. Choose a new name."));
        }
    }

    private static readonly SafeHouseInstallations.World VeniceCanal = new(4, "v_canal");
    // The full independent v1 atmosphere source of the two Venice examples.
    // It belongs to the project, without a guest shader or a dependency on an installed package.
    internal static byte[] VeniceProfile(QuickVariant kind) => AtmosphereStore.ValidateAtmosphere(VeniceCanal, kind switch
    {
        QuickVariant.Afterglow or QuickVariant.AfterglowWorlds => """{"version":1,"world":4,"sky":true,"skyMix":1.0,"clouds":true,"cloudDensity":0.48,"cloudCover":0.52,"cloudHeight":4400,"cloudSpeed":0.47,"fog":true,"fogDensity":0.53,"fogOpacity":0.54,"fogNear":1600,"fogFar":15400,"fogBase":100,"fogHeight":1650,"fogNoise":0.42,"moon":true,"moonYaw":-82.5,"moonElevation":7.1,"moonSize":5.1,"moonLight":0.8,"water":true,"waterHalfSize":[35000,35000],"waterCenter":[0,0,9],"waterOid":0,"waterGroup":-1,"foam":0.19,"waveHeight":7,"waveLength":395,"waveSpeed":0.67,"waterOpacity":0.92,"waterReflection":0.64,"waterFlow":[-4,-28],"contrast":1.09,"saturation":1.12,"horizon":[0.94,0.45,0.26],"zenith":[0.13,0.027,0.24],"fogColor":[0.83,0.41,0.26],"moonColor":[1,0.72,0.44],"waterColor":[0.025,0.22,0.236],"warmth":0.5,"exposure":0.17}"""u8.ToArray(),
        QuickVariant.BlueHour => """{"version":1,"world":4,"sky":true,"skyMix":1.0,"clouds":true,"cloudDensity":0.45,"cloudCover":0.435,"cloudHeight":4400,"cloudSpeed":0.33,"fog":true,"fogDensity":0.53,"fogOpacity":0.54,"fogNear":1600,"fogFar":15400,"fogBase":100,"fogHeight":1650,"fogNoise":0.42,"moon":true,"moonYaw":-90.0,"moonElevation":14.3,"moonSize":7.0,"moonLight":0.57,"water":true,"waterHalfSize":[35000,35000],"waterCenter":[0,0,9],"waterOid":0,"waterGroup":-1,"foam":0.19,"waveHeight":9,"waveLength":340,"waveSpeed":0.67,"waterOpacity":0.92,"waterReflection":0.53,"waterFlow":[-4,-28],"contrast":1.09,"saturation":1.12,"horizon":[0.38,0.26,0.57],"zenith":[0.012,0.025,0.13],"fogColor":[0.37,0.39,0.61],"moonColor":[0.81,0.9,1],"waterColor":[0.018,0.16,0.28],"warmth":0.12,"exposure":0.16}"""u8.ToArray(),
        _ => throw new ArgumentOutOfRangeException(nameof(kind))
    });

    private static bool HasPairedVeniceProfile(ProjectArchive archive) => AfterglowProfiles.Paired(archive,VeniceCanal);
    private static void SetVeniceProfile(ProjectArchive archive, byte[]? data) =>
        AfterglowProfiles.SetPair(archive,VeniceCanal,data);

    private void EditVeniceStarter()
    {
        if (project is not { } archive) return;
        var choices = AfterglowProfiles.Worlds.Where(w => AfterglowProfiles.Paired(archive,w)).ToArray();
        if (choices.Length == 0) return;
        var world = choices[0];
        if (choices.Length > 1)
        {
            var picker = new OriginalLevelPicker(this,settings.Language!="en","PAL + USA",choices,activeWorld ?? VeniceCanal,true);
            if (picker.ShowDialog()!=true || picker.SelectedWorld is not { } choice || !choices.Contains(choice)) return;
            world = choice;
            if (activeInstallation?.Worlds.Contains(world)==true && activeWorld!=world)
            {
                Show("worlds");
                DisplayWorld(world);
                SyncWorldBrowserSelection();
            }
        }
        var key = AtmosphereStore.AtmosphereKey("Europe", world);
        var prior = archive.Entries[key];
        var game = activeWorld == world ? activeInstallation : null;
        var dialog = new LevelAtmosphereWindow(this, archive.Name + " · " + world.Code, settings.Language != "en",
            world, prior, false, false,
            T("PAL en USA. Sla je project op na toepassen.", "PAL and USA. Save the project after applying."),
            previewGame: game, commit: next =>
            {
                if (project != archive || !AfterglowProfiles.Paired(archive,world) || !archive.Entries[key].AsSpan().SequenceEqual(prior))
                    throw new InvalidOperationException(EnvironmentConflict);
                if (!LevelAtmosphere.Same(prior, next))
                {
                    AfterglowProfiles.SetPair(archive, world, next);
                    modified = true;
                    UpdateWorldEditControls();
                    RefreshProjectOverview();
                }
                return Task.CompletedTask;
            });
        if (game == null) dialog.PlayProfile.Visibility = Visibility.Collapsed;
        if (dialog.ShowDialog() == true && dialog.PlayRequested && game != null && game == activeInstallation &&
            activeWorld == world && project == archive) RunPlaytestAction();
    }
}
