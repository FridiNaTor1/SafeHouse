using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Gadget = SlySdk.Native.SafeHouseGadgetTuning.Gadget;
using Values = SlySdk.Native.SafeHouseGadgetTuning.Values;

namespace SlySdk.Native;

// Stock item numbers are local to the selected disc. They are not scene, model or WASM handles.
internal static class GadgetSamples
{
    internal sealed record FixedGadget(int Id, string Actor, string Name, string NameNl)
    {
        public int Use { get; init; }
    }
    internal sealed record Catalog(Sample[] Samples, FixedGadget[] Fixed);
    internal sealed record Sample(string Region, Gadget Source, string Actor, string Name, string NameNl, Values Values)
    {
        public int Id => Source.Id;
        public int Use => Source.Use;
        public Values Original => Source.Original;
        public string FileName => $"{Actor} {Id:D2} - {Name}.slyn";
        public string Summary => Describe(this, false);
        public string SummaryNl => Describe(this, true);
    }

    internal static async Task<Sample[]> ReadAsync(SafeHouseInstallations.Installation game, CancellationToken token) =>
        (await ReadCatalogAsync(game, token).ConfigureAwait(false)).Samples;

    internal static async Task<Catalog> ReadCatalogAsync(SafeHouseInstallations.Installation game, CancellationToken token)
    {
        var records = await SafeHouseGadgetTuning.ReadAsync(game,
            "The selected Sly 3 runtime must support original gadget settings.", token).ConfigureAwait(false);
        return FromRecords(game.Region, records);
    }

    internal static Catalog FromRecords(string region, IReadOnlyList<Gadget> records)
    {
        if (region is not ("Europe" or "USA") || records.Count == 0)
            throw new InvalidDataException("A PAL or USA gadget catalog is required.");

        var ids = new HashSet<int>();
        var samples = new List<Sample>();
        var locked = new List<FixedGadget>();
        foreach (var item in records.OrderBy(record => record.Id))
        {
            if (item.Id < 0 || !ids.Add(item.Id) || item.Character.ValueKind != JsonValueKind.Number ||
                !item.Character.TryGetInt32(out int character) || item.Editable is null || item.Original is null)
                throw new InvalidDataException("Invalid gadget catalog row.");
            string actor = character switch
            {
                24 => "Sly", 25 => "Bentley", 26 => "Murray",
                _ => throw new InvalidDataException($"Unsupported character for gadget {item.Id}.")
            };
            // Menu text comes from the user's installation. Only safe short labels reach paths or Lua.
            string fallback = $"Gadget {item.Id}";
            if (item.Name == "ENGLISHpowerup_shield_name") fallback = $"Shield (record {item.Id})";
            string name = Label(item.Name, fallback);
            string nl = Label(item.NameNl, name);
            if (item.Editable.Length == 0)
            {
                locked.Add(new(item.Id, actor, name, nl) { Use = item.Use });
                continue;
            }

            var fields = item.Editable.ToHashSet(StringComparer.Ordinal);
            var original = item.Original;
            if (fields.Count != item.Editable.Length ||
                fields.Any(field => field is not ("powerCost" or "powerDrainPerSecond" or "price")) ||
                fields.Contains("powerCost") && (item.Use is not (1 or 2) || original.PowerCost is not (>= 1 and <= 100)) ||
                fields.Contains("powerDrainPerSecond") && (item.Use != 1 || original.PowerDrainPerSecond is not (>= 0 and <= 100)) ||
                fields.Contains("price") && original.Price is not (>= 1 and <= 9999))
                throw new InvalidDataException($"Unsupported original settings for gadget {item.Id}.");
            // Every offered field must differ from the stock baseline, even if it originally costs zero.
            var example = new Values(
                fields.Contains("powerCost") ? Power(original.PowerCost!.Value) : null,
                fields.Contains("powerDrainPerSecond") ? Power(original.PowerDrainPerSecond!.Value) : null,
                fields.Contains("price") ? Price(original.Price!.Value) : null);
            samples.Add(new(region, item, actor, name, nl, example));
        }
        return new(samples.ToArray(), locked.ToArray());

        static int Power(int value) => value < 100 ? value + 1 : 99;
        static int Price(int value) => value == 1 ? 2 : Math.Max(1, value * 3 / 4);
        static string Label(string? name, string fallback) =>
            name is { Length: > 0 and <= 55 } && name != "ENGLISHpowerup_shield_name" &&
            Regex.IsMatch(name, @"\A[\p{L}\p{N}][\p{L}\p{N} '\-()]*\z") ? name.Trim() : fallback;
    }

