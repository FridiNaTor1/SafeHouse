using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace SlySdk.Native;

public partial class GuestDependenciesWindow
{
    internal Dictionary<string, CheckBox> CommandOptions { get; } = new(StringComparer.Ordinal);
    private readonly List<(Border Card, UniformGrid Options)> commandGroups = [];
    private readonly HashSet<CheckBox> automaticReads = [];
    private bool adjustingPermissions;

    private void InitializeCommandOptions()
    {
        CommandPlaceholder.Text = T("Zoek op naam of code", "Search by name or code");
        AutomationProperties.SetName(CommandSearch, CommandPlaceholder.Text);
        CommandSearch.ToolTip = CommandPlaceholder.Text + " · Ctrl+F";
        ClearCommands.Content = T("Wissen", "Clear");
        ClearCommands.ToolTip = T("Wis alle filters", "Clear all filters") + " · Esc";
        SelectedOnly.Content = T("Alleen gekozen", "Selected only");
        CommandHint.Text = T("Voor deze functies moet de speler het pakket in de modbibliotheek activeren.",
            "The player must enable the package in the mod library to use these functions.");
        var behavior = manifest["runtime"]?["behavior"]?.GetValue<string>();
        bool Supported(string key) => key switch
        {
            "equipment.write" => behavior == "ability" && GuestLibrary.SupportsPanel(manifest),
            "vehicle.read" or "vehicle.write" => GuestLibrary.SupportsMenu(manifest),
            "entity.write" or "physics.write" or "player.write" => behavior == null,
            _ => true
        };

        Section(T("Speler en besturing", "Player and controls"), "WorldIcon",
            ("equipment.write", T("Eigen gadget in de inventaris beheren", "Manage this gadget in the inventory")),
            ("vehicle.read", T("Eigen voertuig uitlezen", "Read this mod’s vehicle")),
            ("vehicle.write", T("Eigen voertuig plaatsen en besturen", "Place and control this mod’s vehicle")),
            ("input.read", T("Knoppen en acties uitlezen", "Read buttons and actions")),
            ("events.subscribe", T("Spelgebeurtenissen ontvangen", "Receive game events")),
            ("player.write", T("Speler teleporteren", "Teleport the player")),
            ("entity.write", T("Personage en modobjecten verplaatsen", "Move the player and mod objects")));
        Section(T("Wereld en beweging", "World and movement"), "WorldIcon",
            ("physics.read", T("Botsingen en afstanden meten", "Check collisions and distances")),
            ("navigation.read", T("Routes zoeken", "Find routes")),
            ("physics.write", T("Impulsen en botsingsvlakken instellen", "Apply impulses and set collision surfaces")),
            ("level.write", T("Levels en overgangen beheren", "Manage levels and transitions")),
            ("terrain.write", T("Terreinhoogtes en oppervlakken wijzigen", "Edit terrain heights and surfaces")));
        Section(T("Bestanden en modellen", "Assets and models"), "MeshIcon",
            ("assets.read", T("Modbestanden opzoeken", "Look up mod assets")),
            ("assets.write", T("Modbestanden laden en vrijgeven", "Load and release mod assets")),
            ("animation.read", T("Animaties en gewrichten uitlezen", "Read animations and joint poses")),
            ("animation.write", T("Skeletten koppelen en animeren", "Bind and animate skeletons")),
            ("mesh.write", T("Modellen koppelen en onderdelen bewegen", "Attach models and move their parts")));
        Section(T("Beeld en effecten", "Graphics and effects"), "ViewportIcon",
            ("render.read", T("Beschikbare beeldfuncties opvragen", "Check graphics capabilities")),
            ("render.write", T("Licht, water en omgeving aanpassen", "Adjust lights, water and scenery")),
            ("render.material.read", T("Materialen uitlezen", "Read material properties")),
            ("render.material.write", T("Materialen en texturen wijzigen", "Edit materials and textures")),
            ("effects.write", T("Visuele effecten plaatsen", "Place visual effects")));
        Section(T("Spelverloop", "Gameplay"), "WorldIcon",
            ("interaction.write", T("Interactieknoppen tonen", "Show interaction prompts")),
            ("gameplay.write", T("Schade aan modobjecten toebrengen", "Damage mod objects")),
            ("ai.write", T("Modobjecten aansturen", "Direct mod objects")),
            ("mission.write", T("Missies en taken beheren", "Manage missions and tasks")));
        Section(T("Verhaal en geluid", "Story and sound"), "FrameIcon",
            ("cinematic.write", T("Scènes en tijdlijnen afspelen", "Play cutscenes and timelines")),
            ("dialogue.write", T("Dialogen en keuzes tonen", "Show dialogue and choices")),
            ("audio.write", T("Geluid afspelen en volume regelen", "Play audio and adjust volume")),
            ("localization.read", T("Taal en vertalingen opzoeken", "Read language and translations")));
        Section(T("Voortgang", "Progress"), "CodeIcon",
            ("save.read", T("Voortgang van deze mod lezen", "Read this mod’s progress")),
            ("save.write", T("Voortgang van deze mod opslaan of wissen", "Save or clear this mod’s progress")));

        // A newer kit may supply a permission before the editor has a localized caption.
        Section(T("Overige rechten", "Other permissions"), "CodeIcon",
            GuestLibrary.CommandPermissions.Except(CommandOptions.Keys).Select(key => (key, key)).ToArray());
        CommandSearch.TextChanged += (_, _) => FilterCommands(resetScroll: true);
        SelectedOnly.Checked += (_, _) => FilterCommands(resetScroll: true);
        SelectedOnly.Unchecked += (_, _) => FilterCommands(resetScroll: true);
        ClearCommands.Click += (_, _) => ResetCommandFilter();
        FilterCommands();

        void Section(string title, string icon, params (string Key, string Label)[] items)
        {
            var available = items.Where(item => GuestLibrary.CommandPermissions.Contains(item.Key) && Supported(item.Key)).ToArray();
            if (available.Length == 0) return;
            var section = Group(title, icon, CommandGroups);
            var grid = new UniformGrid { Columns = 2 };
            section.Children.Add(grid);
            commandGroups.Add(((Border)section.Parent, grid));
            foreach (var (key, label) in available)
            {
                string hint = key switch
                {
                    "assets.write" => T("Vraagt ook assets.read aan.", "Also requests assets.read."),
                    "entity.write" or "player.write" or "physics.write" =>
                        T("Vraagt ook player.read en entity.read aan.", "Also requests player.read and entity.read."),
                    _ => ""
                };
                var box = new CheckBox { Tag = key };
                SetupOption(box, key, label, hint, alwaysShowCode: true);
                AutomationProperties.SetAutomationId(box, key);
                grid.Children.Add(box);
                CommandOptions.Add(key, box);
            }
        }
    }

