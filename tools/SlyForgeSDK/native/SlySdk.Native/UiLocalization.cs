using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

internal sealed class UiLocalization
{
    private static readonly IReadOnlyDictionary<string, string> English = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["_Bestand"] = "_File",
        ["_Bewerken"] = "_Edit",
        ["_Beeld"] = "_View",
        ["_Instellingen"] = "_Settings",
        ["Nieuw project…"] = "New project…",
        ["Nieuw project"] = "New project",
        ["Nieuw project · Ctrl+N"] = "New project · Ctrl+N",
        ["Open project…"] = "Open project…",
        ["Opslaan"] = "Save",
        ["Project opslaan"] = "Save project",
        ["Project opslaan · Ctrl+S"] = "Save project · Ctrl+S",
        ["Ongedaan maken"] = "Undo",
        ["Opnieuw"] = "Redo",
        ["Startscherm"] = "Welcome",
        ["Scène"] = "Scene",
        ["◇  Scène"] = "◇  Scene",
        ["Scènehiërarchie"] = "Scene hierarchy",
        ["Werelden"] = "Worlds",
        ["GLB-modellen"] = "GLB models",
        ["Importeer GLB…"] = "Import GLB…",
        ["Modelbouwer…"] = "Model Builder…",
        ["＋ Importeer GLB"] = "＋ Import GLB",
        ["＋ Voeg toe aan scène"] = "＋ Add to scene",
        ["Voeg toe aan scène"] = "Add to scene",
        ["Koppel game…"] = "Choose game…",
        ["Koppel game"] = "Choose game",
        ["Kies game"] = "Choose game",
        ["Kies installatiemap…"] = "Choose installation folder…",
        ["Opnieuw zoeken"] = "Detect again",
        ["SafeHouse-installatie"] = "SafeHouse installation",
        ["Valideer project"] = "Validate project",
        ["Controleer project"] = "Validate project",
        ["Exporteer .sly3mod…"] = "Export .sly3mod…",
        ["Exporteer .sly3mod"] = "Export .sly3mod",
        ["Exporteer mod…"] = "Export mod…",
        ["Exporteer texturepack…"] = "Export texture pack…",
        ["Kleinere tekst"] = "Decrease text size",
        ["Grotere tekst"] = "Increase text size",
        ["Standaard tekstgrootte"] = "Default text size",
        ["Positie bewerken"] = "Edit position",
        ["Rotatie bewerken"] = "Edit rotation",
        ["Schaal bewerken"] = "Edit scale",
        ["▱  Projecten"] = "▱  Projects",
        ["Projectverkenner"] = "Project Explorer",
        ["▦  Gamegegevens"] = "▦  Game data",
        ["▦  Werelden"] = "▦  Worlds",
        ["≡  Documentatie"] = "≡  Documentation",
        ["⌂  Start"] = "⌂  Start",
        ["⌂  Welkom"] = "⌂  Welcome",
        ["Projecten, game-assets en scripts"] = "Projects, game assets and scripts",
        ["Open werelden, bewerk assets en exporteer je modpakket."] = "Open worlds, edit assets, and export your mod package.",
        ["Template kiezen"] = "Choose a template",
        ["Documentatie"] = "Documentation",
        ["Recente projecten"] = "Recent projects",
        ["Toolkitstatus"] = "Toolkit status",
        ["Snel naar"] = "Quick links",
        ["Kader alles"] = "Frame all",
        ["Raster"] = "Grid",
        ["Onbelicht"] = "Unlit",
        ["UV-raster"] = "UV grid",
        ["UV / Materiaal"] = "UV / Material",
        ["Materialen"] = "Materials",
        ["Kopieer voorbeeld"] = "Copy example",
        ["Eigenschappen"] = "Properties",
        ["Texturepack"] = "Texture pack",
        ["Open PNG als vervanging…"] = "Open PNG replacement…",
        ["Koppel game-texture…"] = "Map game texture…",
        ["Positie · X / Y / Z"] = "Position · X / Y / Z",
        ["Rotatie Y · Schaal"] = "Rotation Y · Scale",
        ["Pas toe"] = "Apply",
        ["▣  Console & buildlog"] = "▣  Console & build log",
        ["Wissen"] = "Clear",
        ["Gereed"] = "Ready"
    };

    private readonly List<Caption> captions = [];

    internal UiLocalization(DependencyObject root) => Capture(root);

    internal void Apply(bool english)
    {
        foreach (var caption in captions)
            caption.Owner.SetCurrentValue(caption.Property, english ? caption.English : caption.Dutch);
    }

    private void Capture(DependencyObject owner)
    {
        if (owner is TextBlock) Add(owner, TextBlock.TextProperty);
        if (owner is ContentControl) Add(owner, ContentControl.ContentProperty);
        if (owner is HeaderedItemsControl) Add(owner, HeaderedItemsControl.HeaderProperty);
        Add(owner, ToolTipService.ToolTipProperty);
        Add(owner, AutomationProperties.NameProperty);
        foreach (var item in LogicalTreeHelper.GetChildren(owner))
            if (item is DependencyObject child) Capture(child);
    }

    private void Add(DependencyObject owner, DependencyProperty property)
    {
        if (owner.ReadLocalValue(property) is string dutch && English.TryGetValue(dutch, out var english))
            captions.Add(new Caption(owner, property, dutch, english));
    }

    private sealed record Caption(DependencyObject Owner, DependencyProperty Property, string Dutch, string English);
}
