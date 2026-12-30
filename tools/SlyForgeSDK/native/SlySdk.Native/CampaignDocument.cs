using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

// Data edited by the campaign window. A chapter owns one level zone, an
// entrance, a forward exit and a sequence of missions. Coordinates are tiles
// counted from the south-west corner, just like sly::terrain::Patch.
internal sealed class CampaignDocument
{
    internal const string Entry = "editor/campaign.json";
    internal const int MaxChapters = 4, MaxMissions = 8, MaxGoals = 8, Cells = 36;
    internal static readonly uint[] Colors = [0x318e99, 0x7d74bc, 0xc36a4c, 0x47835c, 0x5778a5];
    static readonly JsonSerializerOptions Options = new()
    {
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        MaxDepth = 14
    };

    public required int Format { get; set; }
    public required Guid Key { get; set; }
    public required string Name { get; set; }
    public required string Author { get; set; }
    public required string Version { get; set; }
    public required string Ending { get; set; }
    public required List<Chapter> Chapters { get; set; }
    [JsonIgnore] internal string PackageId => "campaign-" + Key.ToString("N");

    internal sealed class Chapter
    {
        public required string Name { get; set; }
        public required int Start { get; set; }
        public required int Exit { get; set; }
        public required int Color { get; set; }
        public required int[] Height { get; set; }
        public required List<Mission> Missions { get; set; }
    }

    internal sealed class Mission
    {
        public required string Name { get; set; }
        public required List<Goal> Goals { get; set; }
    }

    internal sealed class Goal
    {
        public required string Label { get; set; }
        public required int Cell { get; set; }
        public required int Seconds { get; set; }
    }

    internal static string Tile(int i) => $"{(char)('A' + i % 6)}{i / 6 + 1}";

    internal static CampaignDocument Blank(bool nl) => new()
    {
        Key = Guid.NewGuid(), Format = 1, Name = nl ? "Mijn campagne" : "My campaign",
        Author = nl ? "Maker" : "Creator", Version = "1.0.0",
        Ending = nl ? "Campagne voltooid!" : "Campaign complete!", Chapters = []
    };

    internal static Chapter AddLevel(bool nl, int index) => new()
    {
        Name = $"{(nl ? "Hoofdstuk" : "Chapter")} {index + 1}", Start = 7, Exit = 28,
        Color = index % Colors.Length, Height = new int[Cells],
        Missions = [AddMission(nl, 0)]
    };

    internal static Mission AddMission(bool nl, int index) => new()
    {
        Name = $"{(nl ? "Missie" : "Mission")} {index + 1}",
        Goals = [new Goal { Label = nl ? "Bereik het baken" : "Reach the beacon", Cell = index % 2 == 0 ? 10 : 25, Seconds = 0 }]
    };

    internal static CampaignDocument Example(bool nl)
    {
        var doc = Blank(nl);
        doc.Name = nl ? "De laatste vuurtoren" : "The last lighthouse";
        doc.Ending = nl ? "De kust is weer verlicht!" : "The coast is lit again!";
        var quay = AddLevel(nl, 0);
        quay.Name = nl ? "Aan de kade" : "At the pier";
        quay.Missions[0].Name = nl ? "Herstel het signaal" : "Restore the signal";
        quay.Missions[0].Goals =
        [
            new() { Label = nl ? "Haal de lens" : "Fetch the lens", Cell = 13, Seconds = 0 },
            new() { Label = nl ? "Richt de spiegel" : "Align the mirror", Cell = 22, Seconds = 2 }
        ];
        for (int i = 0; i < Cells; ++i) quay.Height[i] = i / 12;
        var tower = AddLevel(nl, 1);
        tower.Name = nl ? "De lichtkamer" : "The lantern room";
        tower.Start = 25;
        tower.Exit = 10;
        tower.Missions =
        [
            new() { Name = nl ? "De voeding" : "Power supply", Goals =
                [new() { Label = nl ? "Start de dynamo" : "Start the dynamo", Cell = 8, Seconds = 2 }] },
            new() { Name = nl ? "Het licht" : "First light", Goals =
                [new() { Label = nl ? "Ontsteek de lamp" : "Light the lamp", Cell = 27, Seconds = 3 }] }
        ];
        for (int i = 0; i < Cells; ++i) tower.Height[i] = Math.Min(3, i % 6);
        doc.Chapters.AddRange([quay, tower]);
        return doc;
    }

