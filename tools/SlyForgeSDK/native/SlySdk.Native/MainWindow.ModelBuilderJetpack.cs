using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Share the read-only library and reference providers. Applying an edit here
    // returns a draft to the workbench, which owns the project's transaction.
    internal ModelBuilderWindow JetpackEditor(ModelBuilderDocument initial, bool english) =>
        new(initial, english, ReadEditPng, existing: true)
        {
            ReadLibrary = ReadModelBuilderLibrary,
            ReadSlyReference = LoadModelBuilderSlyReference,
            ReadModTextures = ModPngLibrary,
            ValidateProjectModel = bytes => SafeHouseGadgetModels.ValidateGlb(PlayerGlbBuffer.Pack(bytes))
        };
}

public partial class ModelBuilderWindow
{
    internal static ModelBuilderDocument? EditJetpack(Window owner, ModelBuilderDocument initial, bool english)
    {
        Window? host = owner;
        while (host is not null and not MainWindow) host = host.Owner;
        var editor = (host as MainWindow)?.JetpackEditor(initial, english) ??
            new ModelBuilderWindow(initial, english, file =>
            {
                using var input = File.OpenRead(file);
                if (input.Length > ModelBuilderDocument.MaxPartPngBytes)
                    throw new InvalidDataException(english ? "Choose a PNG up to 4 MiB." : "Kies een PNG tot 4 MiB.");
                var bytes = new byte[input.Length];
                input.ReadExactly(bytes);
                return bytes;
            }, existing: true) { ValidateProjectModel = bytes => SafeHouseGadgetModels.ValidateGlb(PlayerGlbBuffer.Pack(bytes)) };
        editor.Owner = owner;
        editor.ShowInTaskbar = false;
        editor.ShowActivated = owner.ShowActivated;
        editor.SetMeshTool(MeshEditTool.Select);
        editor.Loaded += (_, _) => editor.ViewPreset(editor.ViewThreeQuarter, new());
        editor.Icon = owner.Icon;
        editor.FontSize = owner.FontSize;
        editor.FontFamily = owner.FontFamily;
        editor.Title = editor.T("Jetpack modelleren", "Model a jetpack");
        editor.BuilderTitle.Text = editor.Title;
        editor.SaveModel.Content = editor.T("Jetpack toepassen", "Apply jetpack");
        editor.SaveModel.ToolTip = editor.T("Terug naar je jetpack met deze wijzigingen · Ctrl+S",
            "Return to your jetpack with these changes · Ctrl+S");
        editor.DoorMotionTab.Visibility = Visibility.Collapsed;
        editor.PartLibrary.Visibility = editor.ReadLibrary is null ? Visibility.Collapsed : Visibility.Visible;
        editor.ShowSlyReference.Visibility = editor.ReadSlyReference is null ? Visibility.Collapsed : Visibility.Visible;
        return editor.ShowDialog() == true ? editor.SavedDocument : null;
    }
}
