using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the two shipped packages and the real reviewer. No game, WASM execution,
    // compiler or file picker. All modifications go into a new test directory.
    private async Task SmokeShaderExport(string output, string samples)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        static void Need(bool ok, string detail)
        {
            if (!ok) throw new InvalidDataException("Shader export · " + detail);
        }
        string root = Path.Combine(output, "export-" + Guid.NewGuid().ToString("N"));
        string Folder(params string[] parts) => Directory.CreateDirectory(Path.Combine(root, Path.Combine(parts))).FullName;
        string mods = Folder("profile", "sly3", "Mods"), selected = Folder("Library");
        string old = Path.Combine(samples, "Luna-Notte.sly3mod"), next = Path.Combine(samples, "Luna-Notte-v2.sly3mod");
        var first = GuestLibrary.Validate(mods, old);
        var second = GuestLibrary.Inspect(next);
        Need(first.Id == GuestShaders.Id && second.Id == first.Id && first.Digest != second.Digest, "distinct shader builds");
        GuestLibrary.Install(mods, old, first.Digest);
        GuestLibrary.Enable(mods, first.Id, first.Digest);
        string[] Snapshot() => Directory.EnumerateFiles(mods, "*", SearchOption.AllDirectories)
            .Order(StringComparer.Ordinal).Select(file => Path.GetRelativePath(mods, file) + " " + ProjectArchive.FileHash(file)).ToArray();
        var before = Snapshot();
        Open(GuestWorkspace.CreateRecovered(GuestShaders.Starter("Export", "Zoë · 光"), Path.Combine(root, "project", "Export.slyn")));
        OpenText(GuestWorkspace.CppMain);
        Need(!ShaderEditing && !GuestExportDialog(project!).CreateTestFile, "no picker probe outside the GLSL tab");
        guestModsFolder = selected;
        string custom = Folder("custom", "sly3", "Mods");
        installedGames = [new("", Folder("installation"), "Europe", null, [], Path.Combine(root, "custom", "sly3", "Settings.ini"))];

        // Only Package and Sha256 are read by the copy step. Inspection above validates the actual WASM.
        var build = new GuestBuild.Result(next, GuestWorkspace.Hash(File.ReadAllBytes(next)), "", second.Abi,
            new([], [], 0, 0, 0)) { BuiltInfo = second };
        const string fileName = "licht.sly3mod";
        async Task Reject(string folder, bool changeDuringBuild = false)
        {
            bool called = false;
            string file = Path.Combine(folder, fileName);
            try
            {
                await ExportGuestPackage(file, () =>
                {
                    called = true;
                    if (changeDuringBuild) guestModsFolder = folder;
                    return Task.FromResult<GuestBuild.Result?>(build);
                });
                throw new InvalidOperationException("Accepted " + folder);
            }
            catch (IOException issue) when (issue.Message.Contains(T("modbibliotheek", "mod library"))) { }
            Need(called == changeDuringBuild && !File.Exists(file), "unexpected build or write to " + folder);
        }

        string portable = Folder("portable");
        foreach (var name in new[] { "SafeHouse.exe", "Sly3-Release.exe" })
            File.WriteAllBytes(Path.Combine(Folder("portable", "bin"), name), []);
        File.WriteAllText(Path.Combine(portable, "portable.txt"), "");
        foreach (var language in new[] { "nl", "en" })
        {
            settings.Language = language;
            await Reject(selected.ToUpperInvariant());
            await Reject(custom); // settings location without any package or approval yet
            await Reject(mods);   // existing library from a previous session
            await Reject(Path.Combine(mods, "Packages", first.Id));
            await Reject(Path.Combine(mods, ".slyforge", "grants"));
            await Reject(Folder("portable", "data", "user", "sly3", "Mods"));
        }
        string projectCopy = Path.Combine(Folder("destinations"), "preserve.slyn");
        File.WriteAllText(projectCopy, "existing project");
        bool started = false;
        try
        {
            await ExportGuestPackage(projectCopy, () => { started = true; return Task.FromResult<GuestBuild.Result?>(build); });
            throw new InvalidOperationException("Accepted a .slyn destination.");
        }
        catch (InvalidDataException) { }
        Need(!started && File.ReadAllText(projectCopy) == "existing project", "wrong extension rejected before build");
        foreach (bool existed in new[] { false, true })
        {
            var target = Path.ChangeExtension(projectCopy, existed ? ".old.sly3mod" : ".new.sly3mod");
            if (existed) File.WriteAllText(target, "before");
            try
            {
                await ExportGuestPackage(target, () =>
                {
                    File.WriteAllText(target, "during");
                    return Task.FromResult<GuestBuild.Result?>(build);
                });
                throw new InvalidOperationException("Overwrote an external change during build.");
            }
            catch (IOException) { }
            Need(File.ReadAllText(target) == "during", "late changes preserved");
        }
        await Reject(Folder("late"), changeDuringBuild: true);
        Need(Snapshot().SequenceEqual(before) && GuestLibrary.List(mods).Single().Enabled, "files and approval preserved");
        string exported = Path.Combine(Folder("profile", "sly3", "Mods-copy", "Packages"), fileName);
        File.WriteAllText(exported, "replace only this local copy");
        Need(await ExportGuestPackage(exported, () => Task.FromResult<GuestBuild.Result?>(build)) &&
            GuestWorkspace.Hash(File.ReadAllBytes(exported)) == build.Sha256, "local overwrite");
        var review = GuestLibrary.Validate(mods, exported);
        Need(review.Digest == second.Digest, "reviewed exported content");
        GuestLibrary.Install(mods, exported, review.Digest);
        Need(!GuestLibrary.List(mods).Single().Enabled, "replacement needs consent");
        GuestLibrary.Rollback(mods, first.Id, review.Digest);
        var restored = GuestLibrary.List(mods).Single();
        Need(restored.Digest == first.Digest && !restored.Enabled, "old content restored pending consent");
        GuestLibrary.Enable(mods, first.Id, first.Digest);
        Need(GuestLibrary.List(mods).Single().Enabled, "explicit reapproval");
        File.WriteAllText(Path.Combine(output, "shader-export.txt"), "PASS nl/en · picker · profile · portable · before/after build · copy · review · rollback");
    }
}
