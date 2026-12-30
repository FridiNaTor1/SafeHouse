using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Choice = SlySdk.Native.RigSourcePicker.Choice;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal void RememberMotionProject(ProjectDisk disk)
    {
        RegisterRecent(disk.PathName, disk.Archive.Name);
        RecentProjects.ItemsSource = settings.Recent.ToArray();
    }

    private async Task<LevelMotions?> ResolveMotionCatalogSource(Game game, Actor actor, string label,
        MotionProject.Binding binding, CancellationToken token)
    {
        if (actor.OutfitId != null) return null;
        // A clip opened from the mesh browser may use a catalog rig with embedded animations.
        // Match only the current installation's local catalog. Never take a path from the archive.
        var catalog = game.Region == "Europe" ? ReadPalModelCatalog(PalWorldCodes(game))
            : ReadUsaCharacterPreviews(game,[actor]);
        foreach (var model in catalog.Where(m => m.CatalogTarget == actor.Identity))
        {
            token.ThrowIfCancellationRequested();
            try
            {
                var bytes = ReadPortableModel(model);
                if (MotionProject.Hash(bytes) != binding.ModelHash) continue;
                var cache = characterCacheRoot;
                var level = await Task.Run(() => LevelMotions.Open(game,actor,bytes,
                    GltfRig.Read(new MemoryStream(bytes,false)),label,cache,token),token);
                if (level?.ProjectIdentity() == binding) return level;
            }
            catch (Exception ex) when (IsCharacterPreviewFailure(ex)) { /* Try the local level pose below. */ }
        }
        return null;
    }

    private static Actor? ExactMotionActor(Game game, MotionProject.Binding binding)
    {
        if (game.Region != binding.Region ||
            game.Worlds.FirstOrDefault(w => w.Record == binding.WorldRecord && w.Code == binding.World) is not { } world)
            return null;
        var actor = SafeHouseCharacterIndex.Read(game with { Worlds = [world] }).SingleOrDefault(a =>
            a.Group == binding.Group && a.GroupIndex == binding.GroupIndex && a.Oid == binding.Oid &&
            a.ClassId == binding.ClassId && a.Part.Replace('\\','/') == binding.Part);
        if (actor == null || binding.Outfit is int outfit && !actor.Outfits.Contains(outfit)) return null;
        var path = Path.GetFullPath(Path.Combine(game.DataDirectory, actor.Part));
        if (!Path.GetRelativePath(game.DataDirectory,path).StartsWith("Worlds" + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase)) return null;
        var actual = LevelMotionSource.Capture(path,actor.Oid,actor.ClassId);
        return actual.ActorHash == binding.ActorHash && actual.Fingerprint == binding.ContainerHash
            ? actor with { OutfitId = binding.Outfit } : null;
    }

    private async Task<RigSession> LoadMotionSession(ProjectDisk disk, MotionProject project,
        IReadOnlyList<Game> games, CancellationToken token)
    {
        var binding = project.Source;
        foreach (var game in games.Where(g => g.Region == binding.Region))
        {
            token.ThrowIfCancellationRequested();
            Actor? actor;
            try { actor = await Task.Run(() => ExactMotionActor(game,binding),token); }
            catch (Exception ex) when (IsCharacterPreviewFailure(ex)) { continue; }
            if (actor == null) continue;
            token.ThrowIfCancellationRequested();
            var choice = new Choice(CharacterRigItem([actor]),game,actor,project.Clips[0].Offset);
            var editor = await PrepareRigSession(choice,token,binding);
            try
            {
                await editor.RestoreMotionProject(disk,project,token);
                return new(editor,choice,null);
            }
            catch
            {
                editor.CloseWithoutCommit();
                throw;
            }
        }
        throw new InvalidDataException(T(
            "De exacte spelbron ontbreekt of is gewijzigd. Kies de oorspronkelijke installatiemap met extraction_manifest.json.",
            "The exact game source is missing or changed. Select the original installation folder containing extraction_manifest.json."));
    }

    // Keep the underlying project intact while the modal workshop owns this independent file.
    // Retry is scoped to this opening and does not change the default game or its profile.
    private sealed class MotionResumeDialog : Window
    {
        internal readonly TextBlock Message = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0,14,0,14) };
        internal readonly Button Browse = new() { Visibility = Visibility.Collapsed };
        internal readonly Button Cancel = new() { IsCancel = true };
        internal bool Failed { get; set; }
    }

    private bool TryOpenMotionProject(ProjectDisk disk)
    {
        if (!MotionProject.Handles(disk.Archive)) return false;
        PauseRigPlayback();
        nativeMotionWorkshopTicket++;
        var view = new MotionResumeDialog
        {
            Owner = this, Icon = Icon, Title = T("Animatieproject openen","Open animation project"),
            Background = Background, Foreground = Foreground, ShowInTaskbar = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(540,SystemParameters.WorkArea.Width-24),
            MaxHeight = Math.Max(240,SystemParameters.WorkArea.Height-32), SizeToContent = SizeToContent.Height
        };
        var body = new DockPanel { Margin = new Thickness(20) };
        var heading = new TextBlock { Text = disk.Archive.Name, TextWrapping = TextWrapping.Wrap,
            FontWeight = FontWeights.SemiBold, FontSize = 17 };
        view.Browse.Content = T("Spelmap kiezen…","Locate game…");
        view.Cancel.Content = T("Annuleren","Cancel");
        var actions = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right };
        actions.Children.Add(view.Browse);
        actions.Children.Add(view.Cancel);
        DockPanel.SetDock(actions, Dock.Bottom);
        body.Children.Add(actions);
        var text = new StackPanel();
        text.Children.Add(heading);
        text.Children.Add(view.Message);
        body.Children.Add(new ScrollViewer { Content = text, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        view.Content = body;
        using var request = new CancellationTokenSource();
        var token = request.Token;
        MotionProject? project = null;
        RigSession? session = null;
        view.Closed += (_,_) => request.Cancel();
        view.Loaded += async (_,_) => await Attempt(null);
        view.Browse.Click += async (_,_) =>
        {
            var picker = new OpenFolderDialog { Title = T("Kies de map met extraction_manifest.json",
                "Select the folder containing extraction_manifest.json") };
            if (picker.ShowDialog(view) == true) await Attempt(picker.FolderName);
        };

        async Task Attempt(string? folder)
        {
            view.Failed = false;
            view.Browse.Visibility = Visibility.Collapsed;
            view.Message.Text = T("Spelbron en animaties controleren…","Checking game source and animations…");
            try
            {
                project ??= await Task.Run(() => MotionProject.Read(disk),token);
                token.ThrowIfCancellationRequested();
                var source = project.Source;
                heading.Text = $"{disk.Archive.Name}  ·  {source.Region}  ·  {source.World}  ·  OID {source.Oid}";
                var games = folder == null ? installedGames.ToArray() :
                    [SafeHouseInstallations.Parse(Path.Combine(folder,"extraction_manifest.json"))];
                var ready = await LoadMotionSession(disk,project,games,token);
                if (token.IsCancellationRequested) { ready.Editor.CloseWithoutCommit(); return; }
                session = ready;
                view.DialogResult = true;
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { }
            catch (Exception issue) when (issue is not OutOfMemoryException)
            {
                if (token.IsCancellationRequested) return;
                view.Message.Text = T("Kan dit project niet hervatten. ","Cannot resume this project. ") +
                    issue.Message + T("\n\nHet bestand blijft ongewijzigd.","\n\nThe file remains unchanged.");
                view.Browse.Visibility = project == null ? Visibility.Collapsed : Visibility.Visible;
                view.Cancel.Content = T("Sluiten","Close");
                view.Failed = true;
            }
        }

        if (view.ShowDialog() == true && session != null)
        {
            RememberMotionProject(disk);
            RunRigSession(session);
        }
        return true;
    }
}
