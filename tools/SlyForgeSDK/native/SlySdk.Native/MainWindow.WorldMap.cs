using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasWorldMap => IsGuestProject && project!.Entries.ContainsKey(WorldMap.SourcePath);
    private string WorldMapAction => T("Wereldkaart bewerken…", "Edit world map…");
    private bool HasPatrols => HasWorldMap && project!.Entries.ContainsKey(PatrolRoutes.SourcePath);
    private string PatrolAction => T("AI-patrouilles bewerken…", "Edit AI patrols…");

    private void OpenPatrols() => OpenPatrols(this);
    private void OpenPatrols(Window owner)
    {
        if (!HasPatrols || project is not { } archive || guestWorkspace is not { } workspace || guestCancellation != null) return;
        workspace.CheckDisk();
        const string path = PatrolRoutes.SourcePath;
        string original = archive.ReadText(path), map = archive.ReadText(WorldMap.SourcePath);
        bool nl = settings.Language == "nl";
        var document = PatrolRoutes.Parse(original, nl);
        bool saved = false;
        var dialog = new PatrolWindow(WorldMap.Parse(map, nl), document.Loops, nl)
        {
            Owner = owner, ShowActivated = ShowActivated, ShowInTaskbar = false
        };
        dialog.Closing += (_, e) =>
        {
            if (dialog.DialogResult != true || e.Cancel) return;
            try
            {
                bool Changed(string key, string text) => archive.ReadText(key) != text ||
                    scriptDocuments.TryGetValue(key, out var buffer) && buffer.Source.Text != text;
                if (project != archive || guestWorkspace != workspace || guestCancellation != null ||
                    Changed(path, original) || Changed(WorldMap.SourcePath, map))
                    throw new InvalidOperationException(T("De projectbron is gewijzigd. Open de patrouilles opnieuw.",
                        "The project source changed. Reopen the patrols."));
                workspace.CheckDisk();
                string edited = document.Write(dialog.Loops, nl);
                if (edited == original) return;
                var snapshot = CaptureProject();
                snapshot.SetText(path, edited);
                CommitGeneratedSources(snapshot, [path], sourcePath);
                saved = true;
                Log(ShortcutTip("Patrouilles en project opgeslagen. Test met F5.", "Patrols and project saved. Press F5 to test."));
            }
            catch (Exception problem)
            {
                if (IsSmokeTest()) throw;
                e.Cancel = true;
                MessageBox.Show(dialog, problem.Message, T("Routes niet opgeslagen", "Routes not saved"),
                    MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        };
        // The map only offers patrols with no pending island changes. After
        // a successful nested save return focus to Studio so F5 works there.
        if (dialog.ShowDialog() == true && saved && owner is WorldMapWindow { IsVisible: true } parent &&
            parent.Patrols.IsEnabled)
            parent.DialogResult = true;
    }

    private void OpenWorldMap()
    {
        if (!HasWorldMap || project is not { } archive || guestWorkspace is not { } workspace || guestCancellation != null) return;
        workspace.CheckDisk();
        const string path = WorldMap.SourcePath;
        string original = archive.ReadText(path);
        bool nl = settings.Language == "nl";
        var islands = WorldMap.Parse(original, nl);
        var dialog = new WorldMapWindow(islands, nl)
        {
            Owner = this, ShowActivated = ShowActivated, ShowInTaskbar = false
        };
        if (HasPatrols)
        {
            dialog.Patrols.Visibility = Visibility.Visible;
            dialog.Patrols.Content = T("AI-patrouilles…", "AI patrols…");
            dialog.Patrols.ToolTip = T("Sla eilandwijzigingen eerst op. Na het opslaan van de routes ga je terug naar Studio.",
                "Save island changes first. Saving the routes returns you to Studio.");
            dialog.Patrols.Click += (_, _) => Try(() => OpenPatrols(dialog));
        }
        dialog.Closing += (_, e) =>
        {
            if (dialog.DialogResult != true || e.Cancel || islands.SequenceEqual(dialog.Islands)) return;
            try
            {
                if (project != archive || guestWorkspace != workspace || guestCancellation != null ||
                    archive.ReadText(path) != original ||
                    scriptDocuments.TryGetValue(path, out var buffer) && buffer.Source.Text != original)
                    throw new InvalidOperationException(T("De projectbron is gewijzigd. Open de wereldkaart opnieuw.",
                        "The project source changed. Reopen the world map."));
                workspace.CheckDisk();
                var snapshot = CaptureProject();
                string header = WorldMap.Write(dialog.Islands, nl);
                if (!WorldMap.Parse(header, nl).SequenceEqual(dialog.Islands))
                    throw new InvalidDataException(T("Controle van de kaart is mislukt.", "World map verification failed."));
                snapshot.SetText(path, header);
                CommitGeneratedSources(snapshot, [path], sourcePath);
                Log(T("Wereldkaart en project opgeslagen.", "World map and project saved."));
            }
            catch (Exception problem)
            {
                if (IsSmokeTest()) throw;
                e.Cancel = true;
                MessageBox.Show(dialog, problem.Message, T("Kaart niet opgeslagen", "World map not saved"),
                    MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        };
        dialog.ShowDialog();
    }
}
