using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace SlySdk.Native;

public partial class MainWindow
{
    // A profile edits a small part of an existing screen pipeline. No profile ID is
    // stored. Reopen, manual edits and undo all derive the label from the real values.
    private static readonly (string Key, double? Fast, double Balanced, double Quality)[] StudioProfileFields =
    [
        ("contact",        0,    0.78, 0.84),
        ("materialShadow", 0,    0.64, 0.72),
        ("airLamp",        0,    0.71, 0.71),
        ("airShafts",      0.25, 0.47, 0.47),
        ("waterCaustics",  0,    0.32, 0.38),
        ("aaMode",         1,    2,    3),
        ("aaJitter",       0,    0,    1),
        ("aaWeight",       0.65, 0.65, 0.75),
        ("aaDenoise",      0,    0.65, 0.75),
        // Fast suspends the two passes and retains their authored values.
        ("aoStrength",     null, 0.56, 0.60),
        ("ssrStrength",    null, 0.26, 0.34),
        ("ssrReach",       null, 1250, 1800),
        ("ssrIndirect",    null, 0.08, 0.10)
    ];
    private static readonly string[] StudioProfileIds = ["fast", "balanced", "quality"];
    private static readonly string[] StudioProfilePasses = ["look", "material", "lights", "water", "atmosphere", "resolve"];
    private Button? studioProfileButton;

    private string StudioProfileName(string id) => id switch
    {
        "fast" => T("Snel", "Fast"),
        "balanced" => T("Gebalanceerd", "Balanced"),
        "quality" => T("Kwaliteit", "Quality"),
        _ => T("Aangepast", "Custom")
    };

    private string StudioProfileHelp(string id) => id switch
    {
        "fast" => T("Schakelt omgevingsschaduw en schermreflecties uit. Vereenvoudigt randen, licht en water.",
                    "Disables ambient occlusion and screen reflections. Simplifies edges, lighting and water."),
        "balanced" => T("Herstelt de standaardafstelling van Studio Look v2 voor schaduw, reflecties, lichtstralen, water en randen.",
                        "Restores Studio Look v2 defaults for shadows, reflections, shafts, water and edges."),
        _ => T("Meer detail in schaduw, water en reflecties. Voor TAA moeten MSAA en FSR uitstaan in SafeHouse.",
               "More detail in shadows, water and reflections. TAA requires MSAA and FSR to be off in SafeHouse.")
    };

    private static bool SupportsStudioProfiles(JsonObject pipe, string[] passes) =>
        pipe["technique"]?.GetValue<string>() == "screen" &&
        StudioProfilePasses.All(id => passes.Contains(id));

    private static bool StudioFastBlocked(JsonObject pipe) =>
        BufferPass(pipe["debug"]?.GetValue<string>() ?? "final") is "occlusion" or "reflection";

    private static IEnumerable<(string Key, double Value)> StudioProfileValues(string id)
    {
        foreach (var field in StudioProfileFields)
        {
            double? value = id switch
            {
                "fast" => field.Fast, "balanced" => field.Balanced, "quality" => field.Quality,
                _ => throw new ArgumentOutOfRangeException(nameof(id))
            };
            if (value is double number) yield return (field.Key, number);
        }
    }

    private static string CurrentStudioProfile(string[] passes, Dictionary<string, double> values)
    {
        foreach (string id in StudioProfileIds)
        {
            bool enabled = id != "fast";
            if (passes.Contains("occlusion") != enabled || passes.Contains("reflection") != enabled) continue;
            if (StudioProfileValues(id).All(pair => values.TryGetValue(pair.Key, out double value) &&
                Math.Abs(value - pair.Value) < 1e-8)) return id;
        }
        return "custom";
    }

    private static void SetStudioProfile(JsonObject pipe, string id)
    {
        var passes = PassIds(pipe);
        if (!StudioProfileIds.Contains(id) || !SupportsStudioProfiles(pipe, passes) ||
            id == "fast" && StudioFastBlocked(pipe)) throw new InvalidOperationException("Studio Look v2");
        var order = passes.ToList();
        if (id == "fast")
            order.RemoveAll(pass => pass is "occlusion" or "reflection");
        else
        {
            // Anchor either missing pass to its sibling. Never reorder existing passes.
            if (!order.Contains("occlusion"))
                order.Insert(order.Contains("reflection") ? order.IndexOf("reflection") :
                    order.IndexOf("lights") + 1, "occlusion");
            if (!order.Contains("reflection"))
                order.Insert(order.IndexOf("occlusion") + 1, "reflection");
        }
        var result = new JsonArray();
        foreach (string pass in order) result.Add(pass);
        pipe["passes"] = result;
        var settings = pipe["params"]!.AsObject();
        foreach (var (key, value) in StudioProfileValues(id)) settings[key] = value;
    }

