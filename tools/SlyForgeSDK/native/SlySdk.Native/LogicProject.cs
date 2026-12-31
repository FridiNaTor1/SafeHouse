using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed record LogicProject(string PathName, string Revision, ProjectArchive Archive,
    LogicDocument Document, GuestWorkspace? Workspace, bool CanReplace)
{
    static string FullName(string path, bool nl)
    {
        path = Path.GetFullPath(path);
        if (!string.Equals(Path.GetExtension(path), ".slyn", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(nl ? "Kies een .slyn-project." : "Choose a .slyn project.");
        return path;
    }

    static bool ShellEntry(string name, byte[] bytes)
    {
        if (name == "editor/session.json") return true;
        if (name is not ("data/NativeScene.json" or "data/NativeTexturePack.json") || bytes.Length > 4096) return false;
        try
        {
            var data = JsonNode.Parse(bytes);
            return name == "data/NativeScene.json" ? data is JsonArray { Count: 0 } : data is JsonObject { Count: 0 };
        }
        catch (JsonException) { return false; }
    }

    static bool Matches(ProjectArchive file, ProjectArchive expected) =>
        JsonNode.DeepEquals(file.Manifest, expected.Manifest) &&
        expected.Entries.All(e => file.Entries.TryGetValue(e.Key, out var bytes) && e.Value.AsSpan().SequenceEqual(bytes)) &&
        file.Entries.All(e => expected.Entries.ContainsKey(e.Key) || ShellEntry(e.Key, e.Value));

    internal static LogicProject Read(string path, bool nl)
    {
        path = FullName(path, nl);
        using var guard = File.OpenRead(path);
        var archive = ProjectArchive.Load(path);
        if (!GuestWorkspace.IsGuest(archive) || !archive.Entries.TryGetValue(LogicDocument.Entry, out var bytes))
            throw new InvalidDataException(nl ? "Dit project bevat geen logisch schema." : "This project has no logic graph.");
        // Read the original model bytes before Load overlays loose checkout files.
        // Neither the archive nor a checkout with external edits may be replaced.
        var doc = LogicDocument.Read(bytes, archive.Entries, nl);
        var expected = LogicSource.Project(doc, nl, draft: true);
        expected.Manifest["projectGuid"] = archive.Manifest["projectGuid"]?.DeepClone();
        bool clean = Matches(archive, expected);
        var marker = Path.Combine(Path.GetDirectoryName(path)!, GuestWorkspace.Marker);
        GuestWorkspace? ws = File.Exists(marker) ? GuestWorkspace.Load(archive, path) : null;
        return new(path, ws?.Revision() ?? ProjectArchive.FileHash(path), archive, doc, ws,
            clean && (ws == null || Matches(archive, expected)));
    }

    internal static LogicProject Save(string path, LogicDocument doc, bool nl, LogicProject? opened = null)
    {
        path = FullName(path, nl);
        var previous = opened != null && path.Equals(opened.PathName, StringComparison.OrdinalIgnoreCase) ? opened : null;
        if (previous is { CanReplace: false })
            throw new IOException(nl ? "Er zijn aparte bronbestanden of wijzigingen. Bewaar dit schema als kopie."
                : "This project contains separate files or edits. Save this graph as a copy.");
        var generated = LogicSource.Project(doc, nl, draft: true);
        if (previous != null)
        {
            generated.Manifest["projectGuid"] = previous.Archive.Manifest["projectGuid"]?.DeepClone();
            foreach (var (key, value) in previous.Archive.Entries)
                if (ShellEntry(key, value)) generated.Entries[key] = value;
        }
        ProjectSession.Read(generated).Write(generated, "scripts", GuestWorkspace.CppMain);
        if (previous?.Workspace is { } ws)
        {
            if (previous.Revision != ws.Revision() ||
                previous.Archive.Entries.Keys.Any(k => GuestLibrary.AssetName(k) && !generated.Entries.ContainsKey(k)))
                throw new IOException(nl ? "De bronmap is gewijzigd of een los model verdwijnt. Bewaar een kopie."
                    : "The source folder changed or a loose model would be removed. Save a copy.");
            ws.Save(generated, path);
        }
        else
        {
            ProjectDisk.CheckDestination(path);
            generated.SaveChecked(path, previous?.Revision);
        }
        var result = Read(path, nl);
        if (!result.CanReplace || !doc.Encode().AsSpan().SequenceEqual(result.Document.Encode()) ||
            doc.Assets.Any(e => !result.Document.Assets.TryGetValue(e.Key, out var bytes) || !e.Value.AsSpan().SequenceEqual(bytes)))
            throw new IOException(nl ? "Controle van het opgeslagen schema mislukt." : "Saved graph verification failed.");
        return result;
    }

    internal static async Task<GuestBuild.Result> Build(DirectoryInfo temp, LogicDocument doc, bool nl,
        Action<string> log, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        doc.CheckStructure(nl);
        var snapshot = doc.Clone();
        var generated = LogicSource.Project(snapshot, nl);
        // Build only regenerated code and referenced, verified assets. Never
        // invoke a program, project source or build script from the open file.
        var file = GuestWorkspace.CreateRecovered(generated, Path.Combine(temp.FullName,
            "Logic-" + Guid.NewGuid().ToString("N"), "Logic.slyn"));
        var disk = ProjectDisk.Open(file);
        var build = await GuestBuild.Build(disk.Guest!, disk.Archive, token, log).ConfigureAwait(false);
        token.ThrowIfCancellationRequested();
        var info = GuestLibrary.InspectBuild(build);
        var models = LogicSource.Models(snapshot);
        bool commands = snapshot.Objects.Count != 0 || snapshot.Nodes.Any(n => LogicGraph.ReadsInput(n.Kind));
        InvalidDataException Unexpected() => new(nl ? "Onverwachte inhoud van de gebouwde mod." : "Unexpected logic package contents.");
        if (info.Id != snapshot.PackageId || info.Version != snapshot.Version || info.Abi != "0.1" || info.Kind != "hud" ||
            !info.Permissions.SequenceEqual(LogicSource.Permissions(snapshot)) || info.Dependencies.Length != 0 ||
            !info.Regions.SequenceEqual(new[] { "Europe", "USA" }) || !info.Assets.SequenceEqual(models) ||
            info.UsesCommands != commands || info.ReadsEntities != LogicSource.ReadsEntities(snapshot) ||
            info.UiDraw != (snapshot.Hud != null) || info.UiInput)
            throw Unexpected();
        using var package = ZipFile.OpenRead(build.Package);
        foreach (var path in models)
        {
            var entry = package.GetEntry(path) ?? throw Unexpected();
            var original = snapshot.Assets[path];
            if (entry.Length != original.Length) throw Unexpected();
            using var source = entry.Open();
            var bytes = new byte[original.Length];
            source.ReadExactly(bytes);
            if (!bytes.AsSpan().SequenceEqual(original)) throw Unexpected();
        }
        return build;
    }
}
