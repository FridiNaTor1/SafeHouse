using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void ToggleGuestSearch(object sender,RoutedEventArgs args)
    {
        if (restoreWorkspaceLayout!=null) ToggleEditorFocus();
        SetGuestSearch(!BrowserDock.IsVisible);
    }

    private void SetGuestSearch(bool visible)
    {
        if (current!="scripts" || restoreWorkspaceLayout!=null) return;
        BrowserDock.Visibility=BrowserSplit.Visibility=visible ? Visibility.Visible : Visibility.Collapsed;
        Grid.SetColumn(PreviewDock,visible ? 4 : 2);
        Grid.SetColumnSpan(PreviewDock,visible ? 1 : 3);
        if (visible) { BrowserQuery.Focus(); BrowserQuery.SelectAll(); }
        else { BrowserQuery.Clear(); CodeEditor.Focus(); }
    }

    private void UpdateGuestToolbar()
    {
        UpdateHudDesignerControls();
        RefreshDevelopmentActions();
        bool guest = IsGuestProject;
        var legacy = guest ? Visibility.Collapsed : Visibility.Visible;
        GuestCompileButton.Visibility = GuestPackageButton.Visibility = guest ? Visibility.Visible : Visibility.Collapsed;
        ToolbarValidate.Visibility = ExportActionButton.Visibility = legacy;
        LegacyValidateMenu.Visibility = LegacyExportMenu.Visibility = ExportSdkProjectMenu.Visibility = legacy;
        if (!guest) return;
        bool busy = guestCancellation != null;
        GuestCompileButton.IsEnabled = !busy;
        GuestCompileCaption.Text = busy ? T("Bezig…", "Building…") : T("Bouwen", "Build");
        GuestCompileButton.ToolTip = ShortcutTip("Ctrl+Shift+B · Bewaar, compileer en controleer de mod. Het pakket komt in dist.",
            "Ctrl+Shift+B · Save, compile and validate the mod. Find the package in dist.");
        AutomationProperties.SetName(GuestCompileButton,GuestCompileCaption.Text);
        AutomationProperties.SetAcceleratorKey(GuestCompileButton, ShortcutKey("buildGuest"));
        GuestPackageCaption.Text = T("Pakket", "Package");
        GuestPackageButton.ToolTip = T("Mod opslaan als .sly3mod, installeren of de uitvoermap openen.",
            "Save a .sly3mod, install it or open the output folder.");
        AutomationProperties.SetName(GuestPackageButton,GuestPackageCaption.Text);
    }

    private void OpenPackageActions(object sender, RoutedEventArgs args)
    {
        if (!IsGuestProject || guestWorkspace is null) return;
        var menu = CreatePackageActions(guestWorkspace);
        menu.PlacementTarget = GuestPackageButton;
        menu.Placement = PlacementMode.Bottom;
        menu.IsOpen = true;
    }

    private ContextMenu CreatePackageActions(GuestWorkspace workspace)
    {
        var menu = new ContextMenu();
        bool busy = guestCancellation != null;
        void Add(string label, Action click, bool enabled=true)
        {
            var item = new MenuItem { Header=label, IsEnabled=enabled };
            item.Click += (_,_) => { if (workspace == guestWorkspace) Try(click); };
            menu.Items.Add(item);
        }
        if (busy) Add(T("Bouwen annuleren", "Cancel build"), () => Run("cancelGuest"));
        Add((string)ReleaseWorkflowMenu.Header, () => Run("release-manager"), !busy);
        Add(T("Opslaan als .sly3mod…", "Save .sly3mod as…"), () => Run("export"),!busy);
        Add(T("Installeren in modbibliotheek…", "Install in mod library…"), () => Run("buildToLibrary"),!busy);
        var folder = Path.Combine(workspace.Root,"dist");
        Add(T("Uitvoermap openen", "Open output folder"), () =>
            Process.Start(new ProcessStartInfo(folder) { UseShellExecute=true }), Directory.Exists(folder));
        menu.Items.Add(new Separator());
        Add(T("Rechten en mods…", "Permissions and mods…"), () => Run("guestDependencies"),!busy);
        Add(T("Modbibliotheek…", "Mod library…"), () => Run("guestLibrary"),!busy);
        return menu;
    }

    private async Task SmokeGuestToolbar(string output)
    {
        var old=(Width,Height,FontSize,settings.Language);
        try
        {
            foreach(var language in new[]{"nl","en"})
            {
                Run("language-"+language);
                Width=MinWidth;
                Height=MinHeight;
                FontSize=16;
                UpdateLayout();
                var start=ToolbarBuild.TranslatePoint(new Point(),this).X;
                var end=ToolbarBuilder.TranslatePoint(new Point(ToolbarBuilder.ActualWidth,0),this).X;
                if (start<end || ToolbarBuild.TranslatePoint(new Point(ToolbarBuild.ActualWidth,0),this).X>ActualWidth ||
                    !GuestCompileButton.IsVisible || !GuestPackageButton.IsVisible || !GuestReloadButton.IsVisible || NativeSourceContext.IsVisible ||
                    ToolbarValidate.IsVisible || ExportActionButton.IsVisible || !ModTestWorldButton.IsVisible ||
                    CreatePackageActions(guestWorkspace!).Items.Count!=7)
                    throw new InvalidOperationException($"Unexpected C++ toolbar layout ({language}, {end} to {start}).");
                if (BrowserDock.IsVisible || Grid.GetColumn(PreviewDock)!=2) throw new InvalidOperationException("Duplicate file list.");
                SetGuestSearch(true);
                if (!BrowserDock.IsVisible || Grid.GetColumn(PreviewDock)!=4) throw new InvalidOperationException("Search panel missing.");
                SetGuestSearch(false);
                await Capture(Path.Combine(output,"toolbar-"+language+".png"));
            }
        }
        finally
        {
            Run("language-"+old.Language);
            Width=old.Width;
            Height=old.Height;
            FontSize=old.FontSize;
        }
    }

    private async Task SaveGuestPackageAs()
    {
        try
        {
            if (guestCancellation!=null || project is null || guestWorkspace is null) return;
            var picker = new SaveFileDialog {
                Title=T("Modpakket opslaan als", "Save mod package as"), DefaultExt=".sly3mod",
                Filter="SafeHouse mod|*.sly3mod", FileName=project.Manifest["id"]+".sly3mod",
                OverwritePrompt=true, AddExtension=true
            };
            if (picker.ShowDialog(this)!=true) return;
            if (!string.Equals(Path.GetExtension(picker.FileName),".sly3mod",StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException(T("Kies een .sly3mod-bestand.", "Choose a .sly3mod file."));
            if (await BuildActiveGuest() is not { } result) return;
            await Task.Run(()=>CopyGuestPackage(result,picker.FileName));
            LogBuild(T("Pakket opgeslagen · ", "Package saved · ")+picker.FileName);
        }
        catch (Exception issue) { LogBuild(issue.Message,OutputLevel.Error); }
    }

    private static void CopyGuestPackage(GuestBuild.Result result,string destination)
    {
        var bytes=File.ReadAllBytes(result.Package);
        if (GuestWorkspace.Hash(bytes)!=result.Sha256)
            throw new InvalidDataException("Build output changed. Build the project again.");
        if (!Path.GetFullPath(destination).Equals(result.Package,StringComparison.OrdinalIgnoreCase))
            GuestWorkspace.Write(destination,bytes,true);
    }
}
