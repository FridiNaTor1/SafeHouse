using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string CinematicTitle = "Cinematic v2";
    private const string StudioLookTitle = "Studio Look v2";
    private const string LunaTitle = "Luna Notte v2";
    private const string CinematicMenuId = "ShaderCinematicSample";
    private const string StudioLookMenuId = "ShaderStudioLookSample";
    private const string LunaMenuId = "ShaderLunaSample";
    private static readonly string[] ShaderStarterTitles = QuickStartWindow.ShaderTemplates.Select(t => t.Title).ToArray();
    internal static string ShaderTemplateLabel(string title) => title switch
    {
        "Studio Look" or "Luna Notte" or "Venice Adaptive" => title + " v1",
        "Laguna" or "Venice Weather" => title + " v2",
        _ => title
    };

    private string StarterDescription(string title) => title switch
    {
        StudioLookTitle => T("Maak een bewerkbare kopie met verlichting, water en reflecties. Het profiel begint op Gebalanceerd. Kies in Renderstappen ook Snel of Kwaliteit.",
            "Create an editable copy with lighting, water and reflections. It starts on Balanced. Open Render passes to choose Fast or Quality."),
        LunaTitle => T("Bewaar een bewerkbare kopie met een koele nachtelijke tint, warme lantaarns en instelbare gloed.",
            "Save an editable copy with a cool night palette, warm lanterns and adjustable glow."),
        "Laguna" => T("Bewerk lucht, water en de gekoppelde GLSL-modules.", "Edit the sky, water and linked GLSL modules."),
        "Venice Weather" => T("Reageert op de lucht en neerslag per level. Open lib/weather.glsl.", "Responds to sky and precipitation per level. Open lib/weather.glsl."),
        "Studio Look" or "Luna Notte" or "Venice Adaptive" =>
            T("Maak een bewerkbare v1-kopie en pas de kleur aan in post.frag.", "Create an editable v1 copy and adjust colour in post.frag."),
        _ => T("De stijl werkt op de originele modellen. Kies voor extra 3D-detail een compatibel meshpakket en de grafische kwaliteit Filmisch in SafeHouse.",
            "This look works with the original models. For extra 3D detail, choose a compatible mesh pack and Cinematic graphics quality in SafeHouse.")
    };

    // Resolve only the requested bundled snapshot. A playable package has no editable source.
    private static string? ShaderSample(string title)
    {
        if (!ShaderStarterTitles.Contains(title, StringComparer.Ordinal)) throw new ArgumentOutOfRangeException(nameof(title));
        foreach (var root in new[] { "Samples", Path.Combine("GuestSDK", "samples") })
        {
            string path = Path.Combine(AppContext.BaseDirectory, root, "shader-studio", title + ".slyn");
            if (File.Exists(path)) return path;
        }
        return null;
    }

    private void AddShaderStarters(ContextMenu menu, Func<string?>? chooseFolder)
    {
        if (chooseFolder != null && !IsSmokeTest()) throw new InvalidOperationException();
        foreach (var title in ShaderStarterTitles)
        {
            if (ShaderSample(title) is not { } sample) continue;
            var caption = title == CinematicTitle ? T("Filmisch v2", title) : ShaderTemplateLabel(title);
            var help = StarterDescription(title);
            var action = new MenuItem
            {
                Header = caption + T(" · projectkopie…", " · project copy…"),
                IsEnabled = !playtestRunning && shaderCheck == null && guestCancellation == null,
                ToolTip = new TextBlock { Text = help, TextWrapping = TextWrapping.Wrap, MaxWidth = 340 }
            };
            AutomationProperties.SetAutomationId(action, title switch
            {
                StudioLookTitle => StudioLookMenuId, LunaTitle => LunaMenuId, CinematicTitle => CinematicMenuId,
                _ => "ShaderSample_" + QuickStartWindow.ShaderTemplates.Single(t => t.Title == title).Variant
            });
            AutomationProperties.SetHelpText(action, help);
            action.Click += (_, _) =>
            {
                if (chooseFolder == null) Try(() => OpenShaderStarter(title, sample, null));
                else OpenShaderStarter(title, sample, chooseFolder);
            };
            menu.Items.Add(action);
        }
        if (menu.Items.Count != 0) menu.Items.Add(new Separator());
    }

    private static ProjectArchive ReadShaderSample(string sample)
    {
        var source = ProjectArchive.Load(sample);
        bool v2 = Path.GetFileNameWithoutExtension(sample) is not ("Studio Look" or "Luna Notte" or "Venice Adaptive");
        if (!GuestWorkspace.IsGuest(source) || source.Manifest["id"]?.ToString() != GuestShaders.Id ||
            !source.Entries.ContainsKey(GuestWorkspace.CppMain) || !source.Entries.ContainsKey(GuestWorkspace.Manifest) ||
            !GuestShaders.Stages.All(source.Entries.ContainsKey) || HasPipeline(source) != v2)
            throw new InvalidDataException(Path.GetFileName(sample) + (v2 ? " · Shader Studio v2" : " · Shader Studio v1"));
        _ = GuestShaders.SectionBytes(source);
        return source;
    }

    private string ShaderStarterDestination(string parent, string title)
    {
        if (!ShaderStarterTitles.Contains(title, StringComparer.Ordinal)) throw new ArgumentOutOfRangeException(nameof(title));
        var root = Path.GetFullPath(Path.Combine(parent, title));
        var reserved = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        void Keep(string? folder)
        {
            if (!string.IsNullOrEmpty(folder))
                reserved.Add(Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder)));
        }
        Keep(guestWorkspace?.Root);
        Keep(Path.Combine(AppContext.BaseDirectory, "Samples"));
        Keep(Path.Combine(AppContext.BaseDirectory, "GuestSDK"));
