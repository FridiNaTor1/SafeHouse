using System.Text.Json;
using Gadget = SlySdk.Native.SafeHouseGadgetDefinitions.Definition;
using Attachment = SlySdk.Native.SafeHouseGadgetModels.Attachment;
using Translation = SlySdk.Native.SafeHouseGadgetDefinitions.LocalizedText;
using Form = SlySdk.Native.ModValueForm.Layout;
using FormField = SlySdk.Native.ModValueForm.Field;
using Vehicle = SlySdk.Native.SafeHouseVehicleAppearance.VehicleOptions;

namespace SlySdk.Native;

internal static class JsonSchemaAssistance
{
    private const int SourceLimit = 1024 * 1024;
    private const int NestingLimit = 64;
    internal sealed record KeySuggestion(string Name, string InsertText, string Description, int Start, int Length);

    private static readonly Field GadgetName = FieldFor(nameof(Gadget.Name),
        "Text · 1–48 UTF-8 bytes · name displayed in the gadget menu.",
        "Tekst · 1–48 UTF-8-bytes · naam in het gadgetmenu.");
    private static readonly Field GadgetDescription = FieldFor(nameof(Gadget.Description),
        "Text · 1–180 UTF-8 bytes · description displayed in the gadget menu.",
        "Tekst · 1–180 UTF-8-bytes · beschrijving in het gadgetmenu.");
    private static readonly Field[] GadgetFields =
    [
        GadgetName, GadgetDescription,
        FieldFor(nameof(Gadget.Schema), "Required integer · use 1.", "Verplicht geheel getal · gebruik 1."),
        FieldFor(nameof(Gadget.Behavior), "Required text · the supported behavior is jetpack.",
            "Verplichte tekst · het ondersteunde gedrag is jetpack."),
        FieldFor(nameof(Gadget.FuelCapacity), "Number · 1–1000 · maximum fuel.", "Getal · 1–1000 · maximale brandstof."),
        FieldFor(nameof(Gadget.FuelPerSecond), "Number · 0.1–1000 · fuel used per second.",
            "Getal · 0,1–1000 · brandstofverbruik per seconde."),
        FieldFor(nameof(Gadget.FuelRecoveryPerSecond), "Number · 0–1000 · fuel recovered per second.",
            "Getal · 0–1000 · brandstofherstel per seconde."),
        FieldFor(nameof(Gadget.HeatPerSecond), "Number · 0.1–1000 · heat gained per second of thrust.",
            "Getal · 0,1–1000 · hitte per seconde met stuwkracht."),
        FieldFor(nameof(Gadget.HeatRecoveryPerSecond), "Number · 0.1–1000 · heat lost per second during cooldown.",
            "Getal · 0,1–1000 · afkoeling per seconde."),
        FieldFor(nameof(Gadget.LiftAcceleration), "Number · 100–10000 · lift acceleration in native game units.",
            "Getal · 100–10000 · stijgversnelling in speleenheden."),
        FieldFor(nameof(Gadget.MaxRiseSpeed), "Number · 50–3000 · maximum rise speed in native game units.",
            "Getal · 50–3000 · maximale stijgsnelheid in speleenheden."),
        FieldFor(nameof(Gadget.ShowFuelPercent), "Boolean · show the numeric fuel percentage.",
            "Booleaanse waarde · toon het brandstofpercentage."),
        FieldFor(nameof(Gadget.ShowHeatMeter), "Boolean · show the heat meter.",
            "Booleaanse waarde · toon de hittemeter."),
        FieldFor(nameof(Gadget.Localized), "Object · up to 20 language codes such as nl or nl-be. Each entry has name and description.",
            "Object · maximaal 20 taalcodes zoals nl of nl-be. Elke vertaling heeft een naam en beschrijving."),
        FieldFor(nameof(Gadget.StartSound), "Integer · 0–65535 · game sound sample on takeoff.",
            "Geheel getal · 0–65535 · spelsample bij het opstijgen."),
        FieldFor(nameof(Gadget.StopSound), "Integer · 0–65535 · game sound sample when thrust stops.",
            "Geheel getal · 0–65535 · spelsample wanneer de stuwkracht stopt."),
        FieldFor(nameof(Gadget.OverheatSound), "Integer · 0–65535 · game sound sample at overheat.",
            "Geheel getal · 0–65535 · spelsample bij oververhitting."),
        FieldFor(nameof(Gadget.StartSoundFile), "Text · WAV attached to the takeoff slot using the WAV picker.",
            "Tekst · WAV die via de geluidskiezer aan het opstijgen is gekoppeld."),
        FieldFor(nameof(Gadget.StopSoundFile), "Text · WAV attached to the stop slot using the WAV picker.",
            "Tekst · WAV die via de geluidskiezer aan het stoppen is gekoppeld."),
        FieldFor(nameof(Gadget.OverheatSoundFile), "Text · WAV attached to the overheat slot using the WAV picker.",
            "Tekst · WAV die via de geluidskiezer aan oververhitting is gekoppeld."),
        FieldFor(nameof(Gadget.Attachment), "Object · optional static GLB attached to a Sly transform.",
            "Object · optionele statische GLB gekoppeld aan een Sly-transform.")
    ];
    private static readonly Field[] TranslationFields =
    [
        GadgetName with { Name = JsonNamingPolicy.CamelCase.ConvertName(nameof(Translation.Name)) },
        GadgetDescription with { Name = JsonNamingPolicy.CamelCase.ConvertName(nameof(Translation.Description)) }
    ];
    private static readonly Field[] AttachmentFields =
    [
        FieldFor(nameof(Attachment.File), "Text · self-contained static GLB added with the attachment editor.",
            "Tekst · zelfstandige statische GLB uit de hulpstukkeneditor."),
        FieldFor(nameof(Attachment.Joint), "Integer · 0–255 · Sly transform slot.",
            "Geheel getal · 0–255 · Sly-transformslot."),
        FieldFor(nameof(Attachment.Offset), "Array of three numbers · ±3 m.",
            "Lijst met drie getallen · ±3 m."),
        FieldFor(nameof(Attachment.Rotation), "Array of three numbers · ±360°.",
            "Lijst met drie getallen · ±360°."),
        FieldFor(nameof(Attachment.Scale), "Number · 0.05–4 · scale multiplier.",
            "Getal · 0,05–4 · schaalfactor.")
    ];
    private static readonly Field[] FormFields =
    [
        FieldFor(nameof(Form.Version), "Required integer · use 1.", "Verplicht geheel getal · gebruik 1."),
        FieldFor(nameof(Form.Target), "Required project-relative path of the JSON file that this form edits.",
            "Verplicht projectpad van het JSON-bestand dat dit formulier bewerkt."),
        FieldFor(nameof(Form.Title), "Required text · title displayed above the fields.",
            "Verplichte tekst · titel bovenaan het formulier."),
        FieldFor(nameof(Form.TitleNl), "Text · title for the Dutch SDK interface.",
            "Tekst · titel voor de Nederlandstalige SDK."),
        FieldFor(nameof(Form.Fields), "Required array · at most 80 field definitions.",
            "Verplichte lijst · maximaal 80 velddefinities.")
    ];
    private static readonly Field[] FieldProperties =
    [
        FieldFor(nameof(FormField.Path), "Required JSON pointer · for example /fuelCapacity or /hud/opacity.",
            "Verplicht JSON-pad · bijvoorbeeld /fuelCapacity of /hud/opacity."),
        FieldFor(nameof(FormField.Label), "Required text · visible field name.", "Verplichte tekst · zichtbare veldnaam."),
        FieldFor(nameof(FormField.LabelNl), "Text · field name in the Dutch SDK interface.",
            "Tekst · veldnaam in de Nederlandstalige SDK."),
        FieldFor(nameof(FormField.Section), "Text · section that groups fields.", "Tekst · sectie waarin velden worden gegroepeerd."),
        FieldFor(nameof(FormField.SectionNl), "Text · Dutch section name.",
            "Tekst · Nederlandstalige sectienaam."),
        FieldFor(nameof(FormField.Help), "Text · help displayed for this field.", "Tekst · uitleg bij dit veld."),
        FieldFor(nameof(FormField.HelpNl), "Text · Dutch help for this field.", "Tekst · Nederlandstalige uitleg bij dit veld."),
        FieldFor(nameof(FormField.Widget), "Text · use slider with numeric min and max.",
            "Tekst · gebruik slider met een numerieke min en max."),
        FieldFor(nameof(FormField.Min), "Number · lowest allowed value.", "Getal · laagste toegelaten waarde."),
        FieldFor(nameof(FormField.Max), "Number · highest allowed value.", "Getal · hoogste toegelaten waarde."),
        FieldFor(nameof(FormField.Step), "Positive number · spacing between slider ticks.",
            "Positief getal · afstand tussen stappen van de schuifregelaar."),
        FieldFor(nameof(FormField.Default), "Text, number or boolean used if the target value is absent.",
            "Tekst, getal of booleaanse waarde als de doelwaarde ontbreekt."),
        FieldFor(nameof(FormField.Choices), "Array · 1–40 choices of the same type as the target value.",
            "Lijst · 1–40 keuzes van hetzelfde type als de doelwaarde.")
    ];
    private static readonly Field[] DriveFields =
    [
        FieldFor(nameof(Vehicle.SpeedKmh), "Number · 1–180 km/h forward.", "Getal · 1–180 km/u vooruit."),
        FieldFor(nameof(Vehicle.ReverseKmh), "Number · 1–60 km/h in reverse.", "Getal · 1–60 km/u achteruit."),
        FieldFor(nameof(Vehicle.SteerDegrees), "Number · 1–60° steering limit.", "Getal · 1–60° maximale stuurhoek."),
        FieldFor(nameof(Vehicle.AccelerationMps2), "Number · 0.1–40 m/s² under throttle.", "Getal · 0,1–40 m/s² wanneer je gas geeft."),
        FieldFor(nameof(Vehicle.BrakeMps2), "Number · 0.1–60 m/s² under braking.", "Getal · 0,1–60 m/s² bij het remmen."),
        FieldFor(nameof(Vehicle.RagdollExitKmh), "Number · 0–180 km/h · minimum speed for a fall when the driver leaves the vehicle. Omit or set to 0 to disable.",
            "Getal · 0–180 km/u · minimumsnelheid voor een val zodra de bestuurder loskomt van de auto. Weglaten of 0 schakelt dit uit.")
    ];
    private static readonly Field[] VehicleFields =
    [
        .. DriveFields,
        FieldFor(nameof(Vehicle.WaterBehavior), "Text · stock, sink or sinkWithDriverDeath.", "Tekst · stock, sink of sinkWithDriverDeath."),
        FieldFor(nameof(Vehicle.WaterDepthMetres), "Number · 0.05–5 metres submerged.", "Getal · 0,05–5 meter onder water."),
        FieldFor(nameof(Vehicle.HeadlightsEnabledAtSpawn), "Boolean · turn the headlights on when the car is placed.",
            "Booleaanse waarde · zet de koplampen aan bij het plaatsen."),
        FieldFor(nameof(Vehicle.HeadlightsRangeMetres), "Number · 2–40 metres.", "Getal · 2–40 meter."),
        FieldFor(nameof(Vehicle.BeamIntensity), "Number · 0–2. Use 1 for lens glow and beams, 0 for surface light only.",
            "Getal · 0–2. Kies 1 voor gloed en lichtbundels, 0 voor alleen licht op oppervlakken."),
        FieldFor(nameof(Vehicle.CameraPitchOffsetDegrees), "Number · 0–30° extra downward tilt for a higher follow camera.",
            "Getal · 0–30° extra neerwaartse hoek voor een hogere volgcamera."),
        FieldFor(nameof(Vehicle.CameraDistanceScale), "Number · 0.8–1.7 × native follow distance.",
            "Getal · 0,8–1,7 × originele volgafstand."),
        FieldFor(nameof(Vehicle.MaximumHealth), "Integer · 1–5000 vehicle HP.", "Geheel getal · 1–5000 HP voor de wagen."),
        FieldFor(nameof(Vehicle.ImpactThresholdKmh), "Number · 0–250 km/h minimum closing speed for vehicle damage.",
            "Getal · 0–250 km/u minimale botssnelheid voor voertuigschade."),
        FieldFor(nameof(Vehicle.ImpactDamagePerKmh), "Number · 0–100 HP per km/h above the threshold.",
            "Getal · 0–100 HP per km/u boven de schadedrempel."),
        FieldFor(nameof(Vehicle.HardImpactsOnly), "Boolean · only collisions with fixed obstacles cause crash damage to the vehicle.",
            "Booleaanse waarde · alleen botsingen met vaste obstakels veroorzaken botsingsschade aan de auto."),
        FieldFor(nameof(Vehicle.GuardImpactThresholdKmh), "Number · 0–250 km/h minimum contact speed to push or damage guards.",
            "Getal · 0–250 km/u minimale botssnelheid om bewakers weg te duwen of schade toe te brengen."),
        FieldFor(nameof(Vehicle.PushGuards), "Boolean · push patrol guards away without hurting them, regardless of the guard damage rate.",
            "Booleaanse waarde · duw patrouillerende bewakers weg zonder ze te verwonden, ongeacht de ingestelde schade."),
        FieldFor(nameof(Vehicle.GuardDamagePerKmh), "Number · 0–100 damage per km/h above the guard threshold. Zero disables it.",
            "Getal · 0–100 schade per km/u boven de drempel voor bewakers. Nul schakelt de schade uit.")
    ];