    private void ApplyStudioProfile(ProjectArchive expected, string id)
    {
        if (project != expected || shaderSync || !ShaderEditing || !HasPipeline(project) ||
            playtestRunning || guestCancellation != null || shaderCheck != null || shaderHistory == null) return;
        var pipe = GuestShaderPipeline.Parse(expected.ReadText(GuestShaders.Pipeline));
        var passes = PassIds(pipe);
        if (!SupportsStudioProfiles(pipe, passes) || id == "fast" && StudioFastBlocked(pipe) ||
            CurrentStudioProfile(passes, GuestShaderPipeline.Values(pipe)) == id) return;
        SetStudioProfile(pipe, id);
        string text = GuestShaderPipeline.Encode(pipe);
        if (expected.Entries[GuestShaders.Pipeline].AsSpan().StartsWith(System.Text.Encoding.UTF8.Preamble))
            text = "\uFEFF" + text;
        var candidate = expected.Snapshot();
        candidate.SetText(GuestShaders.Pipeline, text);
        _ = GuestShaders.DraftSectionBytes(candidate);
        // The regular editor owns dirty state, grouped undo, previews and persistence.
        ChangeShader((GuestShaders.Pipeline, text));
    }

    private void OpenStudioProfiles(object sender, RoutedEventArgs args)
    {
        if (sender is not Button button || !ShaderEditing || project is not { } p || !HasPipeline(p)) return;
        if (playtestRunning || guestCancellation != null || shaderCheck != null || shaderHistory == null)
        {
            Status.Text = T("Beëindig eerst de test, build of controle.", "Finish the test, build or check first.");
            return;
        }
        Try(() =>
        {
            var pipe = GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline));
            var passes = PassIds(pipe);
            if (!SupportsStudioProfiles(pipe, passes)) return;
            var currentId = CurrentStudioProfile(passes, GuestShaderPipeline.Values(pipe));
            var menu = new ContextMenu { PlacementTarget = button, Placement = PlacementMode.Bottom };
            foreach (string id in StudioProfileIds)
            {
                bool blocked = id == "fast" && StudioFastBlocked(pipe);
                string help = blocked ? T("Kies eerst Eindbeeld in Speluitvoer om Snel te gebruiken.",
                    "Choose Final image under Game output before using Fast.") : StudioProfileHelp(id);
                var item = new MenuItem
                {
                    Header = StudioProfileName(id), Tag = id, IsChecked = currentId == id,
                    IsEnabled = !blocked, ToolTip = new TextBlock { Text = help, TextWrapping = TextWrapping.Wrap, MaxWidth = 315 }
                };
                ToolTipService.SetShowOnDisabled(item, true);
                AutomationProperties.SetAutomationId(item, "ShaderProfile_" + id);
                AutomationProperties.SetHelpText(item, help);
                item.Click += (_, _) => Try(() => ApplyStudioProfile(p, id));
                menu.Items.Add(item);
            }
            menu.Closed += (_, _) => { if (button.ContextMenu == menu) button.ContextMenu = null; };
            button.ContextMenu = menu;
            menu.IsOpen = true;
        });
    }

    private void RefreshStudioProfiles(JsonObject pipe, string[] passes, Dictionary<string, double> values)
    {
        if (!SupportsStudioProfiles(pipe, passes))
        {
            if (studioProfileButton != null) studioProfileButton.Visibility = Visibility.Collapsed;
            return;
        }
        if (studioProfileButton == null)
        {
            studioProfileButton = new Button
            {
                Padding = new Thickness(5, 4, 5, 4), Margin = new Thickness(0, 0, 0, 6),
                HorizontalContentAlignment = HorizontalAlignment.Stretch, MinHeight = 28,
                Content = new TextBlock { TextAlignment = TextAlignment.Center, TextWrapping = TextWrapping.Wrap }
            };
            studioProfileButton.Click += OpenStudioProfiles;
            AutomationProperties.SetAutomationId(studioProfileButton, "ShaderEffectProfile");
        }
        var button = studioProfileButton;
        if (PipelineEditor.Children.IndexOf(button) != 0)
        {
            PipelineEditor.Children.Remove(button);
            PipelineEditor.Children.Insert(0, button);
        }
        button.Visibility = Visibility.Visible;
        var id = CurrentStudioProfile(passes, values);
        string label = T("Profiel", "Profile") + " · " + StudioProfileName(id);
        ((TextBlock)button.Content).Text = label + " ▾";
        string help = T("Pas alleen de effecten van dit project aan. Eigen GLSL en kleuren blijven behouden. Ctrl+Z herstelt de vorige waarden.",
                        "Adjust only this project's effects. Custom GLSL and colours are preserved. Ctrl+Z restores the previous values.");
        button.ToolTip = new TextBlock { Text = help, TextWrapping = TextWrapping.Wrap, MaxWidth = 315 };
        AutomationProperties.SetName(button, label);
        AutomationProperties.SetHelpText(button, help);
    }
}
