using System.Windows;
using System.Windows.Controls;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

public partial class MainWindow
{
    private World? ChooseOriginalLevel(Window owner, bool separate)
    {
        if (activeInstallation is not { } game || !SafeHouseWorldEditorModule.IsInstalled)
        {
            if (owner == this) Run("game-settings");
            return null;
        }
        var picker = new OriginalLevelPicker(owner, settings.Language != "en", GameLabel(game),
            GetWorlds(), activeWorld, separate);
        return picker.ShowDialog() == true ? picker.SelectedWorld : null;
    }

    private void PickOriginalOverhead()
    {
        if (guestCancellation != null || savingNativeWorld || playtestRunning) return;
        if (ChooseOriginalLevel(this, project != null) is { } world)
            OpenOverhead(world, newProject:true);
    }

    private void AddOriginalChoice(Window owner, Button button, Action<World> accepted)
    {
        if (activeInstallation == null || !SafeHouseWorldEditorModule.IsInstalled) return;
        button.Content = T("Origineel level…","Original level…");
        button.ToolTip = T("Bewerk een origineel level van bovenaf in een apart project.",
            "Edit an original level from above in a separate project.");
        button.Visibility = Visibility.Visible;
        button.Click += (_,_) =>
        {
            if (ChooseOriginalLevel(owner, true) is not { } world) return;
            owner.Close();
            if (!owner.IsVisible) accepted(world);
        };
    }

    private void OpenChosenOverhead(object sender, RoutedEventArgs args)
    {
        if (LevelChoices.SelectedItem is WorldChoice row) Try(() => OpenOverhead(row.World));
    }

    private void OverheadTab(object sender, RoutedEventArgs args)
    {
        if (activeWorld is { } world) Try(() => OpenOverhead(world));
    }

    private void OpenOverhead(World world, bool newProject = false)
    {
        if (!GetWorlds().Contains(world) || !OriginalLevelPicker.Playable(world) || savingNativeWorld ||
            guestCancellation != null || playtestRunning) return;
        if (newProject || project == null || HasDesignedLevel)
        {
            if (!ConfirmClose()) return;
            CreateModProject(world.Code, Environment.UserName, ModKinds().Single(k => k.Id == "world"));
        }
        Show("worlds");
        if (activeWorld != world) OpenWorldSelection(world, preferEditor:true);
        else if (nativeWorldSession == null) ShowNativeWorldTab();
        else SetNativeWorldLayout();
        if (nativeWorldSession is not { } session || session.Game != activeInstallation || session.World != world) return;
        session.OpenFromAbove = true;
        if (session.Ready) RunNativeWorldTool(session, "top");
        ReflectProjection(session);
        SyncWorldBrowserSelection();
    }

    private void ReflectProjection(NativeWorldSession session)
    {
        if (!LiveWorldVisible || session != nativeWorldSession) return;
        bool top = session.Ready ? session.Above : session.OpenFromAbove;
        WorldTopTab.Style = (Style)FindResource(top ? "Primary" : typeof(Button));
        WorldLiveTab.Style = (Style)FindResource(!top ? "Primary" : typeof(Button));
    }
}
