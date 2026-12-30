using System.IO;

namespace SlySdk.Native;

internal static class GuestReload
{
    internal sealed record Request(string ModId, string Digest, string Stage);
    internal sealed record Result(bool Applied, string Digest, ulong Frame, string Status);
    internal sealed class UnconfirmedException() : InvalidOperationException(
        "Package reload unconfirmed. The session was closed without retrying. Restart the test to restore a known version.");

    // Mirrors native privateReloadContract. The guest still needs assets.write
    // to request its own decoded resource. A reload never grants that permission.
    internal static bool AllowsPrivateAssets(GuestLibrary.Info info) =>
        info is { Assets.Length: > 0, UsesCommands: true, LevelParts.Length: 0,
            Dependencies.Length: 0, HasServices: false } &&
        info.Permissions.Contains("assets.read", StringComparer.Ordinal) &&
        info.Assets.All(GuestLibrary.AssetName);

    internal static void ValidateCandidate(GuestLibrary.Info candidate, string region)
    {
        if (region is not ("Europe" or "USA") || !candidate.Regions.Contains(region))
            throw new InvalidDataException("This package does not support the selected test region.");
        if (candidate.LevelParts.Length != 0)
            throw new InvalidDataException("Level edits need a new level load. Use F5 to test the edited level.");
        if (candidate.Dependencies.Length != 0 || candidate.HasServices)
            throw new InvalidDataException("Live reload requires a standalone package without dependencies or services.");
    }

    internal static async Task<Result> ReloadAsync(int pid, string initialTestLibrary, string package,
        string approvedDigest, string region, CancellationToken cancellationToken = default)
    {
        if (pid <= 0) throw new ArgumentOutOfRangeException(nameof(pid));
        if (approvedDigest.Length != 64 || !approvedDigest.All(char.IsAsciiHexDigitUpper))
            throw new InvalidDataException("Review and approve the exact package digest before reloading.");
        var request = await Task.Run(() => GuestLibrary.StageReload(initialTestLibrary, package, approvedDigest, region),
            cancellationToken).ConfigureAwait(false);
        bool release = true;
        try {
            return await DevClient.ReloadAsync(pid, request, cancellationToken).ConfigureAwait(false);
        } catch (UnconfirmedException) {
            // The game might still be reading. Leave cleanup to the test library owner on exit.
            release = false;
            throw;
        } finally {
            if (release) GuestLibrary.ReleaseReload(initialTestLibrary, request.Stage);
        }
    }
}

internal static partial class GuestLibrary
{
    internal static GuestReload.Request StageReload(string initialTestLibrary, string package,
        string approvedDigest, string region)
    {
        var root = Root(initialTestLibrary);
        var image = Archive(package);
        var candidate = image.Details;
        Check(candidate.Digest == approvedDigest, "Package changed. Review it again before reloading.");
        GuestReload.ValidateCandidate(candidate, region);

        // StageTest creates a single-use library. Never modify an installed library or its grants.
        var packages = Child(root, "Packages");
        var initial = Child(packages, candidate.Id);
        Check(Attributes(Child(root, ".slyforge", "library.lock")) == null && Directory.Exists(initial) &&
            Directory.EnumerateFileSystemEntries(packages).Take(2).Count() == 1,
            "Select the isolated test library for the same mod.");
        var original = Folder(initial, candidate.Id).Details;
        GuestReload.ValidateCandidate(original, region);
        Check(Granted(root, original), "The original test package is no longer approved.");
        Check(original.IndependentUi == candidate.IndependentUi,
            "The mod changed its use of the shared HUD message. Restart the test to review the new setup.");

        var stage = Guid.NewGuid().ToString("N");
        var target = Child(root, ".slyforge", "reload", stage);
        Check(Attributes(target) == null, "Reload staging folder already exists.");
        PublishTest(root, target, image, [candidate]);
        return new(candidate.Id, candidate.Digest, stage);
    }

    internal static void ReleaseReload(string initialTestLibrary, string stage)
    {
        // A cleanup error cannot invalidate an acknowledged game-thread result.
        try {
            if (stage.Length != 32 || !stage.All(char.IsAsciiHexDigitLower)) return;
            var target = Child(Root(initialTestLibrary), ".slyforge", "reload", stage);
            Directory.Delete(target, true);
        } catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException) { }
    }
}
