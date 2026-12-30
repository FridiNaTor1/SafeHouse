using System.Globalization;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// The manifest can contain other SDK settings and hand-formatting. Locate a
// unique numeric value at the exact path and splice just that JSON token.
internal readonly record struct ShaderStrength(int Offset, int Length, double Value)
{
    internal static ShaderStrength? Read(string manifest)
    {
        if (manifest.Length > 16384) return null;
        var bytes = Encoding.UTF8.GetBytes(manifest);
        var reader = new Utf8JsonReader(bytes, new JsonReaderOptions { MaxDepth = 16 });
        try
        {
            if (!reader.Read() || reader.TokenType != JsonTokenType.StartObject) return null;
            ShaderStrength? found = null;
            while (reader.Read())
            {
                if (reader.TokenType != JsonTokenType.PropertyName) continue;
                if (!reader.ValueTextEquals("settings"u8)) { reader.Skip(); continue; }
                if (found != null || !reader.Read() || reader.TokenType != JsonTokenType.StartObject) return null;
                while (reader.Read() && reader.TokenType == JsonTokenType.PropertyName)
                {
                    if (!reader.ValueTextEquals("sf_shader_strength"u8)) { reader.Skip(); continue; }
                    if (found != null || !reader.Read() || reader.TokenType != JsonTokenType.StartObject) return null;
                    while (reader.Read() && reader.TokenType == JsonTokenType.PropertyName)
                    {
                        if (!reader.ValueTextEquals("default"u8)) { reader.Skip(); continue; }
                        if (found != null || !reader.Read() || reader.TokenType != JsonTokenType.Number ||
                            !reader.TryGetDouble(out var value) || !double.IsFinite(value) || value is < 0 or > 1)
                            return null;
                        found = new(Encoding.UTF8.GetCharCount(bytes, 0, (int)reader.TokenStartIndex), reader.ValueSpan.Length, value);
                    }
                    if (found == null) return null;
                }
                if (found == null) return null;
            }
            return found;
        }
        catch (JsonException) { return null; }
    }

    internal string Set(string manifest, double value)
    {
        if (!double.IsFinite(value) || value is < 0 or > 1 ||
            Math.Abs(value * 20 - Math.Round(value * 20)) > 1e-6) throw new ArgumentOutOfRangeException(nameof(value));
        return Math.Abs(Value - value) < 1e-8 ? manifest :
            manifest.Remove(Offset, Length).Insert(Offset, value.ToString("0.##", CultureInfo.InvariantCulture));
    }
}
