using System.Text.Json;

namespace SlySdk.Native;

// Selection on the host. A slot in this array is an index into lights[].
// A slot does not imply a completed ray, a blocker or any attenuated pixels.
internal sealed record ShaderLampShadows(int[] Slots, bool Geometry, double Strength,
    double SourceRadiusCm, double ContactStrength, string Consumer)
{
    internal const int Limit = 4;
    internal bool Contact => ContactStrength > 0;

    // Live measurements have no digest. A pinned frame must name the mask
    // by its digest. SFCAP2 does not transport that mask or any measured counts.
    internal static ShaderLampShadows? Read(JsonElement report, int submitted, bool capture)
    {
        if (!report.TryGetProperty("lampShadows", out var value)) return null;
        static void Validate(bool ok)
        {
            if (!ok) throw new FormatException("Invalid lamp shadow report.");
        }
        Validate(report.GetProperty("shadowed").ValueKind == JsonValueKind.Null &&
            value.ValueKind == JsonValueKind.Object && value.GetProperty("version").GetInt32() == 1);
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var member in value.EnumerateObject()) Validate(names.Add(member.Name));
        var selected = value.GetProperty("slots");
        Validate(submitted is >= 0 and <= 128 && selected.GetArrayLength() <= Limit);
        int[] slots = selected.EnumerateArray().Select(i => i.GetInt32()).ToArray();
        Validate(slots.All(id => id >= 0 && id < submitted) && slots.Distinct().Count() == slots.Length);
        bool geometry = value.GetProperty("geometry").GetBoolean();
        string? consumer = value.GetProperty("consumer").GetString();
        Validate(consumer == "local" || consumer == "sfIrradiance" && !geometry);
        double strength = value.GetProperty("strength").GetDouble();
        double source = value.GetProperty("sourceRadiusCm").GetDouble();
        double contact = value.GetProperty("contactStrength").GetDouble();
        Validate(strength is > 0 and <= 1 && source is >= 0 and <= 100 && contact is >= 0 and <= 1);
        Validate(report.GetProperty("contact").GetInt32() == (contact > 0 ? slots.Length : 0));
        bool hashed = value.TryGetProperty("sha256", out var digest);
        Validate(!capture || hashed);
        if (hashed) Validate(digest.GetString() is { Length: 64 } hash &&
            hash.AsSpan().IndexOfAnyExcept("0123456789abcdef".AsSpan()) < 0);
        return new(slots, geometry, strength, source, contact, consumer!);
    }

    internal string Selection(bool nl) => nl
        ? $"Kandidaten voor lampschaduw · {Slots.Length}/{Limit}"
        : $"Lamp shadow candidates · {Slots.Length}/{Limit}";

    internal string Route(bool nl)
    {
        if (Slots.Length == 0) return nl ? "Geen lamp geselecteerd." : "No lamp selected.";
        if (Consumer == "sfIrradiance") return nl
            ? "sfIrradiance gebruikt geen geometrieschaduwen."
            : "sfIrradiance skips geometry shadows.";
        return Geometry
            ? nl ? "Geometrie beschikbaar." : "Geometry available."
            : nl ? "Geometrie niet beschikbaar." : "Geometry unavailable.";
    }

    internal string Fallback(bool nl)
    {
        if (!Contact) return nl ? "Terugval op contactschaduw uit." : "Contact shadow fallback off.";
        if (Slots.Length == 0) return nl ? "Contactschaduw staat aan." : "Contact shadows enabled.";
        if (!Geometry) return nl
            ? "Terugval op contactschaduw mogelijk." : "Contact shadow fallback available.";
        return nl
            ? "Contactschaduw kan overnemen als een straal buiten bereik valt of de test onvolledig blijft."
            : "Contact shadows may take over for an out-of-range or incomplete ray test.";
    }

    internal static string CaptureNote(bool nl) => nl
        ? "De opname bevat geen meting van lampschaduwen."
        : "The capture contains no lamp shadow measurement.";
}
