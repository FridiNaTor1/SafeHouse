using System.IO;
using System.Text.Json;
using World = SlySdk.Native.SafeHouseInstallations.World;
using Store = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

// One shared, editable environment for each original playable world. These are
// level palettes. The weather-aware GLSL project handles changing conditions.
internal static class AfterglowProfiles
{
    internal static readonly World[] Worlds = LevelCatalog.EnvironmentWorlds();

    private sealed record Sky(double[] Horizon, double[] Zenith, double[] Mist, double Mix,
        double Cover, double Fog, double Light, double Elevation);

    // Keep the original day/night cues. Never add a canal plane or a forced
    // cloud layer to a cave, submarine sequence or an existing storm.
    private static readonly Sky Lagoon = new([.88,.37,.25],[.055,.024,.17],[.57,.32,.44],.44,.36,.19,.32,6);
    private static readonly Sky Desert = new([1,.63,.36],[.24,.32,.55],[.91,.54,.31],.48,.21,.17,.46,13);
    private static readonly Sky Meadow = new([.98,.54,.32],[.16,.22,.46],[.75,.48,.42],.42,.43,.16,.38,9);
    private static readonly Sky Frost = new([.86,.52,.45],[.09,.12,.32],[.58,.62,.76],.30,.64,.12,0,9);
    private static readonly Sky Coast = new([.98,.48,.25],[.11,.11,.34],[.76,.46,.38],.49,.43,.13,.43,7);

    private static byte[] Grade(World world, double warmth, double exposure, double contrast, double saturation) =>
        JsonSerializer.SerializeToUtf8Bytes(new {version=1,world=world.Record,sky=false,clouds=false,fog=false,
            water=false,moon=false,warmth,exposure,contrast,saturation});

    private static byte[] Outdoors(World world, Sky tone, double warmth, double exposure, double yaw)
    {
        bool high = world.Code is "h_dogfight" or "p_at_sea";
        return JsonSerializer.SerializeToUtf8Bytes(new {
            version=1,world=world.Record,sky=true,skyMix=tone.Mix,horizon=tone.Horizon,zenith=tone.Zenith,
            clouds=!high,cloudDensity=.29,cloudCover=tone.Cover,cloudHeight=6800,cloudSpeed=.33,
            fog=!high,fogDensity=.32,fogOpacity=tone.Fog,fogNear=2300,fogFar=17300,fogHeight=2700,
            fogColor=tone.Mist,fogNoise=.27,
            moon=tone.Light>0,moonLight=tone.Light,moonYaw=yaw,moonElevation=tone.Elevation,
            moonSize=3.1,moonColor=new[]{1.0,.76,.53},
            water=false,contrast=1.045,saturation=1.06,warmth,exposure
        });
    }

    private static byte[] Create(World w, byte[] original) => w.Code switch
    {
        "v_canal" => original,
        "v_ext" => Outdoors(w,Lagoon,.22,.07,106),
        "o_ext" or "o_quarry" or "o_arena" => Outdoors(w,Desert,.17,.01,-113),
        "h_ext" or "h_dogfight" => Outdoors(w,Meadow,.19,.035,-65),
        "c_ext" or "c_forest" => Outdoors(w,Frost,.06,.025,135),
        "p_ext" or "p_at_sea" => Outdoors(w,Coast,.24,.055,-90),
        "m_ext" => Grade(w,.035,.075,1.04,1.05),
        "p_dive" or "m_underwater" => Grade(w,-.04,.04,1.02,1.06),
        "h_hack" or "p_island_map" or "c_flashback" => Grade(w,.01,0,1.01,1),
        "h_sewer" or "o_cave_a" or "o_cave_b" or "o_cave_murray" => Grade(w,.055,.07,1.025,1.03),
        "v_apt" or "v_gauntlet" or "v_interpol" or "o_bar" or "h_hotel" => Grade(w,.15,.035,1.035,1.055),
        "c_intro" or "c_apt" or "c_hall_a" or "c_hall_b" or "c_tilt_hall" => Grade(w,.075,.025,1.03,1.04),
        "m_vault" or "m_gauntlet" or "m_boss" => Grade(w,.095,.045,1.04,1.06),
        "i_trainer" or "h_hangar_a" or "h_hangar_b" or "h_hangar_c" => Grade(w,.07,.025,1.025,1.025),
        _ => throw new InvalidDataException("Unknown environment level " + w.Code)
    };

    internal static void AddToNewProject(ProjectArchive archive, byte[] original)
    {
        if (Worlds.Length != 38 || Worlds.Where((w,i) => w.Record != i+2).Any() || Store.HasAtmosphere(archive))
            throw new InvalidDataException("Expected a new project and the original 38 playable worlds.");
        foreach (var w in Worlds) SetPair(archive,w,Create(w,original));
    }

    internal static bool Paired(ProjectArchive archive,World world) =>
        archive.Entries.TryGetValue(Store.AtmosphereKey("Europe",world),out var pal) &&
        archive.Entries.TryGetValue(Store.AtmosphereKey("USA",world),out var usa) && pal.AsSpan().SequenceEqual(usa) &&
        Store.IndependentAtmosphere(world.Record, Store.ValidateAtmosphere(world,pal));

    internal static void SetPair(ProjectArchive archive, World world, byte[]? data)
    {
        if (data != null && !Store.IndependentAtmosphere(world.Record,Store.ValidateAtmosphere(world,data)))
            throw new InvalidDataException("This water selection belongs to a single game edition.");
        foreach (var region in new[] {"Europe","USA"})
        {
            var key = Store.AtmosphereKey(region,world);
            if (data == null) archive.Entries.Remove(key);
            else archive.Entries[key] = data.ToArray();
        }
    }
}
