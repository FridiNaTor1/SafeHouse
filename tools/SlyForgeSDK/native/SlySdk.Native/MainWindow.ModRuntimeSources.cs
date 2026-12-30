using System.IO;
using System.Text;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string RuntimeReferencePrefix = "reference/";
    private static readonly ModRuntimeSource JetpackRuntimeSource = new("Sly3-Release/gadget.cpp",
        "SlySdk.SafeHouseGadgetRuntime.cpp", "void StartGadget(", "void StartJetpack(");
    private static readonly ModRuntimeSource[] VehicleRuntimeSources =
    [
        new("Sly3-Release/vehicle_host.cpp", "SlySdk.SafeHouseVehicleHost.cpp", "bool StartVehicleSpawning(", LegacyPath: "Sly3-Release/mod_vehicle_spawn.cpp"),
        new("Sly3-Release/mod_vehicle_driver.cpp", "SlySdk.SafeHouseVehicleDriver.cpp", "void ApplySeatContacts("),
        new("Sly3-Release/mod_vehicle_appearance.cpp", "SlySdk.SafeHouseVehicleAppearance.cpp", "void BatchVehicleGeometry(")
    ];
    private readonly Dictionary<string, bool> modRuntimeCompatibility = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, string> modRuntimeReferences = new(StringComparer.Ordinal);

    private sealed record ModRuntimeSource(string RelativePath, string Resource, string RequiredToken, string? LegacyToken = null, string? LegacyPath = null)
    {
        public int FindEntry(string text)
        {
            var index = text.IndexOf(RequiredToken, StringComparison.Ordinal);
            return index < 0 && LegacyToken is not null ? text.IndexOf(LegacyToken, StringComparison.Ordinal) : index;
        }

        // Platform Developer can still browse older Alpha checkouts.
        public ModRuntimeSource ForCheckout(string root) =>
            LegacyPath is { } legacy && !File.Exists(Path.Combine(root, RelativePath)) &&
            File.Exists(Path.Combine(root, legacy)) ? this with { RelativePath = legacy } : this;

        public string CheckoutKey => NativeCheckoutPrefix + RelativePath;
        public string ReferenceKey => RuntimeReferencePrefix + RelativePath;
    }

    private IEnumerable<ModRuntimeSource> ModRuntimeSources()
    {
        if (!platformDeveloperMode) yield break;
        if (IsJetpackProject) yield return JetpackRuntimeSource;
        if (HasVehicleAddon)
            foreach (var source in VehicleRuntimeSources)
                yield return settings.NativeSourceDirectory is { } root ? source.ForCheckout(root) : source;
    }

    private static bool IsRuntimeReference(string? path) =>
        path?.StartsWith(RuntimeReferencePrefix, StringComparison.Ordinal) == true;

    private ModRuntimeSource? ModRuntimeSourceFor(string? key) => ModRuntimeSources()
        .FirstOrDefault(source => key == source.CheckoutKey || key == source.ReferenceKey);

    private static bool IsCompatibleModRuntimeSource(string root, ModRuntimeSource source)
    {
        try
        {
            var file = Path.Combine(root, source.ForCheckout(root).RelativePath);
            return File.Exists(file) && File.ReadLines(file, NativeEncoding)
                .Any(line => source.FindEntry(line) >= 0);
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or DecoderFallbackException)
        {
            return false;
        }
    }

    private string RuntimeSourceKey(ModRuntimeSource source)
    {
        if (checkoutDocuments.ContainsKey(source.CheckoutKey)) return source.CheckoutKey;
        if (settings.NativeSourceDirectory is not { } root || ResolveCheckoutSource(source.CheckoutKey) is not { } file)
            return source.ReferenceKey;
        if (!modRuntimeCompatibility.TryGetValue(file, out var compatible))
        {
            compatible = IsCompatibleModRuntimeSource(root, source);
            modRuntimeCompatibility.Add(file, compatible);
        }
        return compatible ? source.CheckoutKey : source.ReferenceKey;
    }

    private string ResolveModRuntimeKey(string file) =>
        ModRuntimeSourceFor(file) is { } source ? RuntimeSourceKey(source) : file;

    private string ReadRuntimeReference(string path)
    {
        if (!platformDeveloperMode) throw new InvalidOperationException();
        if (modRuntimeReferences.TryGetValue(path, out var text)) return text;
        var source = ModRuntimeSourceFor(path) ?? throw new FileNotFoundException(path);
        using var stream = typeof(MainWindow).Assembly.GetManifestResourceStream(source.Resource)
            ?? throw new FileNotFoundException(T("De gebundelde C++-referentie ontbreekt.", "The bundled C++ reference is missing."), path);
        using var reader = new StreamReader(stream, NativeEncoding);
        text = reader.ReadToEnd();
        modRuntimeReferences.Add(path, text);
        return text;
    }

    private string ScriptFileOrigin(string path) => SdkHeaders.Is(path) || IsRuntimeReference(path)
        ? T("SDK · alleen-lezen", "SDK · read-only")
        : IsCheckoutSource(path) ? T("SafeHouse · bewerkbaar", "SafeHouse · editable")
        : path.Contains('/') ? path[..path.LastIndexOf('/')] : "Project";
}
