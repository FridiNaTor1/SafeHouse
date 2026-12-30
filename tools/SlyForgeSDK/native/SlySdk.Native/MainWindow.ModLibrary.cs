using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class GuestLibraryWindow
{
    private readonly ModLibrarySources? sources;
    private ModLibraryMatch? match;
    internal string? ManualFolder { get; private set; }

    private (GuestLibrary.Info[] Guests, GuestLibrary.ClassicMod[] Classic) ReadInventory(string folder)
    {
        if (fromLauncher) return (GuestLibrary.List(folder), []);
        if (!GuestLibrary.ExistingLibrary(folder))
            throw new InvalidDataException(T("Kies een bestaande lokale Mods-map zonder koppelingen.",
                "Choose an existing local Mods folder without links."));
        return GuestLibrary.StudioInventory(folder);
    }

    private Task DetectFolder() => Execute(async () =>
    {
        string region = TargetRegion;
        var manual = ManualFolder;
        match = await Task.Run(() => sources!.Find(region, manual));
        if (match.Folder is { } path)
        {
            await ReadLibrary(path, chosen: false);
            return;
        }
        Folder = null;
        ShowEntries([]);
        Message(match.Missing != null
            ? T("De gekozen opslag is niet beschikbaar. Controleer het pad of kies een andere map.",
                "The selected storage is unavailable. Check its path or choose another folder.")
            : T("Kies de Mods-map die SafeHouse voor dit profiel gebruikt.",
                "Choose the Mods folder SafeHouse uses for this profile."));
    });

    private void ShowLocation()
    {
        var count = match?.Choices.Length ?? 0;
        Choose.Content = count > 0
            ? T($"Mods-map ({count}) ▾", $"Mods folder ({count}) ▾")
            : T("Kies Mods-map…", "Choose Mods folder…");
        Choose.ToolTip = T("Kies een gevonden profiel of blader naar een lokale Mods-map.",
            "Select a detected profile or browse for a local Mods folder.");
        var label = ManualFolder != null ? T("Gekozen map", "Selected folder") :
            match?.Choices.FirstOrDefault(c => string.Equals(c.Folder, Folder, StringComparison.OrdinalIgnoreCase))?.Source;
        FolderPath.Text = Folder != null
            ? (sources == null || label == null ? "" : label + "  ·  ") + Folder
            : match?.Missing ?? (match == null && sources != null
                ? T("Profielen zoeken…", "Finding profiles…")
                : count > 0 ? T("Kies een profiel", "Select a profile")
                            : T("Nog geen map gekozen", "No folder selected"));
    }

    private string ClassicStatus(GuestLibrary.ClassicMod item)
    {
        var kind = item.Lua ? "Lua" : T("Klassiek", "Classic");
        return kind + "  ·  " + (item.Disabled ? T("Uitgeschakeld", "Disabled") : "SafeHouse");
    }

    private void ShowLibraryIntro()
    {
        if (Installed.SelectedItem is Row { Classic: { } mod })
        {
            IntroTitle.Text = mod.Name;
            IntroText.Text = mod.Id + (mod.Version.Length > 0 ? "  ·  v" + mod.Version : "") + "\n" +
                ClassicStatus(mod) + "\n\n" + T(
                    "Dit pakket wordt in SafeHouse beheerd. Open daar Mods om de status per spelregio te bekijken of te wijzigen.",
                    "SafeHouse manages this package. Open Mods there to check or change its status for each game region.");
            return;
        }
        if (Folder != null || match == null) return;
        if (match.Missing != null)
        {
            IntroTitle.Text = T("Map niet beschikbaar", "Folder unavailable");
            IntroText.Text = T("Studio heeft geen map gemaakt. Controleer de opslaglocatie van SafeHouse en klik op Vernieuwen.",
                "Studio did not create a folder. Check the SafeHouse save location and click Refresh.");
        }
        else if (match.Choices.Length > 0)
        {
            IntroTitle.Text = T("Kies je SafeHouse-profiel", "Choose your SafeHouse profile");
            IntroText.Text = T("Kies bovenaan de juiste Mods-map voor deze sessie.", "Choose a Mods folder above for this session.") +
                "\n\n" + string.Join("\n\n", match.Choices.Select(c => c.Source + "\n" + c.Folder));
        }
        else
        {
            IntroTitle.Text = T("Geen Mods-map gevonden", "No Mods folder found");
            IntroText.Text = T("Controleer de opslaglocatie in SafeHouse en kies daarin sly3 → Mods. Je kunt ook een aparte testmap kiezen.",
                "Check the save location in SafeHouse and choose sly3 → Mods there. You can also choose a separate test folder.");
        }
    }

    private async void ChooseFolder(object sender, RoutedEventArgs e)
    {
        if (match is not { Choices.Length: > 0 } && (sources == null || ManualFolder == null))
        {
            await BrowseForFolder();
            return;
        }
        var menu = new ContextMenu { PlacementTarget = Choose, Placement = PlacementMode.Bottom };
        void AddItem(string title, Func<Task> click, bool selected = false)
        {
            var item = new MenuItem
            {
                IsChecked = selected,
                Header = new TextBlock { Text = title, TextWrapping = TextWrapping.Wrap, MaxWidth = Math.Min(540, ActualWidth - 80) }
            };
            item.Click += async (_, _) => await click();
            menu.Items.Add(item);
        }
        AddItem(T("Automatisch voor deze regio", "Automatic for this region"), async () =>
        {
            ManualFolder = null;
            await DetectFolder();
        }, ManualFolder == null);
        foreach (var choice in match?.Choices ?? [])
            AddItem(choice.Source + "\n" + choice.Folder, () => LoadFolder(choice.Folder),
                string.Equals(ManualFolder, choice.Folder, StringComparison.OrdinalIgnoreCase));
        menu.Items.Add(new Separator());
        AddItem(T("Andere map kiezen…", "Browse for another folder…"), BrowseForFolder);
        menu.IsOpen = true;
    }

    private async Task BrowseForFolder()
    {
        var picker = new OpenFolderDialog
        {
            Title = T("Kies de Mods-map van je Sly 3-profiel", "Choose your Sly 3 profile's Mods folder"),
            AddToRecent = false
        };
        if (Folder != null) picker.InitialDirectory = Folder;
        if (picker.ShowDialog(this) == true) await LoadFolder(picker.FolderName);
    }
}
