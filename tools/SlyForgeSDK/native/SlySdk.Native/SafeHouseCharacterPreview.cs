using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;

namespace SlySdk.Native;

internal static class SafeHouseCharacterPreview
{
    private const int MaxGlbBytes = 32 * 1024 * 1024;
    private const string Success = "editor: character preview ok ";
    private const string Failure = "editor: character preview: ";

    internal static string? PreviewRuntime(SafeHouseInstallations.Installation game) =>
        File.Exists(SafeHouseInstallations.BundledRuntimePath)
            ? SafeHouseInstallations.BundledRuntimePath : game.RuntimePath;

    internal static string? CachePath(string local, SafeHouseInstallations.Installation game,
        SafeHouseCharacterIndex.Actor actor)
    {
        var source = Path.Combine(game.DataDirectory, actor.Part);
        var graphics = Path.Combine(Path.GetDirectoryName(source)!, "Graphics.bin");
        var objectsFile = new FileInfo(source);
        var graphicsFile = new FileInfo(graphics);
        if (!objectsFile.Exists || !graphicsFile.Exists) return null;
        // An older exporter can include unrelated helpers even when the game data is unchanged.
        if (PreviewRuntime(game) is not { Length: > 0 } executable) return null;
        var runtime = new FileInfo(executable);
        if (!runtime.Exists) return null;
        var extractor = FormattableString.Invariant($"{runtime.Length}|{runtime.LastWriteTimeUtc.Ticks}");
        var sourceKey = FormattableString.Invariant(
            $"pose-4|{extractor}|{game.ManifestPath}|{actor.Identity}|{actor.ClassId}|{objectsFile.Length}|{objectsFile.LastWriteTimeUtc.Ticks}|{graphicsFile.Length}|{graphicsFile.LastWriteTimeUtc.Ticks}");
        var hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(sourceKey)));
        return Path.Combine(local, "Character Previews", hash + ".glb");
    }

    internal static async Task Extract(SafeHouseInstallations.Installation game, Actor actor,
        string destination, CancellationToken token, IReadOnlyList<(Actor Actor, string Destination)>? neighbours = null)
    {
        var executable = PreviewRuntime(game);
        if (!File.Exists(executable)) throw new InvalidOperationException("The SlyForge runtime is missing.");
        var scratch = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var profile = scratch.CreateSubdirectory("Profile").FullName;
            var project = Path.Combine(scratch.FullName, "Preview");
            var model = Path.Combine(scratch.FullName, "pose.glb");
            if (model.Contains(';')) throw new InvalidDataException("This temporary folder cannot be used for native model extraction.");

            var start = new ProcessStartInfo(executable!)
            {
                UseShellExecute = false, CreateNoWindow = true,
                WorkingDirectory = Path.GetDirectoryName(executable!)!,
                RedirectStandardOutput = true, RedirectStandardError = true
            };
            // The costly part is loading the world. Queue other unresolved
            // actors from this world as separate exports in the same session.
            // A user-requested outfit is always an independent operation.
            var outputs = new List<(Actor Actor, string Target, string Model)> { (actor, destination, model) };
            if (neighbours is not null && actor.OutfitId is null)
                foreach (var (other, target) in neighbours)
                    if (other.WorldRecord == actor.WorldRecord && other.OutfitId is null && !File.Exists(target))
                        outputs.Add((other, target, Path.Combine(scratch.FullName, $"pose-{outputs.Count}.glb")));
            var script = new StringBuilder();
            foreach (var (source, _, path) in outputs)
            {
                var outfit = source.OutfitId is int id ? FormattableString.Invariant($",{id}") : "";
                script.Append(FormattableString.Invariant($"sdkcharacter:{source.GroupIndex},{source.Oid},{source.ClassId}{outfit}:{path};"));
            }
            foreach (var argument in new[] { "--data-dir", game.DataDirectory, "--user-dir", profile, "--no-mod-packages",
                "--editor", actor.WorldRecord.ToString(System.Globalization.CultureInfo.InvariantCulture),
                "--editor-project", project, "--editor-hidden", "--editor-size", "256x256", "--editor-do",
                script.Append("quit").ToString() })
                start.ArgumentList.Add(argument);
            start.Environment.Remove("SLY3_MOD_PACKAGE");
            start.Environment.Remove("SLY2_MODS");
            SafeHousePlaytest.ApplyRuntimeDependencyPath(start, game);
            token.ThrowIfCancellationRequested();
            using var process = Process.Start(start) ?? throw new InvalidOperationException("The SlyForge runtime could not start.");
            string? detail = null;
            var exported = new HashSet<int>();
            var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, line =>
            {
                if (line.StartsWith(Failure, StringComparison.Ordinal)) detail ??= line[Failure.Length..];
                const string marker = Success + "oid=";
                if (line.StartsWith(marker, StringComparison.Ordinal) &&
                    int.TryParse(line[marker.Length..].Split(' ', 2)[0], out var oid)) exported.Add(oid);
            });
            var errors = SafeHousePlaytest.ReadOutput(process.StandardError);
            try
            {
                await Task.WhenAll(process.WaitForExitAsync(), output, errors)
                    .WaitAsync(TimeSpan.FromSeconds(90), token).ConfigureAwait(false);
            }
            finally
            {
                if (!process.HasExited)
                {
                    process.Kill(entireProcessTree: true);
                    await process.WaitForExitAsync().ConfigureAwait(false);
                }
            }
            token.ThrowIfCancellationRequested();
            var primaryReady = false;
            if (process.ExitCode == 0)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                foreach (var (source, target, generated) in outputs)
                {
                    if (!exported.Contains(source.Oid) ||
                        new FileInfo(generated) is not { Exists: true, Length: > 20 and <= MaxGlbBytes }) continue;
                    token.ThrowIfCancellationRequested();
                    var pending = target + $".{Guid.NewGuid():N}.building";
                    try
                    {
                        File.Copy(generated, pending);
                        token.ThrowIfCancellationRequested();
                        File.Move(pending, target, overwrite: true);
                        if (target == destination) primaryReady = true;
                    }
                    finally { File.Delete(pending); }
                }
            }
            if (!primaryReady) throw new InvalidDataException(detail ?? errors.Result.LastOrDefault()
                ?? "The installed runtime did not export a visible model for this character.");
        }
        finally
        {
            SafeHousePlaytest.RemoveSession(scratch);
        }
    }
}
