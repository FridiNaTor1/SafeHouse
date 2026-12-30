using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeAlphaProjects(string output, string samples)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
        var evidence = new List<object>();
        foreach (var target in new[] { "canal-coupe/Canal Coupe", "jetpack/Survey Jetpack" })
        foreach (var region in new[] { "PAL", "USA" })
        {
            string original = Path.GetFullPath(Path.Combine(samples, $"{target} - {region}.slyn"));
            string hash = ProjectArchive.FileHash(original);
            string file = Path.Combine(root, Path.GetFileName(original));
            File.Copy(original, file);
            var baseline = ProjectDisk.Open(file);
            Check(baseline.Session.NeedsMigration && baseline.Guest == null, "expected Alpha project");
            Open(file);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(!platformDeveloperMode && projectPath == file && !modified, "open with no edits");
            Respond(FileDecision.Cancel);
            try { WriteProject(file, false); throw new InvalidOperationException("Accepted cancelled migration"); }
            catch (OperationCanceledException) { }
            Check(ProjectArchive.FileHash(file) == hash && !Directory.GetFiles(root, Path.GetFileName(file) + ".*.bak").Any(),
                "cancel leaves source untouched");
            Respond(FileDecision.Migrate);
            WriteProject(file, false);
            var backup = Directory.GetFiles(root, Path.GetFileName(file) + ".*.bak").Single();
            Check(ProjectArchive.FileHash(backup) == hash, "exact backup");
            Open(file);
            var migrated = ProjectDisk.Open(file);
            Check(!migrated.Session.NeedsMigration, "v2");
            WriteProject(file, false);
            var repeat = ProjectDisk.Open(file);
            var session = JsonNode.Parse(migrated.Archive.ReadText("editor/session.json"))!;
            var again = JsonNode.Parse(repeat.Archive.ReadText("editor/session.json"))!;
            Check(migrated.Session.ProjectId == repeat.Session.ProjectId && JsonNode.DeepEquals(session["files"], again["files"]),
                "stable identities on repeat");
            var payload = baseline.Archive.Entries.Where(x => x.Key != "editor/session.json").ToArray();
            foreach (var (key, bytes) in payload)
            {
                var after = repeat.Archive.Entries[key];
                Check(after.AsSpan().SequenceEqual(bytes) || (key is ScenePath or TextureMapPath &&
                    JsonNode.DeepEquals(JsonNode.Parse(bytes), JsonNode.Parse(after))), "payload " + key);
            }
            var restored = file + ".restored.slyn";
            File.Copy(backup, restored);
            Open(restored);
            Check(ProjectArchive.FileHash(restored) == hash && ProjectDisk.Open(restored).Session.NeedsMigration &&
                ProjectArchive.FileHash(original) == hash, "restored Alpha copy and source");
            evidence.Add(new { project = Path.GetFileName(file), hash, migrated.Session.ProjectId,
                payloads = payload.Length, migratedHash = repeat.Revision, backupHash = ProjectArchive.FileHash(backup) });
            File.WriteAllText(Path.Combine(output, "upgrade.json"), JsonSerializer.Serialize(evidence,
                new JsonSerializerOptions { WriteIndented = true }));
            void Check(bool success, string condition)
            {
                if (!success) throw new InvalidOperationException($"{file} · {condition}");
            }
        }
        void Respond(FileDecision decision)
        {
            Dispatcher.InvokeAsync(() =>
            {
                var dialog = OwnedWindows.OfType<Window>().Single(w => w.IsVisible && w.Title == "SlyForge");
                FormElements<Button>(dialog).Single(b => b.Tag is FileDecision tag && tag == decision)
                    .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }, DispatcherPriority.ApplicationIdle);
        }
    }
}
