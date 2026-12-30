using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void UpdateScriptStarter()
    {
        ScriptStartTitle.Text = IsJetpackProject ? T("Jetpack-definities", "Jetpack definitions") : T("Begin met een script", "Start with a script");
        ScriptStartHint.Text = IsJetpackProject ? T("Voeg eerst een Jetpack-variant toe. Daarna kun je de instellingen, HUD en vertalingen in JSON bewerken.",
            "Add a Jetpack variant to edit its flight settings, HUD and translations as JSON.")
            : T("Kies een spelactie en laat de SDK de Lua-code schrijven. Je kunt ook een voorbeeld of origineel Splice-script openen.",
            "Choose a game action and let the SDK write its Lua source. You can also open a sample or an original Splice script.");
        ScriptGadgetSettings.Visibility = IsJetpackProject ? Visibility.Visible : Visibility.Collapsed;
        ScriptGadgetSettings.Content = T("Open Jetpack-instellingen…", "Open Jetpack settings…");
        ScriptHudPreset.Visibility = ScriptStarter.Visibility = IsJetpackProject ? Visibility.Collapsed : Visibility.Visible;
        ScriptHudPreset.Content = T("HUD-bericht maken…", "Create HUD message…");
        ScriptHudPreset.ToolTip = T("Toon een bericht op het spelscherm wanneer een gekozen level laadt.",
            "Display a message on the game screen when a selected level loads.");
        ScriptStarter.Content = T("Lua-voorbeeld · Venice Watch", "Lua example · Venice Watch");
        ScriptOriginal.Content = T("Open origineel Splice-script…", "Open original Splice script…");
        ScriptOriginal.IsEnabled = activeInstallation is not null;
        ScriptBlank.Content = T("Nieuw leeg script…", "New blank script…");
    }

    private void OpenHudMessagePreset(object sender, RoutedEventArgs e) => Try(ShowHudMessagePreset);

    private void ShowHudMessagePreset()
    {
        if (project?.Entries.Keys.FirstOrDefault(path =>
            path.Equals(SafeHouseLuaMods.ProjectSource, StringComparison.OrdinalIgnoreCase)) is { } source
            && project.ReadText(source) != SafeHouseLuaMods.HelloWorldSource)
        {
            OpenText(source);
            Log(T("Dit project heeft al een Runtime.lua. Je kunt die hier bewerken.",
                "This project already has a Runtime.lua. You can edit it here."));
            return;
        }

        var worlds = GetWorlds().Where(world => world.Code is not ("dvd_menu" or "sampler_menu")).ToArray();
        if (activeInstallation is not { } game || worlds.Length == 0)
        {
            MessageBox.Show(this, T("Koppel op Start de uitgepakte Sly 3-spelmap om een level te kiezen.",
                "Connect your extracted Sly 3 game on Welcome to choose a level."),
                T("HUD-bericht maken", "Create HUD message"), MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        if (project is { } archive && !archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
        {
            MessageBox.Show(this, T("Kies op Start een Sly 3-editie die dit project ondersteunt.",
                "Choose a Sly 3 edition supported by this project on Welcome."),
                T("HUD-bericht maken", "Create HUD message"), MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }

        var target = worlds.FirstOrDefault(world => world == activeWorld)
            ?? worlds.FirstOrDefault(world => world == ScriptPreviewWorld)
            ?? worlds.FirstOrDefault(world => world.Code == "v_ext") ?? worlds[0];
        var panel = new StackPanel { Margin = new Thickness(16) };
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = T("HUD-bericht maken", "Create HUD message"),
            Content = panel, Width = 430, SizeToContent = SizeToContent.Height, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = (Brush)FindResource("Panel"),
            Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize
        };
        var choice = new ComboBox
        {
            ItemsSource = worlds, DisplayMemberPath = nameof(SafeHouseInstallations.World.Code), SelectedItem = target,
            MaxDropDownHeight = 300, Margin = new Thickness(0, 3, 0, 10)
        };
        AddField(T("Level", "Level") + $" · {GameLabel(game)}", choice);
        var message = new TextBox
        {
            Text = T("Welkom in dit level!", "Welcome to this level!"), Margin = new Thickness(0, 3, 0, 5)
        };
        AddField(T("Bericht op het scherm", "On-screen message"), message);
        var hint = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 12) };
        AutomationProperties.SetLiveSetting(hint, AutomationLiveSetting.Polite);
        panel.Children.Add(hint);

        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var cancel = new Button { Content = T("Annuleren", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var create = new Button { Content = T("Bericht maken", "Create message"), IsDefault = true, Style = (Style)FindResource("Primary") };
        buttons.Children.Add(cancel);
        buttons.Children.Add(create);
        panel.Children.Add(buttons);
        create.Click += (_, _) => { if (create.IsEnabled) dialog.DialogResult = true; };
        message.TextChanged += (_, _) => UpdateMessageValidation();
        UpdateMessageValidation();
        dialog.Loaded += (_, _) => { message.Focus(); message.SelectAll(); };
        if (dialog.ShowDialog() != true || choice.SelectedItem is not SafeHouseInstallations.World selected) return;
        CreateHudMessage(selected, message.Text);

        void AddField(string text, Control field)
        {
            AutomationProperties.SetName(field, text);
            panel.Children.Add(new TextBlock { Text = text });
            panel.Children.Add(field);
        }

        void UpdateMessageValidation()
        {
            var value = message.Text;
            var limit = SafeHouseHudMessage.MaximumLength;
            var error = value.Length > limit
                ? T($"Kort het bericht in tot {limit} tekens.", $"Shorten the message to {limit} characters.")
                : !SafeHouseHudMessage.IsPrintableAscii(value)
                    ? T("Gebruik gewone letters en leestekens zonder accenten, emoji of regeleinden.",
                        "Use plain letters and punctuation without accents, emoji or line breaks.")
                    : string.IsNullOrWhiteSpace(value)
                        ? T("Vul je bericht in.", "Enter your message.") : "";
            hint.Text = error.Length > 0 ? error : T($"{value.Length}/{limit} · Verschijnt wanneer het level laadt.",
                $"{value.Length}/{limit} · Appears when the level loads.");
            hint.Foreground = (Brush)FindResource(error.Length > 0 ? "Failure" : "Muted");
            create.IsEnabled = error.Length == 0;
        }
    }

    private void CreateHudMessage(SafeHouseInstallations.World world, string message)
    {
        var source = SafeHouseHudMessage.CreateSource(world.Code, message);
        EnsureAssetProject();
        var archive = project!;
        if (archive.Entries.Keys.FirstOrDefault(path => path.Equals(SafeHouseLuaMods.ProjectSource, StringComparison.OrdinalIgnoreCase))
            is { } existing && archive.ReadText(existing) != SafeHouseLuaMods.HelloWorldSource) return;
        archive.SetText(SafeHouseLuaMods.ProjectSource, source);
        modified = true;
        InvalidateSourceDocument(SafeHouseLuaMods.ProjectSource);
        UpdateTree();
        UpdateExportControl();
        RefreshProjectOverview();
        if (current == "scripts" && sourcePath == SafeHouseLuaMods.ProjectSource) UseText(SafeHouseLuaMods.ProjectSource);
        OpenText(SafeHouseLuaMods.ProjectSource);
        RefreshScriptPreviewWorlds();
        ScriptPreviewWorlds.SelectedItem = world;
        UpdatePlaytestControls();
        Log(T($"HUD-bericht gemaakt voor {world.Code}. Druk op {ShortcutKey("playtest")} om het in dat level te testen.",
            $"HUD message created for {world.Code}. Press {ShortcutKey("playtest")} to test it in that level."));
    }

    private async void OpenOriginalScripts(object sender, RoutedEventArgs e)
    {
        if (activeInstallation is not { } game) return;
        var target = activeWorld ?? game.Worlds.FirstOrDefault(world => world.Code == "v_ext");
        if (target is null) return;
        var generation = projectSession;
        try
        {
            var index = await Task.Run(() => SafeHouseWorldBridge.ReadWorld(game.DataDirectory, target.Record));
            if (current != "scripts" || projectSession != generation || activeInstallation != game) return;
            var groups = index.Groups.Where(group => group.ScriptsPart.Length > 0)
                .OrderBy(group => group.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToArray();
            if (groups.Length == 0)
            {
                Log(T($"Geen originele Splice-bron gevonden in {target.Code}.", $"No original Splice source found in {target.Code}."));
                return;
            }
            var title = T("Open origineel Splice-script", "Open original Splice script");
            var panel = new StackPanel { Margin = new Thickness(16) };
            panel.Children.Add(new TextBlock { Text = $"{GameLabel(game)} · {target.Code}", Margin = new Thickness(0, 0, 0, 8) });
            var choices = new ComboBox
            {
                ItemsSource = groups, DisplayMemberPath = nameof(SafeHouseWorldBridge.Group.DisplayName),
                SelectedIndex = 0, MaxDropDownHeight = 330, Margin = new Thickness(0, 0, 0, 10)
            };
            panel.Children.Add(choices);
            var open = new Button { Content = T("Open als projectkopie", "Open project copy"), IsDefault = true, HorizontalAlignment = HorizontalAlignment.Right };
            panel.Children.Add(open);
            var dialog = new Window
            {
                Title = title, Owner = this, Icon = Icon, Content = panel, Width = 430, ResizeMode = ResizeMode.NoResize,
                WindowStartupLocation = WindowStartupLocation.CenterOwner, SizeToContent = SizeToContent.Height,
                Background = (Brush)FindResource("Panel"), Foreground = Foreground
            };
            open.Click += (_, _) => dialog.DialogResult = true;
            if (dialog.ShowDialog() == true && choices.SelectedItem is SafeHouseWorldBridge.Group group)
                OpenOriginalSplice(game, target, index, group);
        }
        catch (Exception issue) { Log(issue.Message, true); }
    }
}
