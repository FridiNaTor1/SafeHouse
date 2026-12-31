using System.Windows;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal (Actor Actor, int Offset)? OpenAnimationCatalog(Window owner, Game game) =>
        OpenAnimationCatalog(owner, game, null);

    internal (Actor Actor, int Offset)? OpenAnimationCatalog(Window owner, Game game, Actor? current)
    {
        var picker = new AnimationCatalogWindow(owner, game, settings.Language == "en",
            characterCacheRoot, CharacterName, current);
        return picker.ShowDialog() == true ? picker.Result : null;
    }
}