    internal static bool Supports(string path) => RootSchema(path) != Schema.None;

    internal static string DescribeSchema(string path, bool english)
    {
        return RootSchema(path) switch
        {
            Schema.Gadget => string.Join("\n", DescribeFields(GadgetFields)
                .Concat(DescribeFields(TranslationFields, "localized.<language>."))
                .Concat(DescribeFields(AttachmentFields, "attachment."))),
            Schema.Form => string.Join("\n", DescribeFields(FormFields)
                .Concat(DescribeFields(FieldProperties, "fields[]."))),
            Schema.Vehicle => string.Join("\n", DescribeFields(VehicleFields)),
            Schema.VehicleFile => string.Join("\n", DescribeFields(DriveFields, "vehicles[].drive.")),
            _ => ""
        };

        IEnumerable<string> DescribeFields(IEnumerable<Field> fields, string prefix = "") =>
            fields.Select(field => $"{prefix}{field.Name} · {field.Describe(english)}");
    }

    internal static IReadOnlyList<KeySuggestion> Keys(string path, string source, int caretOffset, bool english)
    {
        var target = FindTarget(RootSchema(path), source, caretOffset, hover: false);
        if (target is null) return [];
        var (frame, token, prefix) = target;
        var occupied = frame.Properties.Where(property => property.Start != token.Start)
            .Select(property => property.Name).ToHashSet(StringComparer.Ordinal);
        bool alreadyHasColon = ColonFollows(source, token.End);
        return FieldsFor(frame.Schema)
            .Where(field => field.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) && !occupied.Contains(field.Name))
            .OrderBy(field => field.Name, StringComparer.OrdinalIgnoreCase)
            .Select(field => new KeySuggestion(field.Name, JsonSerializer.Serialize(field.Name) + (alreadyHasColon ? "" : ": "),
                field.Describe(english), token.Start, token.End - token.Start))
            .ToArray();
    }

    internal static string? Hover(string path, string source, int offset, bool english)
    {
        var target = FindTarget(RootSchema(path), source, offset, hover: true);
        if (target is null) return null;
        string? name = ReadProperty(source, target.Token);
        var field = FieldsFor(target.Frame.Schema).FirstOrDefault(candidate => candidate.Name == name);
        return field is null ? null : $"{field.Name}\n{field.Describe(english)}";
    }

    private static Target? FindTarget(Schema schema, string source, int offset, bool hover)
    {
        if (schema == Schema.None || source.Length > SourceLimit || offset < 0 || offset > source.Length) return null;
        var frames = new Stack<Frame>();
        Target? target = null;
        int cursor = 0;
        while (true)
        {
            int previousEnd = cursor;
            Token token = NextToken(source, ref cursor);
            if (hover && token.Start > offset) return null;
            frames.TryPeek(out var frame);
            if (!hover && target is null && frame is { Next: Next.Property } && previousEnd <= offset && offset <= token.Start
                && token.Kind is Kind.CloseObject or Kind.End)
                target = new Target(frame, new Token(Kind.Plain, offset, offset), "");

            if (token.Kind == Kind.End) return target;
            switch (token.Kind)
            {
                case Kind.OpenObject:
                case Kind.OpenArray:
                    if (frames.Count >= NestingLimit) return null;
                    bool isObject = token.Kind == Kind.OpenObject;
                    var child = frame is null ? (isObject ? schema : Schema.None) : ChildSchema(frame, isObject);
                    if (frame is { Next: Next.Value }) frame.Next = Next.Delimiter;
                    frames.Push(new Frame(child, isObject));
                    break;
                case Kind.CloseObject:
                case Kind.CloseArray:
                    if (frame is not null && frame.IsObject == (token.Kind == Kind.CloseObject))
                    {
                        frames.Pop();
                        if (target?.Frame == frame) return target;
                    }
                    break;
                case Kind.Comma:
                    if (frame is not null)
                    {
                        frame.Next = frame.IsObject ? Next.Property : Next.Value;
                        frame.Property = null;
                    }
                    break;
                case Kind.Colon:
                    if (frame is { Next: Next.Colon }) frame.Next = Next.Value;
                    break;
                default:
                    if (frame is { Next: Next.Value }) frame.Next = Next.Delimiter;
                    else if (frame is { Next: Next.Property })
                    {
                        frame.Property = frame.Schema == Schema.None ? null : ReadProperty(source, token);
                        if (frame.Property is { } name && ColonFollows(source, token.End)) frame.Properties.Add((name, token.Start));
                        frame.Next = Next.Colon;
                        if (token.Start > offset || token.End < offset) break;
                        if (hover && offset < token.End && token.Kind == Kind.Quoted && ColonFollows(source, token.End))
                            return new Target(frame, token, "");
                        if (hover || target is not null) break;
                        int start = token.Kind == Kind.Plain ? token.Start : token.Start + 1;
                        int end = token.Kind == Kind.Quoted ? token.End - 1 : token.End;
                        var prefix = source[start..Math.Clamp(offset, start, end)];
                        if (prefix.All(character => char.IsAsciiLetterOrDigit(character) || character == '_'))
                            target = new Target(frame, token, prefix);
                    }
                    break;
            }
        }
    }

    private static Token NextToken(string source, ref int cursor)
    {
        while (cursor < source.Length && char.IsWhiteSpace(source[cursor])) cursor++;
        if (cursor >= source.Length) return new Token(Kind.End, cursor, cursor);
        int start = cursor++;
        char character = source[start];
        if (character == '"')
        {
            while (cursor < source.Length && source[cursor] is not ('\r' or '\n'))
            {
                char next = source[cursor++];
                if (next == '"') return new Token(Kind.Quoted, start, cursor);
                if (next == '\\' && cursor < source.Length) cursor++;
            }
            return new Token(Kind.Unfinished, start, cursor);
        }
        var kind = character switch
        {
            '{' => Kind.OpenObject, '}' => Kind.CloseObject, '[' => Kind.OpenArray, ']' => Kind.CloseArray,
            ':' => Kind.Colon, ',' => Kind.Comma, _ => Kind.Plain
        };
        if (kind == Kind.Plain)
            while (cursor < source.Length && !char.IsWhiteSpace(source[cursor])
                && source[cursor] is not ('{' or '}' or '[' or ']' or ':' or ',' or '"'))
                cursor++;
        return new Token(kind, start, cursor);
    }

    private static string? ReadProperty(string source, Token token)
    {
        if (token.Kind != Kind.Quoted) return null;
        try { return JsonSerializer.Deserialize<string>(source.AsSpan(token.Start, token.End - token.Start)); }
        catch (JsonException) { return null; }
    }

    private static bool ColonFollows(string source, int cursor)
    {
        while (cursor < source.Length && char.IsWhiteSpace(source[cursor])) cursor++;
        return cursor < source.Length && source[cursor] == ':';
    }

    private static Schema RootSchema(string path) => SafeHouseGadgetDefinitions.IsSource(path) ? Schema.Gadget
        : ModValueForm.IsSource(path) ? Schema.Form : path == SafeHouseVehicleAppearance.SettingsPath ? Schema.Vehicle
        : path == "files/vehicles.json" ? Schema.VehicleFile : Schema.None;

    private static Schema ChildSchema(Frame frame, bool isObject) => (frame.Schema, frame.Property, frame.Next, isObject) switch
    {
        (Schema.Gadget, "localized", Next.Value, true) => Schema.Translations,
        (Schema.Gadget, "attachment", Next.Value, true) => Schema.Attachment,
        (Schema.Translations, not null, Next.Value, true) => Schema.Translation,
        (Schema.Form, "fields", Next.Value, false) => Schema.FieldList,
        (Schema.FieldList, null, Next.Value, true) => Schema.FormField,
        (Schema.VehicleFile, "vehicles", Next.Value, false) => Schema.VehicleList,
        (Schema.VehicleList, null, Next.Value, true) => Schema.VehicleRecord,
        (Schema.VehicleRecord, "drive", Next.Value, true) => Schema.Drive,
        _ => Schema.None
    };

    private static IReadOnlyList<Field> FieldsFor(Schema schema) => schema switch
    {
        Schema.Gadget => GadgetFields,
        Schema.Translation => TranslationFields,
        Schema.Attachment => AttachmentFields,
        Schema.Form => FormFields,
        Schema.FormField => FieldProperties,
        Schema.Vehicle => VehicleFields,
        Schema.Drive => DriveFields,
        _ => []
    };

    private static Field FieldFor(string name, string english, string dutch) => new(JsonNamingPolicy.CamelCase.ConvertName(name), english, dutch);

    private enum Schema { None, Gadget, Translations, Translation, Attachment, Form, FieldList, FormField, Vehicle,
        VehicleFile, VehicleList, VehicleRecord, Drive }
    private enum Next { Property, Colon, Value, Delimiter }
    private enum Kind { End, OpenObject, CloseObject, OpenArray, CloseArray, Colon, Comma, Quoted, Unfinished, Plain }
    private readonly record struct Token(Kind Kind, int Start, int End);
    private sealed record Target(Frame Frame, Token Token, string Prefix);
    private sealed record Field(string Name, string English, string Dutch)
    {
        internal string Describe(bool english) => english ? English : Dutch;
    }
    private sealed class Frame(Schema schema, bool isObject)
    {
        internal Schema Schema { get; } = schema;
        internal bool IsObject { get; } = isObject;
        internal Next Next { get; set; } = isObject ? Next.Property : Next.Value;
        internal string? Property { get; set; }
        internal List<(string Name, int Start)> Properties { get; } = [];
    }
}
