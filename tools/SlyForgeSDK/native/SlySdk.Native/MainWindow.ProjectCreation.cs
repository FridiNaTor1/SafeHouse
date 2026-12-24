using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ModKind(string Id, string Label, string Description, string Workspace);

    private ModKind[] ModKinds() =>
    [
        new("custom", T("Custom · leeg project", "Custom · blank project"),
            T("Begin met een lege scène. Voeg eigen assets of bronbestanden toe wanneer je ze nodig hebt.",
                "Start with an empty scene. Add your assets or source files as you need them."), "overview"),
        new("world", T("Wereldmod", "World mod"),
            T("Open de originele werelden om objecten, meshes en Splice-bronnen aan te passen.",
                "Open the original worlds to edit objects, meshes and Splice source."), "worlds"),
        new("textures", "Texturepack",
            T("Kies textures uit de gekoppelde Sly 3-installatie en bouw je eigen vervangingen.",
                "Choose textures from the linked Sly 3 installation and build your replacements."), "textures"),
        new("lua", T("Lua-gamehook · Venice Watch", "Lua game hook · Venice Watch"),
            T("Begin met een speelbare Lua-wereldhook. In Venetië toont die een eigen bericht in de game.",
                "Start from a playable Lua world hook. It displays your message in Venice."), "scripts"),
        new("characters", T("Personage en animatie", "Character and animation"),
            T("Open de personagebibliotheek. Bewerk je rig, materialen en positiesleutels in het project.",
                "Open the character library. Edit rig positions, materials and translation keys in the project."), "characters"),
        new("missions", T("Missie en Splice", "Mission and Splice"),
            T("Open de originele wereldgroepen. Selecteer een Splice-script om bestaande spelcode aan te passen.",
                "Open the original world groups. Choose a Splice script to edit existing game logic."), "worlds"),
        new("gadgets", T("Gadget · bronproject", "Gadget · source project"),
            T("Leg je gadget vast in JSON. Activering in de game vereist een native gadgetkoppeling.",
                "Describe your gadget in JSON. In-game activation requires a native gadget adapter."), "scripts")
    ];

    private ComboBox ModKindPicker(string? current = null)
    {
        var choices = ModKinds().ToList();
        if (!string.IsNullOrWhiteSpace(current) && choices.All(kind => kind.Id != current))
            choices.Add(new ModKind(current, current, "", "overview"));
        var picker = new ComboBox
        {
            ItemsSource = choices, DisplayMemberPath = nameof(ModKind.Label),
            SelectedItem = choices.FirstOrDefault(kind => kind.Id == current) ?? choices[0],
            Margin = new Thickness(0, 3, 0, 6)
        };
        AutomationProperties.SetName(picker, T("Modtype", "Mod type"));
        return picker;
    }

    private void NewProject()
    {
        if (!ConfirmClose()) return;
        var panel = new StackPanel { Margin = new Thickness(18) };
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = T("Nieuw modproject", "New mod project"), Width = 448,
            Content = panel, SizeToContent = SizeToContent.Height, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = (Brush)FindResource("Panel"),
            Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize
        };
        var name = Field(T("Naam", "Name"), T("Mijn mod", "My mod"));
        var author = Field(T("Auteur", "Author"), Environment.UserName);
        panel.Children.Add(new TextBlock { Text = T("Modtype", "Mod type") });
        var template = ModKindPicker();
        panel.Children.Add(template);
        var hint = new TextBlock
        {
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            Margin = new Thickness(0, 0, 0, 12)
        };
        panel.Children.Add(hint);
        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var create = new Button { Content = T("Project maken", "Create project"), IsDefault = true, Style = (Style)FindResource("Primary") };
        actions.Children.Add(cancel);
        actions.Children.Add(create);
        panel.Children.Add(actions);
        template.SelectionChanged += (_, _) => Describe();
        name.TextChanged += (_, _) => Describe();
        author.TextChanged += (_, _) => Describe();
        create.Click += (_, _) => dialog.DialogResult = true;
        dialog.Loaded += (_, _) => { name.Focus(); name.SelectAll(); };
        Describe();
        if (dialog.ShowDialog() != true || template.SelectedItem is not ModKind kind) return;

        CreateModProject(name.Text.Trim(), author.Text.Trim(), kind);
        Save(false);

        TextBox Field(string label, string value)
        {
            panel.Children.Add(new TextBlock { Text = label });
            var input = new TextBox { Text = value, MaxLength = 80, Margin = new Thickness(0, 3, 0, 9) };
            AutomationProperties.SetName(input, label);
            panel.Children.Add(input);
            return input;
        }

        void Describe()
        {
            hint.Text = (template.SelectedItem as ModKind)?.Description;
            create.IsEnabled = !string.IsNullOrWhiteSpace(name.Text) && !string.IsNullOrWhiteSpace(author.Text);
        }
    }

    private void CreateModProject(string name, string author, ModKind kind)
    {
        StartProject(name, author, demo: false, includeSourceExamples: false);
        project!.Manifest["category"] = kind.Id;
        if (kind.Id == "lua") OpenLuaModStarter();
        else if (kind.Id == "gadgets")
        {
            var source = JsonSerializer.Serialize(new
            {
                id = project.Manifest["id"]!.GetValue<string>(),
                displayName = name,
                description = "",
                baseAbility = (string?)null
            }, new JsonSerializerOptions { WriteIndented = true });
            AddProjectSource("Gadget", ".json", source);
        }
        else Run(kind.Workspace);
    }
}
