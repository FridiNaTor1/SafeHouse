using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;
public partial class MainWindow
{
    private async Task SmokeProjectBrowser(string output)
    {
        void Check(bool success,string text)
        {
            if (!success) throw new InvalidDataException("Explorer: "+text);
            File.AppendAllText(Path.Combine(output,"checks.txt"),"PASS "+text+Environment.NewLine);
        }
        ExplorerResult Find(string query)
        {
            ExplorerSearch.Text=query;
            if(ExplorerResults.SelectedItem is not ExplorerResult result) throw new InvalidOperationException("No match for "+query);
            return result;
        }
        async Task Shot(string name)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            await Capture(Path.Combine(output,name+".png"));
        }
        Width=1440;
        Height=890;
        Run("language-en");
        var sample=new BundledSample("canal-coupe","Canal Coupe","PAL");
        var copy=sample.CopyTo(output);
        Open(copy);
        OpenText(GuestWorkspace.CppMain);
        var original=CodeEditor.Text;
        Check(ExplorerScopes.Children.Count==6 && ExplorerFile(ProjectTree.SelectedItem as TreeViewItem)=="src/main.cpp","Active source selected");
        Check(ExplorerSourceMenu().Items.OfType<MenuItem>().Any(item=>item.Header.ToString()=="New C++ class…"),"Class action");
        Check(explorerAssetRows.Values.Any(n=>n.Header is ExplorerEntry { Label:"Mod cover" }),"Readable cover name");
        await Task.Delay(720);
        await Shot("project-en");
        var tuning=Find("@src/main.cpp turnSeconds");
        Check(tuning.Header.Label=="turnSeconds" && original.Split('\n')[tuning.Line-1].Contains("turnSeconds"),"Search project constants");
        Check(!CppOutline("using namespace x;\n// constexpr int fake = 1;\n/*\nvoid nope() {}\n*/").Any(),"Ignore comments and using namespace");
        var update=Find("@sly_mod_update");
        Check(update.Line>0 && update.Header.Label=="sly_mod_update","C++ symbol");
        await Shot("symbols");
        OpenExplorerResult(update);
        Check(sourcePath==GuestWorkspace.CppMain && CodeEditor.TextArea.Caret.Line==update.Line,"Jump to source line");
        ToggleExplorerPin("src/main.cpp");
        ToggleExplorerPin("include/behavior.h");
        ChooseExplorerScope(ExplorerScope.Pinned);
        Check(ExplorerResults.Items.Count==2,"Pins across folders");
        await Shot("pins");
        ChooseExplorerScope(ExplorerScope.Assets);
        var media=Find("body.glb");
        Check(media.Node.Tag is ExplorerAsset && media.Location.EndsWith("body.glb"),"Find model by path");
        ExplorerSearch.Text="main.cpp";
        Check(ExplorerResults.Items.Count==0,"No code in asset filter");
        ExplorerSearch.Clear();
        ChooseExplorerScope(ExplorerScope.Sdk);
        var sdkLookup=Find("@sly_player_get_entity");
        Check(ExplorerFile(sdkLookup.Node)==SdkHeaders.Prefix+"sly/sdk.h" && sdkLookup.Line>0, "SDK symbol points to its declaration");
        var level=Find("level.h");
        const string sdk=SdkHeaders.Prefix+"sly/level.h";
        Check(ExplorerFile(level.Node)==sdk && ExplorerInclude(sdk)=="#include <sly/level.h>","Public include");
        Check(ExplorerInclude(SdkHeaders.Prefix+"sly/detail/garage_icons.h")==null,"No internal include");
        Check(PlanExplorerInclude(SdkHeaders.Prefix+"sly/sdk.h","src/main.cpp")==null,"Duplicate include blocked");
        Check(ExplorerInclude("include/behavior.h")=="#include \"behavior.h\"","Project header");
        ExplorerSearch.Clear();
        await Shot("sdk-en");
        Check(InsertExplorerInclude(sdk,"src/main.cpp") && CodeEditor.Text.Contains("#include <sly/level.h>"),"Header inserted in editable source");
        Check(!InsertExplorerInclude(sdk,"src/main.cpp"),"Second insert blocked");
        CodeEditor.Undo();
        Check(CodeEditor.Text==original,"One undo restores all source");
        WriteProject(copy,false);
        Open(copy);
        Check(explorerPinned.Contains("src/main.cpp") && explorerPinned.Count==2,"Reopen remembers pins");
        var next=GuestWorkspace.Create(Path.Combine(output,"Second","Second.slyn"));
        Open(next);
        Check(!explorerPinned.Any(),"Next project starts clean");
        Check(CompanionPath("src/message.cpp")=="include/message.hpp" && CompanionPath("include/message.hpp")=="src/message.cpp","Paired source navigation");
        OpenText("include/message.hpp");
        OpenExplorerCompanion(this,new RoutedEventArgs());
        Check(sourcePath=="src/message.cpp","Paired file opened");
        Open(copy);
        Run("language-nl");
        OpenText(GuestWorkspace.CppMain);
        Width=1280; Height=720;
        TreePaneColumn.Width=new GridLength(204);
        await Shot("project-nl");
        TreePaneColumn.Width=new GridLength(TreePaneColumn.MinWidth);
        await Shot("narrow");
        Check(ExplorerSearchHint.Text=="Zoek" && ExplorerSearch.ActualWidth>55, "Compact search fits without truncation");
        Check(ExplorerScopes.Children.OfType<Button>().All(b=>b.ActualWidth>=19 && b.IsVisible),"Small width controls fit");
        var build=await BuildActiveGuest();
        Check(build!=null && File.Exists(build.Package),"Copied Coupe still builds");
        string manifest = Path.Combine(Path.GetDirectoryName(copy)!, GuestWorkspace.Manifest);
        var before = File.ReadAllText(manifest);
        CodeEditor.Text = original.Replace("void sly_mod_update(float dt) {",
            "void sly_mod_update(float dt) {\n    sly::camera::View cam{}; (void)sly::camera::state(cam);");
        Check(await BuildActiveGuest()==null && permissionProposal?.Hints.Codes.SequenceEqual(["camera.read"])==true &&
            File.ReadAllText(manifest)==before && ExplorerReview.IsVisible, "Vehicle requests only camera.read and waits for review");
        TreePaneColumn.Width=new GridLength(248);
        Check(!Status.Text.Contains('\n') && Status.Text.Contains("camera.read"),"Concise permission status");
        await Shot("camera-review");
        var review=Dispatcher.InvokeAsync(() => {
            var dialog=OwnedWindows.OfType<GuestDependenciesWindow>().Single(w=>w.IsVisible);
            try
            {
                Check(dialog.CameraRead.IsChecked==false && dialog.CameraWrite.IsChecked==false,"Camera not preapproved");
                dialog.SelectPermissions.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Check(dialog.CameraRead.IsChecked==true && dialog.CameraWrite.IsChecked==false,"No camera.write requested");
                dialog.Apply.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            finally { if(dialog.IsVisible) dialog.Close(); }
        },DispatcherPriority.ApplicationIdle);
        ExplorerReview.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await review.Task;
        Check(File.ReadAllText(manifest)==before && CodeEditor.Text.Contains("camera.read") &&
            ExplorerReview.Visibility==Visibility.Collapsed,"Reviewed manifest stays editable");
        var changed = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        var vehicle = await Task.Run(()=>GuestLibrary.InspectBuild(changed));
        Check(!vehicle.Enabled && vehicle.Permissions.Contains("camera.read") &&
            !vehicle.Permissions.Contains("camera.write"), "Updated vehicle builds and requires independent player consent");
    }
}
