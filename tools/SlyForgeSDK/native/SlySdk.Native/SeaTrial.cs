using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// The built-in sailing sample stays independent of any open mod. Only a
// normal F5 run can select a project-defined sea trial.
internal sealed record SeaTrial(bool Ai, int? Opponent, bool Guest)
{
    internal const string World = "p_at_sea";
    private string? Language { get; init; }

    internal static bool IsProject(ProjectArchive? project)
    {
        if (project == null || !GuestWorkspace.IsGuest(project) || GuestBehavior.Kind(project) != null ||
            ObjectSamples.Mode(project) != null) return false;
        if (project.Entries.TryGetValue(GuestWorkspace.Manifest, out var manifest))
        {
            try
            {
                if (GuestLibrary.ReadLaunch(GuestLibrary.Object(manifest, 6)) == "sea") return true;
            }
            catch (Exception issue) when (issue is JsonException or InvalidDataException or InvalidOperationException or ArgumentException)
            {
                // Incomplete edits stay open for repair. Build reports the exact manifest issue.
                return false;
            }
        }
        if (!project.Entries.ContainsKey(WorldMap.SourcePath) || !project.Entries.ContainsKey("include/ship.hpp") ||
            !project.Entries.TryGetValue(GuestWorkspace.CppMain, out var source)) return false;

        // A comment mentioning a destination should not change F5. Check the
        // opening quote's preceding code position using Studio's C++ lexer.
        const string literal = "\"" + World + "\"";
        var text = Encoding.UTF8.GetString(source);
        CppBrackets? code = null;
        for (int i = text.IndexOf(literal, StringComparison.Ordinal); i >= 0;
             i = text.IndexOf(literal, i + literal.Length, StringComparison.Ordinal))
            if (i == 0 || (code ??= new CppBrackets(text)).InCode(i - 1)) return true;
        return false;
    }

    internal static SeaTrial? Select(ProjectArchive? project, bool originalWorld, bool testWorld,
        SafeHouseInstallations.World? target, string? runtimeOverride, bool? sampleAi, int? opponent)
    {
        if (sampleAi is bool ai) return new(ai, opponent, false);
        return !originalWorld && !testWorld && target == null && runtimeOverride == null && IsProject(project)
            ? new(false, null, true) : null;
    }

    // Only the validated package opts into the language argument. Legacy sea
    // projects and the built-in sailing sample keep their original arguments.
    internal SeaTrial ForBuild(GuestBuild.Result result, string language) =>
        Guest && result.SeaLaunch ? this with { Language = language == "en" ? "en" : "nl" } : this;

    internal void Configure(ProcessStartInfo start)
    {
        var args = start.ArgumentList;
        if (!args.Contains("--no-mod-packages") || args.Contains("--world") || args.Contains("--mod-free-roam")
            || !args.Remove("--mod-test-world"))
            throw new InvalidOperationException("The sea trial requires a clean test profile.");
        if (Guest && (!args.Contains("--guest-library") || !args.Contains("--guest-required") ||
            start.Environment.ContainsKey("SLY3_RUNTIME_TEST_MODULE")))
            throw new InvalidOperationException("A sailing mod requires an approved test library.");

        args.Add("--mod-sea-test");
        if (Guest)
        {
            if (Language != null)
            {
                args.Add("--sea-language");
                args.Add(Language);
            }
            args.Add("--sea-actor");
            args.Add("44092");
        }
        args.Add("--sea-ai");
        args.Add(Ai ? "on" : "off");
        if (Ai && Opponent is int opponent)
        {
            args.Add("--sea-ai-actor");
            args.Add(opponent.ToString(CultureInfo.InvariantCulture));
        }
    }
}