    private void ResetCommandFilter()
    {
        SelectedOnly.IsChecked = false;
        CommandSearch.Clear();
        if (ShowActivated) CommandSearch.Focus();
    }

    private void FilterCommands(bool resetScroll = false)
    {
        var words = CommandSearch.Text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        var selected = SelectedOnly.IsChecked == true;
        int count = CommandOptions.Values.Count(box => box.IsChecked == true);
        CommandCount.Text = count == 0 ? "" : $"  {count}";
        CommandPlaceholder.Visibility = CommandSearch.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        ClearCommands.IsEnabled = selected || CommandSearch.Text.Length > 0;
        bool any = false;
        foreach (var (card, options) in commandGroups)
        {
            bool visible = false;
            foreach (CheckBox box in options.Children)
            {
                var text = $"{AutomationProperties.GetName(card)} {AutomationProperties.GetName(box)} {box.Tag}";
                bool match = (!selected || box.IsChecked == true)
                    && words.All(word => text.Contains(word, StringComparison.OrdinalIgnoreCase));
                box.Visibility = match ? Visibility.Visible : Visibility.Collapsed;
                visible |= match;
            }
            card.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
            any |= visible;
        }
        NoCommands.Visibility = any ? Visibility.Collapsed : Visibility.Visible;
        NoCommands.Text = selected && count == 0 ? T("Geen API-rechten gekozen.", "No API permissions selected.")
            : T("Geen rechten gevonden. Wis de filters om alles te zien.", "No permissions found. Clear the filters to see all.");
        if (resetScroll) CommandScroll.ScrollToTop();
    }

    private IEnumerable<string> SelectedCommands() => GuestLibrary.CommandPermissions
        .Where(key => CommandOptions.TryGetValue(key, out var box) && box.IsChecked == true);

    private void UpdateCommandRequirements(object sender)
    {
        // Undo only the reads that this dialog added. Existing requests and independent choices stay intact.
        Link([CommandOptions["assets.read"]], "assets.write");
        Link([PlayerRead, EntityRead], "entity.write", "physics.write", "player.write");

        void Link(CheckBox[] reads, params string[] writes)
        {
            var dependents = writes.Where(CommandOptions.ContainsKey).Select(key => CommandOptions[key]).ToArray();
            if (reads.Any(read => sender == read && read.IsChecked != true))
                foreach (var box in dependents) box.IsChecked = false;
            bool needed = dependents.Any(box => box.IsChecked == true);
            foreach (var read in reads)
            {
                if (needed && read.IsChecked != true)
                {
                    automaticReads.Add(read);
                    read.IsChecked = true;
                }
                else if (!needed && automaticReads.Remove(read)) read.IsChecked = false;
            }
        }
    }

    private string CommandExamples(string[] keys)
    {
        var examples = GameApiCatalog.Create(true).Where(entry => entry.Abi == "command.1" && entry.Example.Length > 0).ToArray();
        var text = new StringBuilder(T("// Losse voorbeelden. Gebruik je eigen objecten en ID’s. Zie Game API voor de vereisten.",
            "// Independent examples. Supply your own objects and IDs. See Game API for requirements.")).AppendLine();
        foreach (var key in keys)
        {
            var example = examples.FirstOrDefault(e => e.Permission == key)
                ?? examples.FirstOrDefault(e => e.Permission.Split(',', StringSplitOptions.TrimEntries).Contains(key)
                    && e.Name.StartsWith(key.Split('.')[0] + ".", StringComparison.Ordinal));
            if (example == null) continue;
            text.AppendLine($"// {example.Name} · {example.Permission}");
            var header = Regex.Match(example.Source, @"guest/include/(sly/\w+\.h)");
            if (header.Success) text.AppendLine($"#include <{header.Groups[1].Value}>");
            text.AppendLine(example.Example).AppendLine();
        }
        return text.ToString();
    }
}
