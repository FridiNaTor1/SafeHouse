using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static class SafeHouseWorldEditing
{
    private const string SessionPrefix = "sly-sdk-world-edit-";
    private static readonly Regex SelectionCount = new(@"^editor: selection (\d+)\r?$", RegexOptions.Multiline | RegexOptions.CultureInvariant);
    private static readonly Regex SelectedObject = new(
        @"^editor: sel .+ \| (?<class>[^|]+) (?<oid>-?\d+) \| (?<x>\S+) (?<y>\S+) (?<z>\S+)\r?$",
        RegexOptions.Multiline | RegexOptions.CultureInvariant);
    private static readonly Regex SavedParts = new(
        @"^editor: saved ([1-9]\d*) changed parts to .+\r?$", RegexOptions.Multiline | RegexOptions.CultureInvariant);

    // Relative offsets in original game coordinates, which use Z as the vertical axis.
    internal sealed record Move(int Oid, double X, double Y, double Z, string? ClassName = null);
    internal sealed record Result(string[] ChangedParts, string RuntimeOutput);

    internal static async Task<Result> BuildOverlay(
        SafeHouseInstallations.Installation installation, SafeHouseInstallations.World world,
        IReadOnlyList<Move> moves, string outputPath, CancellationToken cancellationToken = default,
        IReadOnlyList<SafeHouseWorldMeshes.Resolved>? meshes = null,
        SafeHouseNativeWorldProject.Snapshot? nativeProject = null)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (!File.Exists(installation.RuntimePath))
            throw new InvalidOperationException("The selected installation has no SafeHouse editor runtime.");
        if (!installation.Worlds.Contains(world))
            throw new InvalidDataException("This world does not belong to the selected SafeHouse installation.");
        var changes = moves.ToArray();
        var models = meshes?.ToArray() ?? [];
        if (changes.Length + models.Length is 0 or > 150)
            throw new InvalidDataException("Queue between 1 and 150 object edits per world export.");
        foreach (var move in changes)
        {
            if (move.Oid <= 0 || !float.IsFinite((float)move.X) || !float.IsFinite((float)move.Y) || !float.IsFinite((float)move.Z)
                || Math.Max(Math.Abs(move.X), Math.Max(Math.Abs(move.Y), Math.Abs(move.Z))) < 0.01)
                throw new InvalidDataException($"Object {move.Oid} requires a finite offset of at least 0.01 native world units.");
        }

        var target = Path.GetFullPath(outputPath);
        if (!new[] { ".sly3mod", ".zip" }.Contains(Path.GetExtension(target), StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("Export a SafeHouse world overlay as .sly3mod or .zip.");
        var relative = Path.GetRelativePath(installation.DataDirectory, target);
        if (!Path.IsPathRooted(relative) && !relative.StartsWith($"..{Path.DirectorySeparatorChar}", StringComparison.Ordinal))
            throw new InvalidDataException("Save the world overlay outside the original installation.");
        if (models.Length > 0)
            await SafeHousePlaytest.RequireCapability(installation, "--editor-static-mesh-version", "sly3-editor-static-mesh:1",
                "Connect a SafeHouse runtime with Sly 3 static mesh import support on Welcome.", cancellationToken).ConfigureAwait(false);
        var session = Directory.CreateTempSubdirectory(SessionPrefix);
        try
        {
            var package = Path.Combine(session.FullName, "overlay.zip");
            if (package.Contains(';'))
                throw new InvalidDataException("The SafeHouse editor needs a temporary directory path without semicolons.");
            var mods = Path.Combine(session.FullName, "Mods");
            var profile = Path.Combine(session.FullName, "Profile");
            Directory.CreateDirectory(mods);
            Directory.CreateDirectory(profile);
            if (nativeProject is not null)
            {
                if (nativeProject.World != world)
                    throw new InvalidDataException("The saved Map Editor project is for a different world.");
                SafeHouseNativeWorldProject.Write(nativeProject, Path.Combine(session.FullName, "world-overlay"));
            }
            var modelCommands = SafeHouseWorldMeshes.Stage(models, world.Code, session.FullName);
            var start = EditorStart(installation.RuntimePath!, installation.DataDirectory, world.Record, session.FullName,
                profile, mods, MakeCommands(changes, modelCommands, package));
            SafeHousePlaytest.ApplyRuntimeDependencyPath(start, installation);
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(90));
            using var process = Process.Start(start) ?? throw new InvalidOperationException("The SafeHouse editor could not start.");
            var output = process.StandardOutput.ReadToEndAsync();
            var errors = process.StandardError.ReadToEndAsync();
            try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
            catch (OperationCanceledException)
            {
                try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
                await process.WaitForExitAsync().ConfigureAwait(false);
                cancellationToken.ThrowIfCancellationRequested();
                throw new TimeoutException("The SafeHouse editor did not finish building the world overlay within 90 seconds.");
            }
            var stdout = await output.ConfigureAwait(false);
            var stderr = await errors.ConfigureAwait(false);
            if (process.ExitCode != 0 || !File.Exists(package))
                throw new InvalidDataException(
                    $"The SafeHouse editor could not export {world.Code} (exit code {process.ExitCode}). " +
                    (SafeHouseWorldMeshes.ReadFailure(stdout) ?? LastLine(stderr)));
            VerifyMoves(changes, stdout);
            var parts = ReadChangedParts(package, world, installation.Region);
            if (models.Length > 0) SafeHouseWorldMeshes.Verify(models, stdout, parts);
            if (!SavedParts.Match(stdout).Success)
                throw new InvalidDataException("The SafeHouse editor did not confirm that it saved the changed world parts.");

            var destination = Path.GetDirectoryName(target)!;
            Directory.CreateDirectory(destination);
            var staged = Path.Combine(destination, $".sly-world-{Guid.NewGuid():N}.tmp");
            try
            {
                File.Copy(package, staged);
                cancellationToken.ThrowIfCancellationRequested();
                File.Move(staged, target, overwrite: true);
            }
            finally { File.Delete(staged); }
            return new Result(parts, stdout);
        }
        finally { CleanSession(session); }
    }

    internal static ProcessStartInfo EditorStart(string executable, string data, int record, string session, string profile,
        string mods, string commands)
    {
        var start = new ProcessStartInfo(executable)
        {
            UseShellExecute = false, CreateNoWindow = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        foreach (var argument in new[] {
            "--data-dir", data, "--user-dir", profile, "--mods", mods, "--no-mod-packages",
            "--editor", record.ToString(CultureInfo.InvariantCulture), "--editor-hidden", "--editor-size", "800x600",
            "--editor-project", Path.Combine(session, "world-overlay"), "--editor-do", commands })
            start.ArgumentList.Add(argument);
        start.Environment.Remove("SLY3_MOD_PACKAGE");
        start.Environment.Remove("SLY2_MODS");
        return start;
    }

    private static string MakeCommands(IEnumerable<Move> changes, IEnumerable<string> models, string package)
    {
        var commands = changes.Select(move => FormattableString.Invariant(
            $"select:{move.Oid};selprint;move:{(float)move.X:R},{(float)move.Y:R},{(float)move.Z:R};selprint"));
        return string.Join(";", commands.Concat(models).Append($"save;zip:{package};quit"));
    }

    private static void VerifyMoves(IEnumerable<Move> changes, string stdout)
    {
        var expected = changes.ToArray();
        var counts = SelectionCount.Matches(stdout);
        var selected = SelectedObject.Matches(stdout);
        if (counts.Count != expected.Length * 2 || selected.Count != expected.Length * 2
            || counts.Any(match => match.Groups[1].Value != "1"))
            throw new InvalidDataException("SafeHouse did not resolve every queued object to one native placement.");
        for (int i = 0; i < expected.Length; i++)
        {
            var edit = expected[i];
            var before = selected[i * 2];
            var after = selected[i * 2 + 1];
            if (!MatchIdentity(before, edit) || !MatchIdentity(after, edit))
                throw new InvalidDataException($"SafeHouse selected a different native object for OID {edit.Oid}. Use the placed object, not its proxy ID.");
            if (!MovedAsExpected(before, after, "x", (float)edit.X) || !MovedAsExpected(before, after, "y", (float)edit.Y)
                || !MovedAsExpected(before, after, "z", (float)edit.Z)
                || new[] { "x", "y", "z" }.All(axis => before.Groups[axis].Value == after.Groups[axis].Value))
                throw new InvalidDataException($"SafeHouse did not apply the requested coordinates to OID {edit.Oid}.");
        }
    }

    private static bool MatchIdentity(Match match, Move move) =>
        int.Parse(match.Groups["oid"].Value, CultureInfo.InvariantCulture) == move.Oid
        && (string.IsNullOrWhiteSpace(move.ClassName)
            || string.Equals(match.Groups["class"].Value, move.ClassName.Trim(), StringComparison.OrdinalIgnoreCase));

    private static bool MovedAsExpected(Match before, Match after, string axis, float delta)
    {
        if (!double.TryParse(before.Groups[axis].Value, NumberStyles.Float, CultureInfo.InvariantCulture, out var from)
            || !double.TryParse(after.Groups[axis].Value, NumberStyles.Float, CultureInfo.InvariantCulture, out var to)) return false;
        // The native editor prints two decimals. A float position can lose additional precision far from the origin.
        var tolerance = 0.02 + Math.Max(Math.Abs(from), Math.Abs(to)) * 0.0000003;
        return double.IsFinite(from) && double.IsFinite(to) && Math.Abs(to - from - delta) <= tolerance;
    }

    private static string[] ReadChangedParts(string file, SafeHouseInstallations.World world, string region)
    {
        using var archive = ZipFile.OpenRead(file);
        if (archive.GetEntry("mod.json") is not { Length: > 0 and < 1024 * 1024 } manifest)
            throw new InvalidDataException("The SafeHouse export is missing its native mod manifest.");
        using var source = manifest.Open();
        using var json = JsonDocument.Parse(source);
        var root = json.RootElement;
        if (root.GetProperty("format").GetString() != "safehouse-mod" || root.GetProperty("format_version").GetInt32() != 1
            || root.GetProperty("game").GetString() != "sly3"
            || !root.GetProperty("regions").EnumerateArray().Any(item => item.GetString() == region)
            || !root.GetProperty("worlds").EnumerateArray().Any(item => item.GetProperty("record").GetInt32() == world.Record))
            throw new InvalidDataException("The SafeHouse export does not match the selected edition and world.");
        var prefix = $"files/Worlds/{world.Code}/";
        var parts = archive.Entries.Where(entry => entry.Length > 0 && entry.FullName.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
            .Select(entry => entry.FullName).ToArray();
        if (!parts.Any(path => path.EndsWith("/Objects.bin", StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException("The SafeHouse export does not contain a changed object part for this world.");
        return parts;
    }

    private static string? LastLine(string output) =>
        output.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).LastOrDefault();

    private static void CleanSession(DirectoryInfo session)
    {
        var temp = Path.TrimEndingDirectorySeparator(Path.GetFullPath(Path.GetTempPath()));
        if (!string.Equals(session.Parent?.FullName, temp, StringComparison.OrdinalIgnoreCase)
            || !session.Name.StartsWith(SessionPrefix, StringComparison.Ordinal)) return;
        try { session.Delete(recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
