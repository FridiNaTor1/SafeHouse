using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

internal static partial class GuestAtmosphere
{
    internal const int AtmosphereLimit = 16 * 1024;
    internal static byte[] Check(byte[] bytes, int record, string code)
    {
        // Keep the ranges in sync with mod_atmosphere_io.h. Invalid settings
        // must not replace the last usable project or silently disappear on F5.
        static bool Scalar(JsonElement value, double min, double max) => value.ValueKind == JsonValueKind.Number &&
            value.TryGetDouble(out var number) && number >= min && number <= max;
        static bool Vector(JsonElement value, int count, double min, double max) => value.ValueKind == JsonValueKind.Array &&
            value.GetArrayLength() == count && value.EnumerateArray().All(v => Scalar(v, min, max));
        static bool WaterAreas(JsonElement value)
        {
            if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() > 64 * 5 || value.GetArrayLength() % 5 != 0)
                return false;
            int index = 0;
            foreach (var item in value.EnumerateArray())
                if (!(index++ % 5 < 3 ? Scalar(item, -500000, 500000) : Scalar(item, 25, 100000))) return false;
            return true;
        }
        bool Valid(JsonProperty field) => field.Name switch
        {
            "version" or "world" or "waterOid" or "waterGroup" =>
                field.Value.ValueKind == JsonValueKind.Number && field.Value.TryGetInt32(out var id)
                && id >= (field.Name == "waterGroup" ? -1 : 0),
            "sky" or "clouds" or "moon" or "fog" or "water" =>
                field.Value.ValueKind is JsonValueKind.True or JsonValueKind.False,
            "horizon" or "zenith" or "moonColor" or "fogColor" or "waterColor" => Vector(field.Value, 3, 0, 1),
            "waterCenter" => Vector(field.Value, 3, -500000, 500000),
            "waterHalfSize" => Vector(field.Value, 2, 25, 100000),
            "waterAreas" => WaterAreas(field.Value),
            "waterFlow" => Vector(field.Value, 2, -5000, 5000),
            "skyMix" or "cloudCover" or "cloudDensity" or "fogOpacity" or "fogNoise" or
            "waterOpacity" or "foam" or "waterReflection" => Scalar(field.Value, 0, 1),
            "cloudSpeed" => Scalar(field.Value, -8, 8),
            "cloudHeight" => Scalar(field.Value, 500, 100000),
            "moonYaw" => Scalar(field.Value, -180, 180),
            "moonElevation" => Scalar(field.Value, -5, 90),
            "moonSize" => Scalar(field.Value, .25, 20),
            "moonLight" or "fogDensity" => Scalar(field.Value, 0, 2),
            "exposure" or "warmth" => Scalar(field.Value, -1, 1),
            "contrast" => Scalar(field.Value, .5, 1.5),
            "saturation" => Scalar(field.Value, 0, 2),
            "fogNear" => Scalar(field.Value, 0, 99000),
            "fogFar" => Scalar(field.Value, 1, 150000),
            "fogBase" => Scalar(field.Value, -500000, 500000),
            "fogHeight" => Scalar(field.Value, 10, 100000),
            "waveHeight" => Scalar(field.Value, 0, 250),
            "waveLength" => Scalar(field.Value, 30, 5000),
            "waveSpeed" => Scalar(field.Value, -5, 5),
            _ => false
        };

        if (bytes.Length is 0 or > AtmosphereLimit || bytes.Contains((byte)'\\'))
            throw new InvalidDataException($"Invalid atmosphere size or world for {code}.");
        try
        {
            using var json = JsonDocument.Parse(bytes, new JsonDocumentOptions { MaxDepth = 2 });
            var root = json.RootElement;
            var names = new HashSet<string>(StringComparer.Ordinal);
            if (root.ValueKind != JsonValueKind.Object || root.EnumerateObject().Any(f => !names.Add(f.Name) || !Valid(f)) ||
                !root.TryGetProperty("version", out var version) || version.GetInt32() != 1 ||
                !root.TryGetProperty("world", out var expected) || expected.GetInt32() != record)
                throw new InvalidDataException($"Invalid atmosphere settings or world record for {code}.");
            var near = root.TryGetProperty("fogNear", out var n) ? n.GetSingle() : 300f;
            var far = root.TryGetProperty("fogFar", out var f) ? f.GetSingle() : 16000f;
            if (far <= near) throw new InvalidDataException($"Invalid fog distance for {code}.");
            return bytes;
        }
        catch (JsonException ex) { throw new InvalidDataException($"Invalid atmosphere JSON for {code}.", ex); }
    }
}
