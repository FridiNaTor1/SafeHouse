using System.Globalization;
using System.Text;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

internal enum LevelRole { Hub, Exterior, Interior, Water, Challenge, Training, Other, Menu }

internal sealed record LevelDescription(World World, string Title, int EpisodeId, string Episode,
    LevelRole Kind, string Role, string Edition, string Accent, string Keywords)
{
    public string Number => World.Record.ToString("D2", CultureInfo.InvariantCulture);
    public string Code => World.Code;
    public string Details => Episode == Role ? Role : Episode + "  ·  " + Role;
    public string Identity => $"{Number}  ·  {Code}  ·  {Edition}";
    public string AccessibleName => $"{Title}  ·  {Details}  ·  {Identity}";
    public override string ToString() => AccessibleName;

    internal bool Matches(string[] terms) => terms.All(term =>
    {
        var id = term.AsSpan().TrimStart('#');
        return int.TryParse(id, NumberStyles.None, CultureInfo.InvariantCulture, out var number)
            ? World.Record == number : Keywords.Contains(term, StringComparison.OrdinalIgnoreCase);
    });
}

internal static class LevelCatalog
{
    // Both local extraction manifests use these same (record, code) pairs.
    // The catalog annotates installations. It never supplies missing worlds.
    private sealed record Area(int Id, string Nl, string En, string Accent, string Aliases = "");
    private static readonly Area Training = new(2, "Training", "Training", "#B6A6FF", "trainer");
    private static readonly Area Venice = new(3, "Venetië", "Venice", "#83CAFF", "italy italia italië");
    private static readonly Area Outback = new(4, "Outback", "Outback", "#F8B477", "australia australië");
    private static readonly Area Holland = new(5, "Nederland", "Holland", "#76DBC5", "netherlands");
    private static readonly Area China = new(6, "China", "China", "#F99B9F");
    private static readonly Area Pirate = new(7, "Piraten", "Pirates", "#6DD2F3", "pirate");
    private static readonly Area Kaine = new(8, "Kaine-eiland", "Kaine Island", "#F5D17D", "isle of kaine");
    private static readonly Area Other = new(99, "Overige", "Other", "#ACBAD2");
    private sealed record Map(Area Area, LevelRole Role, string Nl, string En, string Aliases = "");
    private static readonly Dictionary<(int, string), Map> Labels = new()
    {
        [(2, "i_trainer")] = new(Training, LevelRole.Training, "Trainingsruimte", "Hazard Room", "training room"),
        [(3, "v_ext")] = new(Venice, LevelRole.Hub, "Straten van Venetië", "Streets of Venice"),
        [(4, "v_canal")] = new(Venice, LevelRole.Water, "Kanalen van Venetië", "Venice canals", "kanaal boat boten"),
        [(5, "v_apt")] = new(Venice, LevelRole.Interior, "Koffiehuis", "Coffeehouse", "apartment appartement guard duty"),
        [(6, "v_gauntlet")] = new(Venice, LevelRole.Interior, "Kelderparcours", "Cellar gauntlet", "into the depths"),
        [(7, "v_interpol")] = new(Venice, LevelRole.Interior, "Interpol-kantoor", "Interpol office", "police politie"),
        [(8, "o_ext")] = new(Outback, LevelRole.Hub, "Australische Outback", "Australian Outback"),
        [(9, "o_quarry")] = new(Outback, LevelRole.Exterior, "Steengroeve", "Quarry"),
        [(10, "o_arena")] = new(Outback, LevelRole.Exterior, "Olievelden", "Oil fields", "the claw arena"),
        [(11, "o_cave_a")] = new(Outback, LevelRole.Interior, "Grot A", "Cave A", "big truck"),
        [(12, "o_cave_b")] = new(Outback, LevelRole.Interior, "Grot B", "Cave B", "dark caves"),
        [(13, "o_bar")] = new(Outback, LevelRole.Interior, "Limonadebar", "Lemonade bar"),
        [(14, "o_cave_murray")] = new(Outback, LevelRole.Interior, "Grot van Murray", "Murray’s cave"),
        [(15, "h_ext")] = new(Holland, LevelRole.Hub, "Nederlands platteland", "Dutch countryside"),
        [(16, "h_hotel")] = new(Holland, LevelRole.Interior, "Hotel", "Hotel"),
        [(17, "h_hangar_a")] = new(Holland, LevelRole.Interior, "Hangar A", "Hangar A"),
        [(18, "h_hangar_b")] = new(Holland, LevelRole.Interior, "Hangar B", "Hangar B"),
        [(19, "h_hangar_c")] = new(Holland, LevelRole.Interior, "Hangar C", "Hangar C"),
        [(20, "h_sewer")] = new(Holland, LevelRole.Interior, "Riolering", "Sewers", "riool"),
        [(21, "h_dogfight")] = new(Holland, LevelRole.Challenge, "Luchtgevecht", "Dogfight", "air combat aces"),
        [(22, "h_hack")] = new(Holland, LevelRole.Challenge, "Hackathon", "Hackathon", "hacking"),
        [(23, "c_ext")] = new(China, LevelRole.Hub, "Chinese stad", "Chinese town"),
        [(24, "c_intro")] = new(China, LevelRole.Challenge, "Aankomst in China", "Arrival in China", "intro"),
        [(25, "c_flashback")] = new(China, LevelRole.Challenge, "Terugblik van de Pandakoning", "Panda King flashback"),
        [(26, "c_forest")] = new(China, LevelRole.Exterior, "Boomtoppen", "Forest treetops", "bos woud"),
        [(27, "c_apt")] = new(China, LevelRole.Interior, "Appartement", "Apartment"),
        [(28, "c_hall_a")] = new(China, LevelRole.Interior, "Hal A", "Hall A"),
        [(29, "c_hall_b")] = new(China, LevelRole.Interior, "Hal B", "Hall B"),
        [(30, "c_tilt_hall")] = new(China, LevelRole.Interior, "Kantelzaal", "Tilting hall"),
        [(31, "p_ext")] = new(Pirate, LevelRole.Hub, "Piratenhaven", "Pirate harbour", "harbor"),
        [(32, "p_at_sea")] = new(Pirate, LevelRole.Water, "Open zee", "Open sea", "naval battle zeeslag"),
        [(33, "p_dive")] = new(Pirate, LevelRole.Water, "Duiklocatie", "Dive site", "underwater onderwater"),
        [(34, "p_island_map")] = new(Pirate, LevelRole.Exterior, "Schateiland", "Treasure island", "treasure map schatkaart"),
        // One physical world is shared between the Prelude and the finale.
        [(35, "m_ext")] = new(Kaine, LevelRole.Hub, "Kaine-eiland", "Kaine Island", "prelude prologue proloog finale"),
        [(36, "m_underwater")] = new(Kaine, LevelRole.Water, "Onderwaterroute", "Underwater approach"),
        [(37, "m_vault")] = new(Kaine, LevelRole.Interior, "Cooperkluis", "Cooper vault"),
        [(38, "m_gauntlet")] = new(Kaine, LevelRole.Challenge, "Parcours van de voorouders", "Ancestral gauntlet"),
        [(39, "m_boss")] = new(Kaine, LevelRole.Challenge, "Eindgevecht", "Final battle", "boss dr m finale")
    };

