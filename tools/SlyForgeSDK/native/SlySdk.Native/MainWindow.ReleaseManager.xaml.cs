using Microsoft.Win32;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenReleaseManager()
    {
        try { CreateReleaseManager(T).ShowDialog(); }
        catch (Exception issue)
        {
            LogBuild(issue.Message, OutputLevel.Error);
            MessageBox.Show(this, issue.Message, T("Releasebeheer", "Release Manager"),
                MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private ReleaseManagerWindow CreateReleaseManager(Func<string,string,string> translate)
    {
        if (!IsGuestProject || project is not { } archive || guestWorkspace is not { } workspace)
            throw new InvalidOperationException(T("Open eerst een C- of C++-project.", "Open a C or C++ project first."));
        int session = projectSession;
        ProjectArchive CaptureSource()
        {
            if (session != projectSession || project != archive || workspace != guestWorkspace || diskConflict)
                throw new IOException(T("Het project is gewijzigd. Open Releasebeheer opnieuw.",
                    "The project changed. Reopen Release Manager."));
            if (guestCancellation != null || playtestRunning)
                throw new InvalidOperationException(T("Wacht tot de build of test is afgerond.", "Wait for the build or playtest to finish."));
            if (nativeWorldSession is { Dirty: true })
                throw new InvalidOperationException(T("Bewaar eerst je wijzigingen in de 3D-editor.",
                    "Save your 3D editor changes first."));
            if (HasUnsupportedGuestChanges) throw new InvalidOperationException(UnsupportedGuestChanges);
            workspace.CheckDisk();
            return CaptureProject();
        }

        void Check(ProjectArchive source)
        {
            if (!SameWorkingCopy(source, CaptureSource()))
                throw new IOException(T("De projectinhoud is gewijzigd. Open Releasebeheer opnieuw.",
                    "The project contents changed. Reopen Release Manager."));
        }

        ProjectArchive Edit(ProjectArchive source, string updated)
        {
            Check(source);
            OpenText(GuestWorkspace.Manifest);
            ApplyGuestDependencies(source.ReadText(GuestWorkspace.Manifest), updated);
            RefreshProjectOverview();
            return CaptureProject();
        }

        void Published(string path)
        {
            RecordPackageExport(path, archive);
            LogBuild(T("Lokale release gemaakt · ", "Local release created · ") + path);
        }

        return new ReleaseManagerWindow(this, translate, CaptureSource(), Check, Edit, Published,
            line => Dispatcher.InvokeAsync(() => LogBuild(line)));
    }
}

public partial class ReleaseManagerWindow : Window
{
    private sealed record Choice(string Label, string Version)
    {
        public override string ToString() => Label;
    }

    private readonly Func<string,string,string> T;
    private readonly Action<ProjectArchive> check;
    private readonly Func<ProjectArchive,string,ProjectArchive> edit;
    private readonly Action<string> published;
    private readonly Action<string> log;
    private readonly Stack<string> history = [];
    private ProjectArchive source;
    private ReleaseManager? release;
    private CancellationTokenSource? building;
    private bool busy;

    internal ReleaseManagerWindow(Window owner, Func<string,string,string> translate, ProjectArchive initial,
        Action<ProjectArchive> check, Func<ProjectArchive,string,ProjectArchive> edit, Action<string> published, Action<string> log)
    {
        T = translate;
        source = initial;
        this.check = check;
        this.edit = edit;
        this.published = published;
        this.log = log;
        InitializeComponent();
        Owner = owner;
        ShowActivated = owner.ShowActivated;
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        Title = T("Releasebeheer", "Release Manager");
        Heading.Text = source.Name;
        Summary.Text = $"{Title}   ·   {string.Join(" / ", source.Regions.Select(Region))}   ·   WebAssembly";
        ApplyVersion.Content = T("Toepassen", "Apply");
        UndoVersion.Content = T("Ongedaan maken", "Undo");
        Review.Content = T("Mods-map controleren…", "Check Mods folder…");
        Review.ToolTip = T("Bouw het pakket en vergelijk het met een lokale modbibliotheek. Deze controle wijzigt niets.",
            "Build the package and compare it with a local mod library. This check is read-only.");
        ToolTipService.SetShowOnDisabled(Review, true);
        NotesLabel.Text = T("Wat is er nieuw? (optioneel)", "What's new? (optional)");
        AutomationProperties.SetName(Notes, NotesLabel.Text);
        OutputHint.Text = T("Nieuwe lokale map met .sly3mod, SHA-256 en release.txt. Je bronnen blijven privé.",
            "New local folder with .sly3mod, SHA-256 and release.txt. Source files stay private.");
        Build.Content = T("Bouwen en controleren", "Build and verify");
        Export.Content = T("Lokaal exporteren…", "Export locally…");
        Reveal.Content = T("Map openen", "Open folder");
        AutomationProperties.SetName(Fingerprint, "SHA-256");
        AutomationProperties.SetName(Destination, T("Releasemap", "Release folder"));
        Closing += (_, args) => { args.Cancel = busy; building?.Cancel(); };
        KeyDown += (_, args) => { if (args.Key == Key.Escape && !VersionChoice.IsDropDownOpen) { args.Handled = true; Close(); } };
        ResetReview();
    }

    private static string Region(string region) => region == "Europe" ? "PAL" : region;

    private void ResetReview()
    {
        release = null;
        Receipt.Visibility = Target.Visibility = Visibility.Collapsed;
        var current = source.Version;
        var doc = GuestLibrary.Object(Encoding.UTF8.GetBytes(source.ReadText(GuestWorkspace.Manifest)), 6);
        if (!GuestLibrary.ValidVersion(current) || doc["version"]?.GetValue<string>() != current ||
            doc["id"]?.GetValue<string>() is not { } id || !GuestLibrary.ValidId(id) || id != source.Manifest["id"]?.ToString())
            throw new InvalidDataException(T("Controleer id en versie (x.y.z) in manifest.json.",
                "Check the id and version (x.y.z) in manifest.json."));
        ShowRequirements(GuestLibrary.ReadDependencies(doc), GuestLibrary.ReadPermissions(doc));
        VersionLabel.Text = T("Projectversie", "Project version") + "   ·   v" + current;
        AutomationProperties.SetName(VersionChoice, VersionLabel.Text);
        VersionChoice.Items.Clear();
        VersionChoice.Items.Add(new Choice(T("Huidige versie", "Current version"), current));
        foreach (var (index, label) in new[] { (2, "Patch"), (1, "Minor"), (0, "Major") })
        {
            try
            {
                string next = ReleaseManager.Bump(current, index);
                VersionChoice.Items.Add(new Choice(next.Length > 20 ? label : $"{label}   ·   {next}", next));
            }
            catch (InvalidDataException) { /* A carry can exceed the manifest's 64-character limit. */ }
        }
        VersionChoice.SelectedIndex = 0;
    }

    private void ShowRequirements(GuestLibrary.Dependency[] dependencies, string[] permissions)
    {
        DependencyLabel.Text = T("Vereiste mods", "Required mods") + $" ({dependencies.Length})";
        Requirements.Text = dependencies.Length == 0 ? T("Geen andere mods vereist.", "No other mods required.")
            : string.Join("\n", dependencies.Select(dep => $"{dep.Id}   ·   " +
                (dep.Version.Length == 0 ? T("elke versie", "any version") : dep.Version)));
        Permissions.Text = T("Gevraagde rechten", "Requested permissions") + "   ·   " + string.Join(", ", permissions);
        Diagnostics.Foreground = (Brush)FindResource("Muted");
        Diagnostics.Text = dependencies.Length == 0
            ? T("Na de build kun je controleren op conflicten met andere mods.",
                "After building, you can check for conflicts with other mods.")
            : T("Bibliotheek niet gecontroleerd. Installeer de vereiste mods afzonderlijk.",
                "Library unchecked. Install the required mods separately.");
    }

    private void Propose(object sender, SelectionChangedEventArgs args)
    {
        if (VersionChoice.SelectedItem is not Choice choice) return;
        PackageName.Text = $"{source.Manifest["id"]}-{choice.Version}.sly3mod";
        VersionHint.Text = VersionChoice.SelectedIndex > 0
            ? T("Toepassen wijzigt alleen de versie in de editor. Je kunt dit ongedaan maken.",
                "Apply changes only the version in the editor. You can undo this.")
            : T("De build gebruikt je huidige bewerkingen. Sla het project zelf op om ze te bewaren.",
                "The build uses your current edits. Save the project separately to keep them.");
        Message(VersionChoice.SelectedIndex > 0 ? T("Controleer de nieuwe versie en kies Toepassen.",
            "Review the new version and select Apply.") : release == null ?
            T("Bouw het pakket om de inhoud te controleren.", "Build the package to verify its contents.") :
            T("Pakket gecontroleerd.", "Package verified."));
        RefreshControls();
    }

    private void ChangeVersion(object sender, RoutedEventArgs args)
    {
        try
        {
            if (busy || VersionChoice.SelectedItem is not Choice choice) return;
            bool undo = sender == UndoVersion;
            if (undo ? history.Count == 0 : choice.Version == source.Version) return;
            string original = source.ReadText(GuestWorkspace.Manifest);
            string next = undo ? history.Peek() : ReleaseManager.EditVersion(original, source.Version, choice.Version);
            source = edit(source, next);
            if (undo) history.Pop(); else history.Push(original);
            ResetReview();
        }
        catch (Exception issue) { Message(issue.Message, "Failure"); }
    }

    private void RefreshControls()
    {
        bool pending = VersionChoice.SelectedIndex > 0;
        VersionChoice.IsEnabled = Notes.IsEnabled = !busy;
        ApplyVersion.IsEnabled = !busy && pending;
        UndoVersion.IsEnabled = !busy && history.Count > 0;
        Build.IsEnabled = !busy && !pending;
        Review.IsEnabled = Export.IsEnabled = !busy && !pending && release != null;
        Receipt.Visibility = release != null && !pending ? Visibility.Visible : Visibility.Collapsed;
        Done.IsEnabled = !busy || building != null;
        Done.Content = building != null ? T("Annuleren", "Cancel") : T("Sluiten", "Close");
        Progress.Visibility = busy ? Visibility.Visible : Visibility.Collapsed;
    }

    private void Message(string text, string tone = "Muted")
    {
        Feedback.Text = text;
        Feedback.Foreground = (Brush)FindResource(tone);
        StatusScroll.ScrollToTop();
    }

    private async Task Run(string message, Func<Task> operation)
    {
        if (busy) return;
        busy = true;
        RefreshControls();
        Message(message);
        try { await operation(); }
        catch (OperationCanceledException) { Message(T("Geannuleerd of time-out.", "Cancelled or timed out."), "Warning"); }
        catch (Exception error) { Message(error.Message, "Failure"); log(error.Message); }
        finally
        {
            building?.Dispose();
            building = null;
            busy = false;
            RefreshControls();
        }
    }

    internal async Task Compile()
    {
        if (!Build.IsEnabled) return;
        release = null;
        Target.Visibility = Visibility.Collapsed;
        building = new CancellationTokenSource();
        var token = building.Token;
        await Run(T("Bezig met bouwen en controleren…", "Building and verifying…"), async () =>
        {
            check(source);
            var result = await Task.Run(() => ReleaseManager.Build(source, token, log), token);
            token.ThrowIfCancellationRequested();
            check(result.Source);
            ShowRequirements(result.Info.Dependencies, result.Info.Permissions);
            HashLabel.Text = $"SHA-256   ·   {result.Package.Length / 1024d:N1} KiB   ·   ABI {result.Info.Abi}";
            Fingerprint.Text = result.Hash;
            release = result;
            Message(T("Pakket gecontroleerd. Bekijk de vereiste mods en rechten vóór export.",
                "Package verified. Review required mods and permissions before export."), "Good");
        });
        if (release != null) Page.ScrollToEnd();
    }

    internal async Task Assess(string folder)
    {
        if (release is not { } result || !Review.IsEnabled) return;
        Diagnostics.Text = "";
        await Run(T("Bibliotheek controleren…", "Checking library…"), async () =>
        {
            check(result.Source);
            var reviewed = await Task.Run(() => GuestLibrary.AssessForInstall(result.Info, folder));
            var ok = reviewed.Diagnostics.Length == 0;
            Diagnostics.Foreground = (Brush)FindResource(ok ? "Good" : "Warning");
            Diagnostics.Text = folder + "\n" + (ok ? T("Geen conflicten gevonden.", "No conflicts found.")
                : string.Join("\n", reviewed.Diagnostics.Select(Describe)));
            Message(T("Alleen deze lokale bibliotheek is gecontroleerd. Er zijn geen rechten toegekend.",
                "Only this local library was checked. No permissions were granted."));
            Diagnostics.BringIntoView();
        });
    }

    private string Describe(GuestLibrary.Issue issue) => $"{Region(issue.Region)} · {issue.Id} · " + (issue.Code switch
    {
        "missing" => T("ontbreekt", "missing"),
        "version" => T("vereist ", "requires ") + issue.Detail,
        "approval" => T("afzonderlijke toestemming nodig", "requires separate approval"),
        "region" => T("regio niet ondersteund", "unsupported region"),
        "provider" => T("biedt geen service aan", "does not provide a service"),
        "cycle" => T("cirkel in afhankelijkheden ", "dependency cycle ") + issue.Detail,
        "dependencies" => T("te veel afhankelijkheden", "too many dependencies"),
        "conflict" => T("conflict met ", "conflict with ") + issue.Detail,
        _ => issue.Code
    });

    internal async Task Publish(string folder)
    {
        if (release is not { } result || !Export.IsEnabled) return;
        var notes = Notes.Text;
        await Run(T("Releasebestanden schrijven…", "Writing release files…"), async () =>
        {
            check(result.Source);
            string path = await Task.Run(() => result.Export(folder, notes, T,
                () => Dispatcher.Invoke(() => check(result.Source))));
            Destination.Text = Path.GetDirectoryName(path)!;
            Target.Visibility = Visibility.Visible;
            published(path);
            Message(T("Lokale release gemaakt. Er is niets geüpload.", "Local release created. Nothing was uploaded."), "Good");
            Page.ScrollToEnd();
        });
    }

    private async void BuildClick(object sender, RoutedEventArgs args) => await Compile();

    private async void ReviewClick(object sender, RoutedEventArgs args)
    {
        var picker = new OpenFolderDialog { Title = T("Kies de lokale Mods-map", "Choose the local Mods folder") };
        if (picker.ShowDialog(this) == true) await Assess(picker.FolderName);
    }

    private async void ExportClick(object sender, RoutedEventArgs args)
    {
        var picker = new OpenFolderDialog { Title = T("Kies de bovenliggende map voor ", "Choose a parent folder for ") + release?.Stem };
        if (picker.ShowDialog(this) == true) await Publish(picker.FolderName);
    }

    private void RevealClick(object sender, RoutedEventArgs args)
    {
        try
        {
            if (!Directory.Exists(Destination.Text)) throw new DirectoryNotFoundException(Destination.Text);
            Process.Start(new ProcessStartInfo(Destination.Text) { UseShellExecute = true });
        }
        catch (Exception issue) { Message(issue.Message, "Failure"); }
    }

    private void Dismiss(object sender, RoutedEventArgs args)
    {
        if (building != null) building.Cancel();
        else if (!busy) Close();
    }
}
