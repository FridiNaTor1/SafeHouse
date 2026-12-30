using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool CanPlaySelectedGameCharacter => current == "assets" && activeInstallation is { } game
        && AssetTiles.SelectedItem is BrowserItem { FromProject: false, Label: "Sly Cooper" }
        && game.Worlds.Any(world => world.Code == "v_canal");

    private void PlaySelectedGameCharacter(object sender, RoutedEventArgs e)
    {
        if (CanPlaySelectedGameCharacter && activeInstallation is { } game)
            StartPlaytest(game.Worlds.Single(world => world.Code == "v_canal"), originalWorld: !IsJetpackProject);
    }
}
