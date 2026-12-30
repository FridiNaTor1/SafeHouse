using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenBlenderStudio_Click(object sender, RoutedEventArgs e)
    {
        e.Handled = true;
        if (guestCancellation != null || playtestRunning)
        {
            LogBuild(T("Rond je build of speltest af om het model te bewerken.",
                "Finish the current build or playtest before editing the model."), OutputLevel.Warning);
            return;
        }
        PauseRigPlayback();
        Try(() => OpenBlenderWorkspace());
    }
    partial void OpenBlenderWorkspace();
}
