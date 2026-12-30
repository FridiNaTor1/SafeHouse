using Microsoft.Win32;
using System.IO;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task OpenGadgetSample(GadgetSamples.Sample sample)
    {
        if (activeInstallation is not { } game || game.Region != sample.Region)
            throw new InvalidOperationException(T("Selecteer de spelregio van dit voorbeeld en open de bibliotheek opnieuw.",
                "Select the sample's game region and reopen the library."));
        var picker = new SaveFileDialog
        {
            Title = T("Maak een eigen kopie in een nieuw bestand", "Create a copy in a new file"),
            Filter = "SlyForge|*.slyn", DefaultExt = ".slyn", AddExtension = true,
            FileName = sample.FileName, OverwritePrompt = false
        };
        if (picker.ShowDialog(this) != true) return;
        var file = Path.GetFullPath(picker.FileName);
        ProjectDisk.CheckDestination(file);
        if (File.Exists(file))
            throw new IOException(T("Kies een nieuwe bestandsnaam om je bestaande project te behouden.",
                "Choose a new file name to keep your existing project."));
        if (!ConfirmClose() || !LeavePlatformMode() || activeInstallation != game) return;
        var archive = GadgetSamples.Create(sample, Environment.UserName);
        archive.SaveChecked(file, null);
        Open(file);
        var opened = project;
        await Dispatcher.Yield(DispatcherPriority.Loaded);
        if (opened == null || opened != project || game != activeInstallation || projectPath != file) return;
        ShowGadgetTuning(opened, game, [sample.Source]);
        if (modified && project == opened && projectPath == file) Save(false);
    }

    private async Task SmokeGadgetSamples(string output)
    {
        var editions = installedGames.DistinctBy(game => game.Region).ToArray();
        if (editions.Length == 0) throw new InvalidDataException("A linked Sly 3 installation is required.");
        foreach (var game in editions)
            await GadgetSamplesSmoke.RunAsync(game, output, CancellationToken.None);
        File.WriteAllText(Path.Combine(output, "gadget-samples-ok.txt"),
            string.Join(Environment.NewLine, editions.Select(game => game.Region)));
    }
}
