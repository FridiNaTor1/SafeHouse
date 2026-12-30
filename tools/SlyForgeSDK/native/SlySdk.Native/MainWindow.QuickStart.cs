using System.IO;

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

    private void OpenQuickStart()
    {
        if (guestCancellation != null || playtestRunning || savingNativeWorld)
        {
            Log(T("Wacht tot de lopende actie klaar is om een project te maken.",
                  "Wait for the current operation to finish before starting a project."));
            return;
        }
        var picker = new QuickStartWindow(this, T, settings.Recent);
        if (picker.ShowDialog() != true) return;
        switch (picker.Goal)
        {
            case QuickGoal.Advanced: AdvancedProject(); return;
            case QuickGoal.Original: PickOriginalOverhead(); return;
            case QuickGoal.Jetpack:
                PauseRigPlayback();
                OpenBlenderWorkspace();
                return;
        }
        if (!StartQuickProject(picker)) return;
        Log(picker.Hint);
        if (picker.Goal == QuickGoal.World) EditDesignedLevel();
        if (picker.Goal == QuickGoal.Hud) OpenHudDesigner();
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
                var mod = GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file), author: author);
                if (picker.Bare)
                {
                    mod.Entries.Remove("src/message.cpp");
                    mod.Entries.Remove("include/message.hpp");
                    mod.SetText(GuestWorkspace.CppMain, BlankCpp + "\n");
                }
                Open(GuestWorkspace.CreateRecovered(mod, file));
                if (!picker.Bare && SameProject(projectPath, file)) OpenText("src/message.cpp");
                break;
            case QuickGoal.Hud:
                Open(CreateHudProject(file, author));
                break;
            case QuickGoal.Vehicle:
                CreateModProject(Path.GetFileNameWithoutExtension(file), author, ModKinds().Single(k => k.Id == "rc-vehicle"));
                WriteProject(file, export: false);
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
}
