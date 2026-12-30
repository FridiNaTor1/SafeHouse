using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeWorkspaceNavigation(string output, string? poses)
    {
        foreach (var language in new[] { "en","nl" })
        {
            Run("language-"+language);
            Width = language == "en" ? 1440 : MinWidth;
            Height = language == "en" ? 890 : MinHeight;
            FontSize = language == "en" ? 13 : 16;
            Run("home");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (ToolbarBuild.IsVisible || DebugToolsMenu.IsVisible || BuildToolsMenu.IsVisible ||
                !WelcomeLevelButton.IsVisible || !WelcomeModelButton.IsVisible || !HubExamples.IsVisible)
                throw new InvalidOperationException("The welcome screen must be a launcher.");
            await Capture(Path.Combine(output,"start-"+language+".png"));
            Run("recent");
            if (WelcomeStatus.IsVisible || WelcomeHero.IsVisible || !WelcomeRecentPanel.IsVisible)
                throw new InvalidOperationException("Dedicated recent projects page missing.");
            Run("game-settings");
            if (!GameInstallationPanel.IsVisible || WelcomeRecentPanel.IsVisible)
                throw new InvalidOperationException("Dedicated game installations page missing.");
            Run("home");
            StartProject("Workshop", "SlyForge", true);
            Show("scene");
            var crate = scene.Single(s=>s.Name=="Wooden crate");
            var original = crate.Place;
            ApplyTransform(crate, original with { X=3.35 });
            Show("docs");
            Run("undo");
            if (undo.Count != 1 || ToolbarUndo.IsVisible || ToolbarBuild.IsVisible || DebugToolsMenu.IsVisible)
                throw new InvalidOperationException("Document actions affected the scene.");
            Show("scene");
            Run("undo");
            if (crate.Place!=original) throw new InvalidOperationException("Undo didn't target the scene.");
            Run("redo");
            Run("home");
            if (!ResumePanel.IsVisible) throw new InvalidOperationException("Missing project.");
            Run("resume");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (current!="scene" || crate.Place.X!=3.35 || !ToolbarBuild.IsVisible ||
                ToolbarBuilder.TranslatePoint(new Point(ToolbarBuilder.ActualWidth,0),this).X >
                ToolbarCommands.TranslatePoint(new Point(),this).X)
                throw new InvalidOperationException("Workspace navigation overlaps the build controls.");
            await Capture(Path.Combine(output,"scene-"+language+".png"));
        }
        if (poses!=null && Directory.Exists(poses))
        {
            Width=1500; Height=900; FontSize=13;
            Run("language-en");
            Show("assets");
            AssetSource.SelectedIndex=0;
            foreach (var path in Directory.EnumerateFiles(poses,"*.glb").Order())
            {
                var item = new BrowserItem(Path.GetFileNameWithoutExtension(path),path,Source:"3D pose");
                PreviewAsset(item);
                var b = SceneVisual.Content.Bounds;
                if (b.IsEmpty || !double.IsFinite(b.SizeX+b.SizeY+b.SizeZ))
                    throw new InvalidDataException("Invalid dimensions "+path);
                if (item.Label is "npc_baron" or "npc_bunny_swarmer" or "npc_wolf" or "npc_dingo" or "npc_mask" or "endo_swarmer" or "bentley" or "jt")
                    await Capture(Path.Combine(output,item.Label+".png"));
            }
        }
        File.WriteAllText(Path.Combine(output,"navigation-pass.txt"),"Start, recent projects, installation, undo isolation, resume and toolbar checks passed.");
    }
}
