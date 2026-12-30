namespace SlySdk.Native;

// Only evidence from the linked module. A bare command/service import does
// not identify an operation or target and must never trigger a broad request.
internal sealed record GuestPermissionHints(string[] Codes, string BuildDetails, string RuntimeDetails)
{
    private static readonly (string Name, string Signature, string Code)[] Known = [
        ("sly_world_get_current",    "(i32) -> i32",      "world.read"),
        ("sly_player_get_entity",    "(i32) -> i32",      "player.read"),
        ("sly_entity_get_position",  "(i64, i32) -> i32", "entity.read"),
        ("sly_entity_get_state",     "(i64, i32) -> i32", "entity.read"),
        ("sly_gadget_get_state",     "(i32, i32) -> i32", GuestLibrary.GadgetReadPermission),
        ("sly_camera_get_state",     "(i32) -> i32",      GuestLibrary.CameraReadPermission),
        ("sly_camera_acquire",       "(i32) -> i32",      GuestLibrary.CameraWritePermission),
        ("sly_camera_set_view",      "(i64, i32) -> i32", GuestLibrary.CameraWritePermission),
        ("sly_camera_set_fov",       "(i64, f32) -> i32", GuestLibrary.CameraWritePermission),
        ("sly_camera_release",       "(i64) -> i32",      GuestLibrary.CameraWritePermission),
        ("sly_ui_submit",            "(i32, i32) -> i32", GuestLibrary.UiDrawPermission),
        ("sly_ui_input",             "(i32, i32) -> i32", GuestLibrary.UiInputPermission)
    ];

    internal static GuestPermissionHints? Detect(GuestLibrary.Info info, GuestModuleReport report)
    {
        var missing = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (name, signature, code) in Known)
        {
            if (info.Kind != "hud" && code is not (GuestLibrary.CameraReadPermission or GuestLibrary.CameraWritePermission))
                continue;
            if (!report.Imports.Any(i => i.Module == "sly" && i.Name == name && i.Signature == signature))
                continue;
            if (code == GuestLibrary.UiInputPermission && !info.UiDraw)
                missing.TryAdd(GuestLibrary.UiDrawPermission, name);
            if (!info.Permissions.Contains(code)) missing.TryAdd(code, name);
        }
        if (!info.ProvidesService && report.Exports.Any(item =>
            item is { Name: "sly_mod_service", Kind: "function", Signature: "(i32, i32) -> i32" }))
            missing.TryAdd("services.provide", "sly_mod_service");

        // The validator checks imports. The game checks commands at dispatch,
        // including camera access through commands 50/51.
        var blocking = missing.Keys.Except(["world.read", "player.read", "entity.read"]).ToHashSet();
        if (report.Imports.Any(GuestPermissionCommands.IsCommand))
        {
            foreach (int id in report.ConstantCommands)
            {
                var required = GuestPermissionCommands.Required(id);
                if (!required.All(Supported)) continue;
                foreach (string key in required)
                {
                    if (key == "assets.write") Suggest("assets.read");
                    if (key is "physics.write" or "entity.write" or "player.write")
                    {
                        Suggest("player.read");
                        Suggest("entity.read");
                    }
                    Suggest(key);
                }
                void Suggest(string key)
                {
                    if (!info.Permissions.Contains(key)) missing.TryAdd(key, $"sly_mod_command({id})");
                }
            }
        }
        if (missing.Count == 0) return null;
        string Details(bool runtime) => string.Join("\n", missing
            .Where(item => !blocking.Contains(item.Key) == runtime)
            .Select(item => $"  {item.Value} → {item.Key}"));
        return new(missing.Keys.ToArray(), Details(false), Details(true));

        bool Supported(string key) => key switch
        {
            "equipment.write" => info is { Kind: "jetpack", Abi: "behavior.2" },
            "vehicle.read" or "vehicle.write" => info is { Kind: "coupe", Abi: "behavior.2" },
            "world.read" or "entity.write" or "physics.write" or "player.write" => info.Kind == "hud",
            _ => true
        };
    }

    internal string Message(Func<string, string, string> t)
    {
        var lines = new List<string>();
        if (BuildDetails.Length != 0)
            lines.Add(t("Build gestopt. Deze rechten ontbreken in manifest.json.",
                "Build stopped. These permissions are missing from manifest.json.") + "\n" + BuildDetails);
        if (RuntimeDetails.Length != 0)
            lines.Add(t("Het spel weigert deze aanroepen zonder de vermelde rechten.",
                "The game denies these calls without the listed permissions.") + "\n" + RuntimeDetails);
        lines.Add(t("Ga naar Build → Rechten en mods. Kies ‘Rechten aanvinken’, controleer de selectie en kies ‘Toepassen’.",
            "Open Build → Permissions and mods. Choose ‘Select permissions’, review the selection and click ‘Apply’."));
        return string.Join("\n", lines);
    }
}
