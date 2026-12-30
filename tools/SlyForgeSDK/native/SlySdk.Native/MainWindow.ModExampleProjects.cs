using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private ModExampleSetting ExampleSetting(string key)
    {
        const string control = "src/object_control.cpp";
        return key switch
        {
            "newGuest" => new(T("Je eerste HUD-bericht", "Your first HUD message"), "src/message.cpp",
                "return sly::hud::message(\"", "Hello from SlyForge", "\");", 0),
            "newUiWorkshopGuest" => new(T("Menutitel", "Menu title"), GuestWorkspace.CppMain,
                "constexpr char Title[] = \"", "Pulse Workshop", "\";", 0, TextLimit: 47),
            "newCameraGuest" => new(T("Extra beeldhoek op snelheid in graden", "Extra field of view at speed in degrees"),
                GuestWorkspace.CppMain, "constexpr float ExtraDegrees = ", "15", ".f;", 30),
            "sdk.rc-car" => new(T("Kantelhoek van de achtervleugel in graden", "Rear wing tilt in degrees"),
                control, "const float target = control * ", "24", ".f;", 90),
            "sdk.dump-truck" => new(T("Kantelhoek van de laadbak in graden", "Tipper bed tilt in degrees"),
                control, "const float target = control * ", "42", ".f;", 90),
            "sdk.ship" => new(T("Zichtbare roeruitslag in graden", "Visual rudder deflection in degrees"),
                control, "const float angle = control * ", "30", ".f;", 90),
            "sdk.ability" or "sdk.biplane" or "sdk.rc-helicopter" => new(
                T("Extra draaisnelheid bij vol vermogen in graden per seconde", "Extra spin at full power in degrees per second"),
                control, "angle += dt * (80.f + ", "720", ".f * control);", 1080),
            _ => throw new ArgumentOutOfRangeException(nameof(key))
        };
    }

    private ModExampleProjectWindow NewExampleProjectDialog(ExampleCard choice)
    {
        var setting = ExampleSetting(choice.Key);
        return new ModExampleProjectWindow(choice, setting, T, Make, () => ConfirmClose() && LeavePlatformMode())
            { Owner = this, FontSize = FontSize };

        ProjectArchive Make(string name, string author, string id, string value)
        {
            if (!GuestLibrary.ValidId(id) || setting.Error(value, T) != null)
                throw new InvalidDataException(T("Controleer de mod-ID en je instelling.", "Check the mod ID and your setting."));
            ProjectArchive p;
            if (ExampleObject(choice.Key) is { } spec)
                p = ObjectSamples.Create(spec, name, author, customId: id);
            else
            {
                p = ProjectArchive.Create(name, author, "");
                p.Manifest["id"] = id;
                GuestWorkspace.Initialize(p, speedCamera: choice.Key == "newCameraGuest", uiWorkshop: choice.Key == "newUiWorkshopGuest");
            }
            setting.Apply(p, value);
            return p;
        }
    }

    private void StartIndependentExample(ExampleCard choice)
    {
        var dialog = NewExampleProjectDialog(choice);
        if (dialog.ShowDialog() != true || dialog.CreatedFile is not { } path) return;
        Open(path);
        if (projectPath == path)
            Log(ShortcutTip("Je eigen bron staat in de projectmap. Bouw met Ctrl+Shift+B naar dist of test met F5.",
                "Your source is in your project folder. Build to dist with Ctrl+Shift+B or playtest with F5."));
    }
}
