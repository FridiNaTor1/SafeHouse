using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed record CampaignProject(string PathName, string Revision, ProjectArchive Archive,
    CampaignDocument Document, GuestWorkspace? Workspace, bool CanReplace)
{
    // CaptureProject materializes these two defaults in regular guest
    // checkouts. Preserve their bytes and reject nonempty foreign edits.
    static bool EmptyShellData(string name, byte[] bytes)
    {
        if (name is not ("data/NativeScene.json" or "data/NativeTexturePack.json") || bytes.Length > 4096) return false;
        try
        {
            var data = JsonNode.Parse(bytes);
            return name == "data/NativeScene.json" ? data is JsonArray { Count: 0 } : data is JsonObject { Count: 0 };
        }
        catch (JsonException) { return false; }
    }

    internal static CampaignProject Read(string path, bool nl)
    {
        path = Path.GetFullPath(path);
        if (!string.Equals(Path.GetExtension(path), ".slyn", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(nl ? "Kies een .slyn-project." : "Choose a .slyn project.");
        using var guard = File.OpenRead(path);
        var file = ProjectArchive.Load(path);
        if (!GuestWorkspace.IsGuest(file) || !file.Entries.TryGetValue(CampaignDocument.Entry, out var data))
            throw new InvalidDataException(nl ? "Dit project bevat geen campagne." : "This project has no campaign.");
        var doc = CampaignDocument.Read(data, nl);
        var marker = Path.Combine(Path.GetDirectoryName(path)!, GuestWorkspace.Marker);
        GuestWorkspace? ws = File.Exists(marker) ? GuestWorkspace.Load(file, path) : null;
        var generated = CampaignSource.Project(doc, nl, draft: true);
        // Keep independently edited game code and manifests intact. Such a
        // source can be read as a route, but is never silently overwritten.
        bool clean = file.Manifest["id"]?.ToString() == doc.PackageId &&
            file.Name == generated.Name && file.Author == generated.Author && file.Version == generated.Version &&
            file.Manifest["description"]?.ToString() == generated.Manifest["description"]?.ToString() &&
            JsonNode.DeepEquals(file.Manifest["regions"], generated.Manifest["regions"]) &&
            file.Entries.All(e => generated.Entries.ContainsKey(e.Key) || e.Key == "editor/session.json" ||
                EmptyShellData(e.Key, e.Value)) &&
            new[] { GuestWorkspace.CppMain, GuestWorkspace.Manifest }.All(k =>
                file.Entries.TryGetValue(k, out var existing) && existing.AsSpan().SequenceEqual(generated.Entries[k]));
        return new(path, ws?.Revision() ?? ProjectArchive.FileHash(path), file, doc, ws, clean);
    }

    internal static CampaignProject Save(string path, CampaignDocument doc, bool nl, CampaignProject? opened)
    {
        path = Path.GetFullPath(path);
        var previous = opened != null && path.Equals(opened.PathName, StringComparison.OrdinalIgnoreCase) ? opened : null;
        if (previous is { CanReplace: false })
            throw new IOException(nl ? "De broncode is apart gewijzigd. Bewaar de campagne als kopie."
                : "Source files have changed separately. Save the campaign as a copy.");
        var generated = CampaignSource.Project(doc, nl, draft: true);
        if (previous != null)
        {
            generated.Manifest["projectGuid"] = previous.Archive.Manifest["projectGuid"]?.DeepClone();
            foreach (var (key, value) in previous.Archive.Entries)
                if (key == "editor/session.json" || EmptyShellData(key, value))
                    generated.Entries[key] = value;
        }
        ProjectSession.Read(generated).Write(generated, "scripts", GuestWorkspace.CppMain);
        if (previous?.Workspace is { } ws)
        {
            ws.Save(generated, path);
        }
        else
        {
            ProjectDisk.CheckDestination(path);
            generated.SaveChecked(path, previous?.Revision);
        }
        var result = Read(path, nl);
        if (!doc.Encode().AsSpan().SequenceEqual(result.Document.Encode()))
            throw new IOException(nl ? "Controle van de opgeslagen campagne mislukt." : "Saved campaign verification failed.");
        return result;
    }

    // Always use a new checkout. The generated test entry point cannot leak
    // into the editable .slyn or the release build.
    internal static async Task<GuestBuild.Result> Build(DirectoryInfo temp, CampaignDocument doc, bool nl, int? test,
        Action<string> log, CancellationToken token)
    {
        var generated = CampaignSource.Project(doc, nl, test);
        var file = GuestWorkspace.CreateRecovered(generated, Path.Combine(temp.FullName, "Source", "Campaign.slyn"));
        var disk = ProjectDisk.Open(file);
        var build = await GuestBuild.Build(disk.Guest!, disk.Archive, token, log).ConfigureAwait(false);
        var info = GuestLibrary.InspectBuild(build);
        if (info.Id != doc.PackageId || info.Abi != "0.1" || !info.Permissions.SequenceEqual(CampaignSource.Permissions) ||
            info.Dependencies.Length != 0 || !info.Regions.SequenceEqual(new[] { "Europe", "USA" }) ||
            !info.UsesCommands || !info.UiDraw || !info.ReadsEntities)
            throw new InvalidDataException(nl ? "Onverwachte campagne-inhoud." : "Unexpected campaign contents.");
        return build;
    }
}
