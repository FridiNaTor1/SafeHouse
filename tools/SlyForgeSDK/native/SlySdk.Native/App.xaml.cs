using System.IO;
using System.Windows;

namespace SlySdk.Native;

/// <summary>
/// Interaction logic for App.xaml
/// </summary>
public partial class App : Application
{
    protected override void OnStartup(StartupEventArgs e)
    {
        var args = e.Args;
#if !SLY_REVIEW
        if (args.FirstOrDefault() == "--studio-mcp")
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            Shutdown(StudioMcpStdio.Run(args));
            return;
        }
#endif
        if (args.FirstOrDefault() is not ("--review-mod" or "--review-library"))
        {
#if SLY_REVIEW
            Shutdown(1);
#else
            // Opt in before WPF creates its first presentation source on an isolated test desktop.
            if (args.Contains("--smoke-rig-v1") && args.Contains("--wpf-software"))
                System.Windows.Media.RenderOptions.ProcessRenderMode = System.Windows.Interop.RenderMode.SoftwareOnly;
            StartupUri = new Uri("MainWindow.xaml", UriKind.Relative);
            base.OnStartup(e);
#endif
            return;
        }

        // The launcher waits for this review only, never for a project editor to close.
        ShutdownMode = ShutdownMode.OnExplicitShutdown;
        base.OnStartup(e);
        bool import = args[0] == "--review-mod";
        if (import ? args.Length != 4 : args.Length is not (3 or 4)) { Shutdown(1); return; }
        string folder = args[import ? 2 : 1], region = args[import ? 3 : 2];
        string? file = import ? args[1] : null;
        string? id = import ? null : args.ElementAtOrDefault(3);
        if (!Path.IsPathFullyQualified(folder) || !string.Equals(Path.GetFileName(Path.TrimEndingDirectorySeparator(folder)),
                "Mods", StringComparison.OrdinalIgnoreCase) || region is not ("Europe" or "USA") ||
            (file != null && !Path.IsPathFullyQualified(file)) || (id != null && !GuestLibrary.ValidId(id)))
        {
            Shutdown(1);
            return;
        }
#if SLY_REVIEW
        var english = System.Globalization.CultureInfo.CurrentUICulture.TwoLetterISOLanguageName != "nl";
#else
        var preferences = new PreferencesStore(SafeHouseInstallations.StudioData);
        var english = preferences.Load(out _).Language == "en";
#endif
        var dialog = new GuestLibraryWindow(null, (nl,en) => english ? en : nl, region, canLaunch: false);
        dialog.Loaded += async (_, _) => await dialog.LoadFromLauncher(folder, file, id);
        dialog.ShowDialog();
        Shutdown(dialog.ReviewResult);
    }
}