    internal static string Control(int use, bool nl) => (use, nl) switch
    {
        (1, true) => "Originele bediening · ingedrukt houden",
        (1, false) => "Original controls · hold",
        (2, true) => "Originele bediening · indrukken",
        (2, false) => "Original controls · press",
        (_, true) => "Originele werking · geen aparte knop",
        _ => "Original behaviour · no separate button"
    };

    private static string Describe(Sample sample, bool nl)
    {
        var values = new List<string> { Control(sample.Use, nl) };
        Add(nl ? "start" : "power", sample.Original.PowerCost, sample.Values.PowerCost);
        Add(nl ? "kracht/s" : "power/s", sample.Original.PowerDrainPerSecond, sample.Values.PowerDrainPerSecond);
        Add(nl ? "prijs" : "price", sample.Original.Price, sample.Values.Price);
        return string.Join(" · ", values);
        void Add(string label, int? before, int? after)
        {
            if (after.HasValue) values.Add($"{label} {before} → {after}");
        }
    }

    internal static ProjectArchive Create(Sample sample, string author)
    {
        string region = sample.Region == "Europe" ? "PAL" : "USA";
        var project = ProjectArchive.Create($"{sample.Actor} - {sample.Name}", author,
            $"Sly 3 {region}. Tune stock gadget {sample.Id} in Edit original gadget. " +
            "The game retains the controls and ability. Edit Runtime.lua to change the level tip.");
        project.Manifest["id"] = $"stock-{region.ToLowerInvariant()}-{sample.Id}";
        project.Manifest["category"] = "stock-gadget";
        project.Manifest["regions"] = new JsonArray(sample.Region);
        if (!SafeHouseGadgetTuning.Set(project, sample.Source, sample.Values))
            throw new InvalidDataException("A gadget sample needs editable settings.");
        var lua = Script(sample);
        SafeHouseLuaMods.ValidateSource(lua, SafeHouseLuaMods.ProjectSource);
        project.SetText(SafeHouseLuaMods.ProjectSource, lua);
        ProjectSession.Read(project).Write(project, "scripts", SafeHouseLuaMods.ProjectSource);
        return project;
    }

    private static string Script(Sample sample)
    {
        var title = sample.Name.Length <= 34 && sample.Name.All(char.IsAscii) ? sample.Name : $"Gadget {sample.Id}";
        var hint = sample.Use switch
        {
            1 => "Hold the assigned button.",
            2 => "Press the assigned button.",
            _ => "Uses the original game controls."
        };
        var note = sample.Source.Name == "ENGLISHpowerup_shield_name"
            ? "-- This USA record has an internal label. Availability during play is unconfirmed.\n"
            : "";
        return $$"""
            -- {{sample.Actor}} / {{title}} / stock item {{sample.Id}}
            -- Open Edit original gadget to tune this item. Clear a field to use its game value.
            -- {{sample.Summary}}
            -- These are the example's starting values. The saved settings are in gadget-edits/{{sample.Id}}.json.
            -- SafeHouse loads them from files/Gadgets/{{sample.Id}}.json in the exported .sly3mod.
            -- The game handles unlocking, effects and controls. This Lua hook only displays a tip.
            {{note}}local Mod = {}
            local showTip = true         -- Set to false to hide the tip.
            local onlyWorld = ""        -- Optional level code, for example "v_ext".
            local tip = "{{sample.Actor}} / {{title}} - {{hint}}"

            -- Return up to 80 printable ASCII characters after a level loads.
            function Mod.on_world_ready(context)
                if not showTip or context.world == "dvd_menu" or context.world == "sampler_menu" then
                    return nil
                end
                if onlyWorld == "" or context.world == onlyWorld then
                    return tip
                end
            end

            return Mod

            """;
    }
}
