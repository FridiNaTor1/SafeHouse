using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Do not infer this from saved source/build paths, archives, or recent projects.
    private bool platformDeveloperMode;
    private string? lastModSource;

    private string PlatformBusyMessage => T("Stop de runtimebuild voordat je van werkruimte wisselt.",
        "Stop the runtime build before switching workspaces.");

    private bool CanOpenSource(string? file) =>
        file?.StartsWith(SdkHeaders.Prefix, StringComparison.Ordinal) == true
            ? IsGuestProject && SdkHeaders.Is(file)
            : platformDeveloperMode || (!IsCheckoutSource(file) && !IsRuntimeReference(file));

    private void TogglePlatformMode()
    {
        if (platformDeveloperMode) { LeavePlatformMode(); return; }
        if (IsGuestProject) return;
        lastModSource = sourcePath;
        platformDeveloperMode = true;
        RefreshPlatformMode();
        Log(T("Platform Developer actief. Je kunt de enginebron rechtstreeks wijzigen en de runtime bouwen.",
            "Platform Developer is active. You can edit engine source directly and build the runtime."));
        if (checkoutDocuments.FirstOrDefault(pair => pair.Value.Dirty).Key is { } pending)
            OpenText(pending);
    }

    private bool LeavePlatformMode()
    {
        if (!platformDeveloperMode) return true;
        if (nativeBuildCancellation is not null)
        {
            Log(PlatformBusyMessage, true);
            return false;
        }
        platformDeveloperMode = false;
        if (!CanOpenSource(sourcePath))
            sourcePath = lastModSource is { } path && project?.Entries.ContainsKey(path) == true
                ? path : PreferredScriptSource();
        // Keep unsaved buffers and undo stacks private until explicit re-entry. Closing
        // or relinking the checkout still requires confirmation before discarding them.
        foreach (var key in checkoutDocuments.Where(pair => !pair.Value.Dirty).Select(pair => pair.Key).ToArray())
            checkoutDocuments.Remove(key);
        if (helpChapter is "GadgetRuntime" or "Platform") helpChapter = "Gadgets";
        if (current != "scripts")
        {
            if (current != "docs")
            {
                loadingCode = true;
                try { SetCodeDocument(null, ""); }
                finally { loadingCode = false; }
            }
            ScriptTabItems.ItemsSource = null;
            ScriptFilesList.ItemsSource = null;
        }
        builtRuntime = null;
        builtRuntimeDependencies = null;
        nativeContextBuild = null;
        checkoutGeneration++;
        RefreshPlatformMode();
        if (checkoutDocuments.Count != 0)
            Log(T("Niet-opgeslagen enginebron blijft beschikbaar onder Platform Developer.",
                "Unsaved engine source is still available in Platform Developer."));
        return true;
    }

    private void RefreshPlatformMode()
    {
        UpdateTree();
        RefreshProjectOverview();
        if (current is "scripts" or "docs")
        {
            UseText(current == "scripts" ? sourcePath : null);
            RefreshBrowser();
        }
        else UpdateNativeSourceControls();
    }

    private void UpdatePlatformControls()
    {
        UpdateWorkspaceLabels();
        UpdateHudDesignerControls();
        LibraryMenu.Header = T("Modbibliotheek\u2026", "Mod library\u2026");
        LibraryTestMenu.Header = T("Test ge\u00efnstalleerde mods\u2026", "Test installed mods\u2026");
        BehaviorSamplesMenu.Header = T("C++-mod uit voorbeeld", "C++ mod from sample");
        JetpackGuestMenu.Header = T("Survey Jetpack importeren…", "Import Survey Jetpack…");
        SpeedCameraGuestMenu.Header = T("Dynamische beeldhoek (ingebouwd)…", "Speed camera (built-in)…");
        DashboardGuestMenu.Header = T("Jetpack + dashboard (twee mods)…", "Jetpack + dashboard (two mods)…");
        CoupeGuestMenu.Header = T("Canal Coupe importeren…", "Import Canal Coupe…");
        GuestSearchButton.Visibility = CompactSourceSearch && current=="scripts" ? Visibility.Visible : Visibility.Collapsed;
        GuestSearchButton.ToolTip=T("Zoeken in projectbestanden · Ctrl+F","Search project files · Ctrl+F");
        System.Windows.Automation.AutomationProperties.SetName(GuestSearchButton,(string)GuestSearchButton.ToolTip);
        DependenciesMenu.Header = DependenciesButton.ToolTip = T("Rechten en mods\u2026", "Permissions and mods\u2026");
        DependenciesButton.Content = T("Rechten en mods\u2026", "Permissions & mods\u2026");
        DependenciesMenu.IsEnabled = IsGuestProject;
        DependenciesButton.Visibility = IsGuestProject && current == "scripts" && sourcePath == GuestWorkspace.Manifest
            ? Visibility.Visible : Visibility.Collapsed;
        BuildToLibraryMenu.Header = T("Bouw en installeer in modbibliotheek…", "Build and install in mod library…");
        BuildToLibraryMenu.ToolTip = T("Bouw dit C++-project en controleer het pakket vóór installatie.",
            "Build this C++ project and review the package before installing.");
        BuildGuestMenu.Header = T("Bouwen", "Build");
        CancelGuestMenu.Header = T("Annuleer modbuild", "Cancel mod build");
        PlatformMenu.Header = platformDeveloperMode ? T("_Platform Developer · actief", "_Platform Developer · active")
            : checkoutDocuments.Count != 0 ? "_Platform Developer •" : "_Platform Developer";
        PlatformModeMenu.Header = platformDeveloperMode
            ? T("Terug naar modproject", "Return to mod project")
            : T("Enginebron inschakelen", "Enable engine source");
        PlatformModeMenu.IsEnabled = !IsGuestProject && nativeBuildCancellation is null;
        PlatformModeMenu.ToolTip = IsGuestProject
            ? T("Open een afzonderlijk SDK-project voor platformontwikkeling.", "Open a separate SDK project for platform work.")
            : T("Werk rechtstreeks in de SafeHouse-bronmap.", "Work directly in the SafeHouse source folder.");
        System.Windows.Controls.ToolTipService.SetShowOnDisabled(PlatformModeMenu, true);
        NativeOpenMenu.Header = T("Open enginebron…", "Open engine source…");
        NativeOpenMenu.Visibility = PlatformSeparator.Visibility = NativeConfigureMenu.Visibility =
            NativeBuildMenu.Visibility = NativeBuildSettingsMenu.Visibility = NativeTestMenu.Visibility =
            platformDeveloperMode ? Visibility.Visible : Visibility.Collapsed;
    }
}