    internal byte[] Encode() => JsonSerializer.SerializeToUtf8Bytes(this, Options);

    internal static CampaignDocument Read(byte[] data, bool nl)
    {
        if (data.Length is 0 or > 131072) throw new InvalidDataException(nl ? "Ongeldige campagnegrootte." : "Invalid campaign size.");
        var doc = JsonSerializer.Deserialize<CampaignDocument>(data, Options);
        if (doc == null) throw new InvalidDataException(nl ? "Campagne ontbreekt." : "Missing campaign.");
        doc.Validate(nl, false);
        return doc;
    }

    // Structural bounds also apply to unfinished drafts. Only a playable
    // export needs a complete, walkable route and non-empty native strings.
    internal void Validate(bool nl, bool playable)
    {
        string T(string n, string e) => nl ? n : e;
        void Require(bool ok, string issue)
        {
            if (!ok) throw new InvalidDataException(issue);
        }
        void Text(string s, int max, string field, bool hud = true)
        {
            if (s == null || s.Length > max || s.Any(char.IsControl))
                throw new InvalidDataException($"{field} · {T("maximaal", "maximum")} {max}");
            if (!playable) return;
            Require(!string.IsNullOrWhiteSpace(s), field + T(" ontbreekt.", " is empty."));
            if (hud) Require(s.All(c => c is >= ' ' and <= '~' and not '&'),
                field + T(" · Gebruik gewone ASCII-tekens zonder & voor de speltekst.",
                    " · Use plain ASCII without & in game text."));
        }
        bool TileOk(int cell) => cell is >= 0 and < Cells;
        string invalid = T("Ongeldige campagnegegevens.", "Invalid campaign data.");
        if (Format != 1 || Key == Guid.Empty || Chapters == null || Chapters.Count > MaxChapters)
            throw new InvalidDataException(invalid);
        Text(Name, 64, T("Naam", "Name"), false);
        Text(Author, 64, T("Auteur", "Author"), false);
        Text(Version, 32, T("Versie", "Version"), false);
        Text(Ending, 31, T("Eindtekst", "Closing line"));
        if (playable)
        {
            Require(GuestLibrary.ValidVersion(Version), T("Gebruik een versie zoals 1.0.0.", "Use a version such as 1.0.0."));
            Require(Chapters.Count != 0, T("Voeg eerst een hoofdstuk toe.", "Add a chapter first."));
        }
        for (int c = 0; c < Chapters.Count; ++c)
        {
            var z = Chapters[c];
            string id = $"{T("Hoofdstuk", "Chapter")} {c + 1}";
            if (z == null || z.Height is not { Length: Cells } || z.Height.Any(h => h is < 0 or > 3) ||
                z.Color < 0 || z.Color >= Colors.Length || z.Missions == null || z.Missions.Count > MaxMissions ||
                !TileOk(z.Start) || !TileOk(z.Exit)) throw new InvalidDataException(invalid);
            Text(z.Name, 31, id);
            if (playable)
            {
                Require(z.Start != z.Exit, id + T(" · Verplaats de uitgang weg van de start.", " · Move the exit off the start."));
                Require(z.Missions.Count > 0, id + T(" · Voeg een missie toe.", " · Add a mission."));
            }
            int previous = z.Start;
            for (int m = 0; m < z.Missions.Count; ++m)
            {
                var job = z.Missions[m];
                string mission = $"{id} · {T("missie", "mission")} {m+1}";
                if (job == null || job.Goals == null || job.Goals.Count > MaxGoals) throw new InvalidDataException(invalid);
                Text(job.Name, 31, mission);
                if (playable) Require(job.Goals.Count != 0, mission + T(" · Voeg een doel toe.", " · Add an objective."));
                for (int g = 0; g < job.Goals.Count; ++g)
                {
                    var goal = job.Goals[g];
                    if (goal == null || !TileOk(goal.Cell) || goal.Seconds is < 0 or > 10) throw new InvalidDataException(invalid);
                    string target = $"{mission} · {T("doel", "objective")} {g+1}";
                    Text(goal.Label, 31, target);
                    if (playable) Require(goal.Cell != previous && goal.Cell != z.Exit && goal.Cell != z.Start,
                        target + T(" · Kies een vrij vak, weg van start, uitgang en vorig doel.",
                            " · Choose a tile away from the start, exit and previous objective."));
                    previous = goal.Cell;
                }
            }
        }
    }
}