#if !SLY_REVIEW
        Keep(guestModsFolder);
#endif
        var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (!string.IsNullOrWhiteSpace(local))
        {
            Keep(Path.Combine(local, "SafeHouse"));
            Keep(Path.Combine(local, "ProjectCane"));
        }
        foreach (var game in installedGames)
        {
            Keep(game.DataDirectory);
            if (game.SettingsPath != null) Keep(Path.GetDirectoryName(game.SettingsPath));
        }
        for (var dir = new DirectoryInfo(root); dir != null; dir = dir.Parent)
            if (reserved.Contains(Path.TrimEndingDirectorySeparator(dir.FullName)))
                throw new IOException(T("Kies een eigen projectmap buiten het huidige project, de voorbeelden en je spelprofiel.",
                    "Choose a project folder outside your current project, bundled examples and game profile."));
        if (Path.Exists(root))
            throw new IOException(T($"De map ‘{title}’ bestaat al. Kies een andere bovenliggende map.",
                $"The '{title}' folder already exists. Choose a different parent folder."));
        return Path.Combine(root, title + ".slyn");
    }

    private void OpenShaderStarter(string title, string sample, Func<string?>? chooseFolder)
    {
        if (!ShaderEditing || playtestRunning || shaderCheck != null || guestCancellation != null) return;
        var current = project;
        var snapshot = ReadShaderSample(sample);
        string? parent;
        if (chooseFolder != null) parent = chooseFolder();
        else
        {
            var prompt = StarterDescription(title) + "\n\n" + T(
                "De kopie vervangt je huidige ontwerp niet. Studio installeert niets en wijzigt geen spelinstellingen. Verdergaan?",
                "This copy leaves your design intact. Studio installs nothing and keeps your game settings. Continue?");
            if (MessageBox.Show(this, prompt, title, MessageBoxButton.OKCancel,
                    MessageBoxImage.Information, MessageBoxResult.Cancel) != MessageBoxResult.OK) return;
            var picker = new OpenFolderDialog
            {
                Title = T($"Kies waar SlyForge de map ‘{title}’ maakt", $"Choose where to create the ‘{title}’ folder"),
                AddToRecent = false
            };
            PortableProjects.Configure(picker);
            parent = picker.ShowDialog(this) == true ? picker.FolderName : null;
        }
        if (parent == null || current != project || !ShaderEditing || playtestRunning ||
            shaderCheck != null || guestCancellation != null) return;
        string file = ShaderStarterDestination(parent, title);
        if (!ConfirmClose()) return;
        // CreateRecovered assigns a new GUID and publishes only to a fresh directory.
        Open(GuestWorkspace.CreateRecovered(snapshot, file));
        OpenText(GuestShaders.Fragment);
        if (HasPipeline(snapshot))
        {
            PipelinePanel.IsExpanded = true;
            PipelinePanel.BringIntoView();
        }
        shaderView = ShaderView.Preview;
        LayoutShaderView(true);
    }
}