    // For cross-edition atmosphere templates only. Never populate the game browser from this list.
    internal static World[] EnvironmentWorlds() => Labels.Keys.OrderBy(key => key.Item1)
        .Select(key => new World(key.Item1,key.Item2)).ToArray();

    internal static bool Playable(World world) => world.Record > 1 && OriginalLevelPicker.Playable(world);

    internal static LevelDescription Describe(World world, string region, bool nl)
    {
        var info = Labels.GetValueOrDefault((world.Record, world.Code)) ?? (world.Code switch
        {
            "dvd_menu" => new Map(Other, LevelRole.Menu, "Dvd-menu", "DVD menu"),
            "sampler_menu" => new Map(Other, LevelRole.Menu, "Demomenu", "Sampler menu"),
            _ => new Map(Other, LevelRole.Other, world.Code, world.Code)
        });
        var area = info.Area;
        var (roleNl, roleEn, synonyms) = info.Role switch
        {
            LevelRole.Hub => ("Buitenwereld", "Open world", "hub exterior buitengebied"),
            LevelRole.Exterior => ("Buitengebied", "Outdoor area", "exterior buiten"),
            LevelRole.Interior => ("Interieur", "Interior", "inside indoor binnen"),
            LevelRole.Water => ("Water", "Water", "sea zee"),
            LevelRole.Challenge => ("Missie", "Mission", "challenge uitdaging"),
            LevelRole.Training => ("Training", "Training", "tutorial"),
            LevelRole.Menu => ("Menu", "Menu", ""),
            _ => ("Level", "Level", "")
        };
        string edition = region == "Europe" ? "PAL" : region;
        var aliases = region switch { "Europe" => "Europe Europa", "USA" => "NTSC-U", _ => "" };
        string search = Fold($"{info.Nl} {info.En} {info.Aliases} {area.Nl} {area.En} {area.Aliases} " +
            $"{roleNl} {roleEn} {synonyms} {world.Code} {edition} {aliases} {world.Record:D2}");
        return new(world, nl ? info.Nl : info.En, area.Id, nl ? area.Nl : area.En, info.Role,
            nl ? roleNl : roleEn, edition, area.Accent, search);
    }

    internal static string[] Terms(string query) => Fold(query).Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);

    private static string Fold(string value) => new(value.Normalize(NormalizationForm.FormD)
        .Where(c => CharUnicodeInfo.GetUnicodeCategory(c) != UnicodeCategory.NonSpacingMark).ToArray());
}
