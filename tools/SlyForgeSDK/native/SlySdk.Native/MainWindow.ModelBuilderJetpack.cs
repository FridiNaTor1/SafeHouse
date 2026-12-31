using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Share the read-only library and reference providers. Applying an edit here
    // returns a draft to the workbench, which owns the project's transaction.
    internal ModelBuilderWindow JetpackEditor(ModelBuilderDocument initial, bool english, bool jetpack = true) =>
        new(initial, english, ReadEditPng, existing: true)
        {
            ReadLibrary = ReadModelBuilderLibrary,
            ReadSlyReference = LoadModelBuilderSlyReference,
            ReadModTextures = ModPngLibrary,
            ValidateProjectModel = jetpack ? bytes => SafeHouseGadgetModels.ValidateGlb(PlayerGlbBuffer.Pack(bytes)) : null
        };
}

public partial class ModelBuilderWindow
{
    internal static ModelBuilderDocument? EditJetpack(Window owner, ModelBuilderDocument initial, bool english, bool jetpack = true)
    {
        Window? host = owner;
        while (host is not null and not MainWindow) host = host.Owner;
        var editor = (host as MainWindow)?.JetpackEditor(initial, english, jetpack) ??
            new ModelBuilderWindow(initial, english, file =>
            {
                using var input = File.OpenRead(file);
                if (input.Length > ModelBuilderDocument.MaxPartPngBytes)
                    throw new InvalidDataException(english ? "Choose a PNG up to 4 MiB." : "Kies een PNG tot 4 MiB.");
                var bytes = new byte[input.Length];
                input.ReadExactly(bytes);
                return bytes;
            }, existing: true) { ValidateProjectModel = jetpack ? bytes => SafeHouseGadgetModels.ValidateGlb(PlayerGlbBuffer.Pack(bytes)) : null };
        editor.Owner = owner;
        editor.ShowInTaskbar = false;
        editor.ShowActivated = owner.ShowActivated;
        editor.SetMeshTool(MeshEditTool.Select);
        editor.Loaded += (_, _) => editor.ViewPreset(editor.ViewThreeQuarter, new());
        editor.Icon = owner.Icon;
        editor.FontSize = owner.FontSize;
        editor.FontFamily = owner.FontFamily;
        editor.Title = jetpack ? editor.T("Jetpack modelleren", "Model a jetpack") : editor.T("Model bouwen", "Model Builder");
        editor.BuilderTitle.Text = editor.Title;
        editor.SaveModel.Content = jetpack ? editor.T("Jetpack toepassen", "Apply jetpack") : editor.T("Model toepassen", "Apply model");
        editor.SaveModel.ToolTip = jetpack
            ? editor.T("Terug naar je jetpack met deze wijzigingen · Ctrl+S", "Return to your jetpack with these changes · Ctrl+S")
            : editor.T("Terug naar Model Studio met dit model · Ctrl+S", "Return to Model Studio with this model · Ctrl+S");
        if (jetpack) editor.DoorMotionTab.Visibility = Visibility.Collapsed;
        editor.PartLibrary.Visibility = editor.ReadLibrary is null ? Visibility.Collapsed : Visibility.Visible;
        editor.ShowSlyReference.Visibility = editor.ReadSlyReference is null ? Visibility.Collapsed : Visibility.Visible;
        return editor.ShowDialog() == true ? editor.SavedDocument : null;
    }
}
