using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static class SafeHouseSpliceScripts
{
    internal const string SourceIndex = "data/NativeSpliceSources.json";
    private const string SourceFolder = "scripts/splice/";
    private const int SourceLimit = 2 * 1024 * 1024;
    private static readonly UTF8Encoding Utf8 = new(false, true);
    // The native editor preserves module slots because existing objects refer to their module by number.
    private static readonly Regex Module = new(@"^\s*\(module[ \t]+[0-9]+\b", RegexOptions.Multiline | RegexOptions.CultureInvariant);
    private static readonly Regex LineNumber = new(@"\bline (?<line>[0-9]+)\b", RegexOptions.CultureInvariant);

    internal sealed record Origin(string SourcePath, string Region, int Record, int GroupIndex, string PartPath, string BaseHash, string WorldHash);
    internal sealed record Draft(Origin Origin, string Source);
    internal sealed record Overlay(int Record, string IndexPath, string WorldHash, int Format, string PartPath, byte[] Bytes);
    internal sealed record Problem(string SourcePath, int Line, string Message, bool Error);

    internal static bool IsSource(string path) => path.StartsWith(SourceFolder, StringComparison.Ordinal)
        && path.EndsWith(".splice", StringComparison.OrdinalIgnoreCase);

    internal static Origin[] Origins(ProjectArchive archive)
    {
        if (!archive.Entries.ContainsKey(SourceIndex)) return [];
        var records = JsonSerializer.Deserialize<Origin[]>(archive.ReadText(SourceIndex))
            ?? throw new InvalidDataException("Splice source origins are missing.");
        if (records.Any(origin => origin is null || origin.SourcePath is not { } path || !IsSource(path)
            || origin.Region is not ("Europe" or "USA") || origin.Record < 0 || origin.GroupIndex < 0
            || string.IsNullOrWhiteSpace(origin.PartPath) || string.IsNullOrWhiteSpace(origin.BaseHash)
            || string.IsNullOrWhiteSpace(origin.WorldHash) || !archive.Entries.ContainsKey(path))
            || records.Select(origin => origin.SourcePath).Distinct(StringComparer.OrdinalIgnoreCase).Count() != records.Length
            || records.Select(origin => (origin.Region, origin.Record, origin.GroupIndex)).Distinct().Count() != records.Length)
            throw new InvalidDataException("The project contains invalid Splice source origins.");
        return records;
    }

    internal static string Import(ProjectArchive archive, SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, SafeHouseWorldBridge.World index, SafeHouseWorldBridge.Group group, string groupName)
    {
        if (!archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("The project's region does not match the selected original Splice source.");
        if (world.Record != index.Record || world.Code != index.Code || !index.Groups.Contains(group))
            throw new InvalidDataException("The selected Splice group does not belong to this world.");
        var origins = Origins(archive);
        var existing = origins.SingleOrDefault(origin => origin.Region == game.Region
            && origin.Record == world.Record && origin.GroupIndex == group.Index);
        if (existing is not null) return existing.SourcePath;

        var source = ReadOriginal(CheckedPath(game, world, group.ScriptsPart));
        var path = FormattableString.Invariant($"{SourceFolder}{game.Region}/{world.Record:D3}/{group.Index:D3}-{groupName}.splice");
        if (archive.Entries.Keys.Contains(path, StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("A Splice project file already occupies the new copy's path.");
        var origin = new Origin(path, game.Region, world.Record, group.Index, group.ScriptsPart, Hash(source),
            GetWorldHash(game, world, index.IndexFile));
        var metadata = JsonSerializer.Serialize(origins.Append(origin));
        archive.SetText(path, source);
        archive.SetText(SourceIndex, metadata);
        return path;
    }

    internal static Draft[] Changed(ProjectArchive archive) => Origins(archive)
        .Select(origin => new Draft(origin, archive.ReadText(origin.SourcePath)))
        .Where(draft => IsChanged(draft.Origin, draft.Source))
        .ToArray();

    internal static async Task<IReadOnlyList<Overlay>> PrepareOverlays(SafeHouseInstallations.Installation game,
        IReadOnlyList<Draft> drafts, CancellationToken token)
    {
        var (overlays, problems) = await Check(game, drafts, token).ConfigureAwait(false);
        if (problems.FirstOrDefault(problem => problem.Error) is { } error)
            throw new InvalidDataException($"{error.SourcePath}:{Math.Max(1, error.Line)}: {error.Message}");
        return overlays;
    }

    internal static async Task<(IReadOnlyList<Overlay> Overlays, IReadOnlyList<Problem> Problems)> Check(
        SafeHouseInstallations.Installation game, IReadOnlyList<Draft> drafts, CancellationToken token = default)
    {
        if (drafts.Count == 0) return ([], []);
        if (!File.Exists(game.RuntimePath))
            throw new InvalidOperationException("Checking Splice requires a SafeHouse runtime with the native world editor.");
        if (drafts.Any(draft => draft.Origin.Region != game.Region))
            throw new InvalidDataException("Select the original Splice source's edition before validating or exporting it.");
        using var installation = JsonDocument.Parse(File.ReadAllBytes(game.ManifestPath));
        var format = installation.RootElement.GetProperty("format_version").GetInt32();
        var overlays = new List<Overlay>();
        var problems = new List<Problem>();
        foreach (var group in drafts.GroupBy(draft => draft.Origin.Record))
        {
            token.ThrowIfCancellationRequested();
            var world = game.Worlds.SingleOrDefault(world => world.Record == group.Key)
                ?? throw new InvalidDataException("A Splice source world is missing in the selected installation.");
            var index = SafeHouseWorldBridge.ReadWorld(game.DataDirectory, world.Record);
            var worldHash = GetWorldHash(game, world, index.IndexFile);
            var validated = new List<(Draft Draft, Overlay Overlay)>();
            foreach (var draft in group)
            {
                var origin = draft.Origin;
                var sourceGroup = index.Groups.SingleOrDefault(item => item.Index == origin.GroupIndex);
                var matchingPart = sourceGroup?.ScriptsPart == origin.PartPath && worldHash == origin.WorldHash;
                var original = matchingPart ? ReadOriginal(CheckedPath(game, world, origin.PartPath)) : null;
                if (original is null || Hash(original) != origin.BaseHash)
                {
                    problems.Add(new Problem(origin.SourcePath, 0,
                        "The original world or Splice part has changed since this project copy was made.", true));
                    continue;
                }
                if (Utf8.GetByteCount(draft.Source) is 0 or > SourceLimit || draft.Source.Contains('\0'))
                {
                    problems.Add(new Problem(origin.SourcePath, 0, "Enter a nonempty Splice source under 2 MiB.", true));
                    continue;
                }
                if (Module.Count(draft.Source) < Module.Count(original))
                {
                    problems.Add(new Problem(origin.SourcePath, 0,
                        "Do not remove original module slots. World objects reference those module indices.", true));
                    continue;
                }
                validated.Add((draft, new Overlay(world.Record, index.IndexFile, worldHash, format, origin.PartPath, Utf8.GetBytes(draft.Source))));
            }
            foreach (var batch in validated.Chunk(16))
            {
                var diagnostics = await RunNativeCheck(game, world, batch.Select(item => item.Draft).ToArray(), token).ConfigureAwait(false);
                problems.AddRange(diagnostics);
                overlays.AddRange(batch.Where(item => !diagnostics.Any(diagnostic => diagnostic.Error
                    && diagnostic.SourcePath == item.Draft.Origin.SourcePath)).Select(item => item.Overlay));
            }
        }
        return (overlays, problems);
    }

    private static async Task<IReadOnlyList<Problem>> RunNativeCheck(SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, Draft[] drafts, CancellationToken token)
    {
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var profile = Directory.CreateDirectory(Path.Combine(session.FullName, "Profile"));
            var mods = Directory.CreateDirectory(Path.Combine(session.FullName, "Mods"));
            var commands = new List<string>(drafts.Length + 1);
            for (var i = 0; i < drafts.Length; i++)
            {
                var source = Path.Combine(session.FullName, $"script-{i:D2}.splice");
                if (source.Contains(';')) throw new InvalidDataException("SafeHouse editor command paths cannot contain semicolons.");
                await File.WriteAllTextAsync(source, drafts[i].Source, Utf8, token).ConfigureAwait(false);
                commands.Add($"scriptcheck:{source}");
            }
            commands.Add("quit");
            var start = SafeHouseWorldEditing.EditorStart(game.RuntimePath!, game.DataDirectory, world.Record, session.FullName,
                profile.FullName, mods.FullName, string.Join(';', commands));
            SafeHousePlaytest.ApplyRuntimeDependencyPath(start, game);
            var report = new List<Problem>();
            var script = -1;
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(90));
            using var process = Process.Start(start) ?? throw new InvalidOperationException("The SafeHouse editor could not start.");
            var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, line =>
            {
                const string check = "editor: script check ";
                const string warning = "editor: script problem: ";
                if (line.StartsWith(check, StringComparison.Ordinal))
                {
                    script++;
                    if (script < drafts.Length && !line.StartsWith(check + "ok ", StringComparison.Ordinal))
                        report.Add(new Problem(drafts[script].Origin.SourcePath, ReportedLine(line), line[check.Length..], true));
                }
                else if (line.StartsWith(warning, StringComparison.Ordinal) && script >= 0 && script < drafts.Length && report.Count < 120)
                    report.Add(new Problem(drafts[script].Origin.SourcePath, ReportedLine(line), line[warning.Length..], false));
            });
            var errors = SafeHousePlaytest.ReadOutput(process.StandardError);
            try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
            catch (OperationCanceledException)
            {
                try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
                await process.WaitForExitAsync().ConfigureAwait(false);
                token.ThrowIfCancellationRequested();
                throw new TimeoutException("SafeHouse did not finish checking Splice within 90 seconds.");
            }
            await Task.WhenAll(output, errors).ConfigureAwait(false);
            if (process.ExitCode != 0 || script != drafts.Length - 1)
                throw new InvalidDataException($"SafeHouse did not check every Splice source for {world.Code}. {errors.Result.LastOrDefault()}");
            return report;
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
    }

    private static int ReportedLine(string message) =>
        int.TryParse(LineNumber.Match(message).Groups["line"].Value, NumberStyles.None, CultureInfo.InvariantCulture, out var line) ? line : 0;

    private static string ReadOriginal(string path)
    {
        using var input = File.OpenRead(path);
        if (input.Length is 0 or > SourceLimit) throw new InvalidDataException("The installed Splice source is empty or over 2 MiB.");
        using var reader = new StreamReader(input, Utf8, detectEncodingFromByteOrderMarks: false);
        return reader.ReadToEnd();
    }

    internal static bool IsChanged(Origin origin, string source) => Hash(source) != origin.BaseHash;

    internal static string VerifiedOriginal(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, Origin origin)
    {
        if (game.Region != origin.Region || world.Record != origin.Record)
            throw new InvalidDataException("This level does not match the project copy.");
        var index = SafeHouseWorldBridge.ReadWorld(game.DataDirectory, world.Record);
        if (!index.Groups.Any(g => g.Index == origin.GroupIndex && g.ScriptsPart == origin.PartPath)
            || GetWorldHash(game, world, index.IndexFile) != origin.WorldHash)
            throw new InvalidDataException("The level no longer matches the imported Splice source.");
        var source = ReadOriginal(CheckedPath(game, world, origin.PartPath));
        if (IsChanged(origin, source)) throw new InvalidDataException("The original Splice source has changed.");
        return source;
    }

    private static string Hash(string source) => Convert.ToHexString(SHA256.HashData(Utf8.GetBytes(source)));

    private static string GetWorldHash(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, string index)
    {
        using var file = File.OpenRead(CheckedPath(game, world, index));
        using var metadata = JsonDocument.Parse(file);
        var hash = metadata.RootElement.GetProperty("fnv64").GetString();
        return hash is { Length: 16 } && hash.All(Uri.IsHexDigit)
            ? hash.ToLowerInvariant() : throw new InvalidDataException("The original world index is missing its native hash.");
    }

    private static string CheckedPath(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, string path)
    {
        if (!path.StartsWith($"Worlds/{world.Code}/", StringComparison.Ordinal)
            || path.Contains('\\') || path.Contains(':') || path.Split('/').Any(piece => piece is "." or ".." or ""))
            throw new InvalidDataException("The selected Splice data path is outside the original world.");
        return Path.Combine(game.DataDirectory, path);
    }
}
