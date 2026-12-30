using System.IO;
using System.IO.Compression;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Called before ProjectDisk.Open can offer to unpack a guest project.
    // Read just the ZIP directory here. LogicProject.Read still validates
    // the whole archive, schema and editable content before opening it.
    private bool TryOpenLogicProject(string file)
    {
        if (!Path.GetExtension(file).Equals(".slyn", StringComparison.OrdinalIgnoreCase)) return false;
        using (var stream = File.OpenRead(file))
        {
            if (stream.Length > 512L*1024*1024) return false;
            using var zip = new ZipArchive(stream, ZipArchiveMode.Read);
            if (!zip.Entries.Any(e => e.FullName == LogicDocument.Entry ||
                e.FullName.EndsWith("/" + LogicDocument.Entry, StringComparison.Ordinal))) return false;
        }
        OpenLogicStudio(Path.GetFullPath(file));
        return true;
    }

    private void OpenLogicStudio(string? requested = null)
    {
        if (guestCancellation != null || playtestRunning)
        {
            LogBuild(T("Wacht tot de build of speltest klaar is.", "Wait for the build or playtest to finish."), OutputLevel.Warning);
            return;
        }
        var game = activeInstallation == null ? null : SafeHouseInstallations.GuestRuntime(activeInstallation);
        var view = CreateLogicStudio(game, settings.Language != "en");
        view.Saved = path =>
        {
            RegisterRecent(path, view.CurrentFile?.Archive.Name ?? view.Document.Name);
            RecentProjects.ItemsSource = settings.Recent.ToArray();
        };
        if (requested != null) view.LoadFile(requested);
        MainWindow.WithAssistant(view);
        if (view.VehicleProject is { } vehicle) OpenLogicVehicle(vehicle);
        else view.OpenConfirmedDonor?.Invoke();
    }

    private LogicStudioWindow CreateLogicStudio(SafeHouseInstallations.Installation? game, bool nl,
        LogicTestSession? smoke = null)
    {
        var edition = game == null || !File.Exists(game.RuntimePath) ? null : game.Region == "Europe" ? "PAL" : game.Region;
        LogicStudioWindow? view = null;
        view = new LogicStudioWindow(this, nl, edition,
            (doc, path, report, review) => review ? ReviewLogicPackage(view!, doc, nl, game?.Region, report) :
                RunVisualProject(view!, game, new(doc.Name, nl ? "Mod geëxporteerd" : "Mod exported",
                true, (temp, _, log, token) => LogicProject.Build(temp, doc, nl, log, token),
                smoke == null ? null : GuestWorkspace.Hash(doc.Encode())), path, report, smoke),
            () => BuildLogicModel(view!, nl), file =>
            {
                if (SameProject(projectPath, file))
                    throw new IOException(T("Dit project is ook open in Studio. Sla een kopie op.",
                        "This project is also open in Studio. Save a copy."));
            });
        return view;
    }

    private async Task<string> ReviewLogicPackage(LogicStudioWindow owner, LogicDocument doc, bool dutch,
        string? region, Action<string> report)
    {
        string Translate(string nl, string en) => dutch ? nl : en;
        if (playtestRunning || guestCancellation != null)
            throw new InvalidOperationException(Translate("Er is al een test of build actief.", "A playtest or build is already active."));
        var temp = Directory.CreateTempSubdirectory("slyforge-logic-review-");
        try
        {
            GuestBuild.Result build;
            using (var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(3)))
                build = await Task.Run(() => LogicProject.Build(temp, doc, dutch,
                    line => Dispatcher.InvokeAsync(() => LogBuild(line)), timeout.Token));

            var smoke = IsSmokeTest();
            var folder = smoke ? temp.CreateSubdirectory("Mods").FullName : guestModsFolder;
            var sources = smoke ? null : new ModLibrarySources(activeInstallation, installedGames, settings.GameManifest,
                settings.GameExecutable, Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                SafeHouseInstallations.PairedRoot);
            report(Translate("Controleer het pakket en de rechten in SafeHouse.", "Review the package and permissions in SafeHouse."));
            var dialog = new GuestLibraryWindow(owner, Translate, region ?? activeInstallation?.Region, folder,
                canLaunch: false, build: build, sources: sources);
            // The library owns this decision. Keep the verified package alive throughout the modal review.
            dialog.ShowDialog();
            if (!smoke) guestModsFolder = dialog.ManualFolder;
            if (dialog.ReviewResult == 1)
                throw new InvalidDataException(Translate("De modbibliotheek kon de controle niet afronden.",
                    "The mod library could not finish the review."));
            return Translate("Modbibliotheek gesloten.", "Mod library closed.");
        }
        finally
        {
            try { temp.Delete(true); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            { LogBuild(ex.Message, OutputLevel.Warning); }
        }
    }

    internal (ModelBuilderDocument Source, byte[] Glb)? BuildLogicModel(LogicStudioWindow owner, bool nl,
        ModelBuilderDocument? basis = null, Action<byte[]>? check = null)
    {
        var window = new ModelBuilderWindow(basis ?? ModelBuilderDocument.Blank(!nl), !nl, ReadEditPng, false)
        {
            Owner = owner, Icon = Icon, FontSize = FontSize, FontFamily = FontFamily,
            ReadLibrary = ReadModelBuilderLibrary, ReadSlyReference = LoadModelBuilderSlyReference,
            ReadModTextures = ModPngLibrary, ValidateProjectModel = check ?? (bytes => owner.CheckNewModel(bytes))
        };
        window.PlaceInScene.Visibility = Visibility.Collapsed;
        window.SaveModel.Content = nl ? "Toevoegen aan Logica" : "Add to Logic";
        window.SaveModel.ToolTip = nl ? "Plaats het model als een nieuw object." : "Place the model as a new object.";
        if (basis != null)
        {
            window.SaveModel.Content = nl ? "Model toepassen" : "Apply model";
            window.SaveModel.ToolTip = nl ? "Pas alleen deze plaatsing aan." : "Change only this placement.";
        }
        if (MainWindow.WithAssistant(window) != true || window.SavedGlb is not { } glb || window.SavedDocument is not { } model)
            return null;
        return (model, glb);
    }
}
