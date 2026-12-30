using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void UpdateActionTooltips()
    {
        Set(ImportTextureButton, "Importeer een PNG als projectasset. Voor een wijziging in de game koppel je de PNG aan een originele texture.",
            "Import a PNG into your project. Map it to an original texture to change the game.");
        Set(TextureEditButton, "Opent een werkkopie in je foto-editor. Sla op in hetzelfde bestand en klik daarna op Neem bewerking over.",
            "Opens a working copy in your image editor. Save over the same file, then choose Apply saved edit.");
        Set(TextureApplyButton, "Lees de opgeslagen PNG opnieuw in en bewaar hem bij je modproject.",
            "Reload the saved PNG and store it with your mod project.");
        Set(MaterialUvOverlay, "Teken de UV-driehoeken van het geselecteerde materiaal over de albedo heen.",
            "Draw the selected material’s UV triangles over its albedo.");
        Set(MaterialReplaceButton, "Vervang de albedo van de geselecteerde materiaalslot in je projectmodel.",
            "Replace the selected material slot’s albedo in your project model.");
        Set(RigFlag, "Toon het skelet in de huidige pose. Schakel Rigbesturing in de Inspector in om ook de besturingsbotten te tonen.",
            "Show the skeleton in the current pose. Enable Rig controls in the Inspector to show control joints as well.");
        Set(RigSaveJoint, "Sla de lokale XYZ-positie op in de project-GLB en ververst de meshpreview.",
            "Save local XYZ in the project GLB and refresh the skinned mesh preview.");
        Set(RigExportButton, "Schrijf een bestaande of bewerkte GLB met skins en clips uit voor Blender of een ander project.",
            "Write the current GLB with skins and clips for Blender or another project.");
        Set(WorldEditAdd, "Voeg een relatieve verplaatsing toe. Gebruik game-eenheden, met Z omhoog.",
            "Queue a relative move in game units, with Z pointing up.");
        Set(WorldEditPreview, "Bouw de modlaag voor dit level en render die via SafeHouse in een tijdelijk profiel.",
            "Build this level’s mod overlay and render it through SafeHouse in a temporary profile.");
        Set(WorldEditBuild, "Bouw een SafeHouse-pakket voor de actieve regio. De export bevat wereldwijzigingen en gekoppelde textures.",
            "Build a SafeHouse package for the active region, including world edits and mapped textures.");

        void Set(FrameworkElement element, string nl, string en)
        {
            element.ToolTip = T(nl, en);
            ToolTipService.SetShowOnDisabled(element, true);
        }
    }
}
