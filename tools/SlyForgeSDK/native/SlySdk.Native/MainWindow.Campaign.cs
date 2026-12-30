using System.IO;
using System.IO.Compression;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    string? recentCampaign;

    // Called before ProjectDisk.Open can offer to unpack a guest project.
    // Read just the ZIP directory here. CampaignProject.Read still validates
    // the whole archive, schema and editable content before opening it.
    private bool TryOpenCampaignProject(string file)
    {
        if (!Path.GetExtension(file).Equals(".slyn", StringComparison.OrdinalIgnoreCase)) return false;
        using (var stream = File.OpenRead(file))
        {
            if (stream.Length > 512L*1024*1024) return false;
            using var zip = new ZipArchive(stream, ZipArchiveMode.Read);
            if (!zip.Entries.Any(e => e.FullName == CampaignDocument.Entry ||
                e.FullName.EndsWith("/" + CampaignDocument.Entry, StringComparison.Ordinal))) return false;
        }
        OpenCampaignStudio(Path.GetFullPath(file));
        return true;
    }

    private void OpenCampaignStudio(string? requested = null, bool createNew = false)
    {
        if (guestCancellation != null || playtestRunning)
        {
            LogBuild(T("Wacht tot de build of speltest klaar is.", "Wait for the build or playtest to finish."), OutputLevel.Warning);
            return;
        }
        // The New Project wizard must never resume or prompt to save the previous route.
        var active = !createNew && project?.Entries.ContainsKey(CampaignDocument.Entry) == true ? projectPath : null;
        if (active != null && modified && (requested == null || SameProject(active, requested)))
        {
            if (MessageBox.Show(this, T("Sla de open campagne eerst op om de laatste wijzigingen te bewerken.",
                    "Save the open campaign first to edit the latest changes."), "SlyForge", MessageBoxButton.OKCancel,
                    MessageBoxImage.Question) != MessageBoxResult.OK) return;
            Save(false);
            if (modified) return;
        }
        var game = activeInstallation == null ? null : SafeHouseInstallations.GuestRuntime(activeInstallation);
        var edition = game == null || !File.Exists(game.RuntimePath) ? null : game.Region == "Europe" ? "PAL" : game.Region;
        CampaignStudioWindow? view = null;
        view = new CampaignStudioWindow(this, settings.Language != "en", edition,
            (doc, chapter, path, report) => RunCampaign(view!, game, doc, chapter, path, report), file =>
            {
                if (SameProject(projectPath, file) && (modified || nativeWorldSession is { Dirty: true }))
                    throw new IOException(T("Het geopende project is gewijzigd. Bewaar een kopie.",
                        "The open project has edits. Save a copy."));
            });
        void Remember(string path)
        {
            recentCampaign = path;
            RegisterRecent(path, view.CurrentFile?.Archive.Name ?? view.Document.Name);
            RecentProjects.ItemsSource = settings.Recent.ToArray();
        }
        view.Saved = path =>
        {
            Remember(path);
            // A legacy checkout can already be active in the shell. Refresh
            // it directly without opening a second modal campaign window.
            if (SameProject(projectPath, path) && !modified && guestWorkspace != null)
            {
                var disk = ProjectDisk.Open(path);
                ActivateProject(disk.Archive, disk.PathName, disk.Session, disk.Guest,
                    disk.Revision, disk.Session.NeedsMigration, null);
            }
        };
        if (!createNew && (requested ?? active ?? recentCampaign) is { } start && File.Exists(start))
        {
            try { view.LoadFile(start); Remember(start); }
            catch (Exception issue) when (requested == null) { LogBuild(issue.Message, OutputLevel.Warning); }
        }
        view.ShowDialog();
        if (view.CurrentFile != null) Remember(view.CurrentFile.PathName);
    }

    private async Task<string> RunCampaign(CampaignStudioWindow view, SafeHouseInstallations.Installation? game,
        CampaignDocument doc, int? test, string? destination, Action<string> report)
    {
        if ((destination == null) == (test == null)) throw new ArgumentException("Expected a test or an export.");
        var title = test == null ? doc.Name : $"{doc.Name} · {doc.Chapters[test.Value].Name}";
        return await RunVisualProject(view, game, new(title, T("Campagne geëxporteerd", "Campaign exported"), false,
            (temp, nl, log, token) => CampaignProject.Build(temp, doc, nl, test, log, token)), destination, report);
    }
}
