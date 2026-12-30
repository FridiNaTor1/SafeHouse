using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Installation = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal sealed partial class LevelAtmosphereWindow
{
    private Installation? photoGame;
    private byte[]? photoMap, displayedProfile;
    private BitmapSource? neutralFrame, currentFrame;
    private CancellationTokenSource? photoRequest;
    private readonly SemaphoreSlim renderSlot = new(1,1);
    private Task pendingPhoto = Task.CompletedTask;
    private bool originalShown, previewClosed;

    private void SetUpPreview(Installation? game, byte[]? map, BitmapSource? cached)
    {
        photoGame = game == null ? null : SafeHouseInstallations.GuestRuntime(game);
        photoMap = map;
        PreviewTitle.Text = T("In de game","In game") + (generated ? "" : "  ·  " + world.Code);
        RenderPhoto.Content = T("Vernieuwen","Refresh");
        ComparePhoto.Content = T("Origineel","Original");
        OpenPhoto.Content = T("Vergroten","Enlarge");
        AutoPhoto.Content = T("Automatisch","Auto");
        AutoPhoto.ToolTip = T("Vernieuw na het aanpassen van een instelling.",
            "Refresh after you finish adjusting a setting.");
        AutomationProperties.SetName(LevelPhoto,PreviewTitle.Text);
        if (!generated && cached != null)
        {
            neutralFrame = cached;
            ShowFrame(cached);
        }
        if (photoGame == null || !File.Exists(photoGame.RuntimePath) || (generated && map == null))
        {
            PreviewControls.Visibility = Visibility.Collapsed;
            PreviewExplanation.Text = T("Koppel je Sly 3-installatie in Instellingen voor een opname uit dit level.",
                "Connect your copy of Sly 3 in Settings to capture this level.");
            photoGame = null;
            return;
        }
        Loaded += (_,_) => QueuePreview(immediate:true);
        Closed += (_,_) =>
        {
            previewClosed = true;
            photoRequest?.Cancel();
        };
        RenderPhoto.Click += (_,_) => QueuePreview(immediate:true,refresh:true);
        ComparePhoto.Click += (_,_) =>
        {
            originalShown = !originalShown;
            ComparePhoto.Content = originalShown ? T("Mijn versie","My edits") : T("Origineel","Original");
            QueuePreview(immediate:true);
        };
        AutoPhoto.Checked += (_,_) => QueuePreview(immediate:true);
        AutoPhoto.Unchecked += (_,_) => QueuePreview();
        LevelPhoto.MouseLeftButtonUp += (_,_) => EnlargePhoto();
        OpenPhoto.Click += (_,_) => EnlargePhoto();
    }

    private void ShowFrame(BitmapSource image)
    {
        LevelPhoto.Source = image;
        LevelPhoto.Cursor = Cursors.Hand;
        LevelPhoto.ToolTip = OpenPhoto.Content;
        OpenPhoto.IsEnabled = true;
    }

    private void EnlargePhoto()
    {
        if (LevelPhoto.Source is not BitmapSource frame) return;
        var view = new Window
        {
            Title = Title + " · " + PreviewTitle.Text, Owner = this, ShowInTaskbar = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(1220,SystemParameters.WorkArea.Width-24),
            Height = Math.Min(764,SystemParameters.WorkArea.Height-28),
            Background = Brushes.Black, Content = new Image { Source = frame, Stretch = Stretch.Uniform }
        };
        view.PreviewKeyDown += (_,e) => { if (e.Key == Key.Escape) view.Close(); };
        view.ShowDialog();
    }

    private void QueuePreview(bool immediate = false, bool refresh = false)
    {
        if (!IsLoaded || previewClosed || photoGame == null) return;
        photoRequest?.Cancel();
        photoRequest = null;
        PreviewProgress.Visibility = Visibility.Collapsed;
        RenderPhoto.IsEnabled = originalShown || ApplyProfile.IsEnabled;
        if (!RenderPhoto.IsEnabled)
        {
            PreviewExplanation.Text = T("Corrigeer de invoer om de opname te vernieuwen.",
                "Fix the highlighted settings to refresh the capture.");
            return;
        }
        try
        {
            var profile = originalShown ? null : Snapshot();
            var known = profile == null ? neutralFrame :
                LevelAtmosphere.Same(displayedProfile,profile) ? currentFrame : null;
            if (!refresh && known != null)
            {
                ShowFrame(known);
                PhotoReady(profile);
                return;
            }
            if (!immediate && AutoPhoto.IsChecked != true)
            {
                PreviewExplanation.Text = T("Klik op Vernieuwen om je wijzigingen te zien.",
                    "Click Refresh to see your changes.");
                return;
            }
            PreviewExplanation.Text = LevelPhoto.Source == null
                ? T("Level laden…","Loading level…")
                : T("Nieuwe opname laden…","Updating capture…");
            PreviewProgress.Visibility = Visibility.Visible;
            var request = new CancellationTokenSource();
            photoRequest = request;
            pendingPhoto = CaptureAsync(photoGame,profile,request,immediate);
        }
        catch (Exception ex) { PhotoError(ex); }
    }

    private void PhotoReady(byte[]? profile)
    {
        PreviewExplanation.ToolTip = null;
        PreviewExplanation.Text = profile == null
            ? T("Originele omgeving · SafeHouse","Original environment · SafeHouse")
            : T("Met jouw instellingen · SafeHouse","Your settings · SafeHouse");
    }

    private void PhotoError(Exception ex)
    {
        PreviewExplanation.Text = LevelPhoto.Source == null
            ? T("Opname mislukt. Controleer je level en probeer opnieuw.",
                "Capture failed. Check your level and try again.")
            : T("Opname mislukt. Je ziet de vorige versie.",
                "Capture failed. The previous frame is still shown.");
        PreviewExplanation.ToolTip = ex.Message;
    }

    // One capture at a time. Dragging a control coalesces changes, and a
    // cancelled process exits before the next request can use the GPU.
    private async Task CaptureAsync(Installation game,byte[]? profile,CancellationTokenSource request,bool immediate)
    {
        var token = request.Token;
        try
        {
            if (!immediate) await Task.Delay(900,token);
            await renderSlot.WaitAsync(token);
            BitmapSource frame;
            try
            {
                var layout = photoMap;
                frame = await Task.Run(async () =>
                {
                    ProjectArchive.LevelPackage? level = null;
                    if (layout != null)
                    {
                        var archive = ProjectArchive.Create("Level Preview","SlyForge","Environment preview");
                        archive.Manifest["category"] = "world";
                        archive.Manifest["regions"] = new JsonArray("Europe","USA");
                        archive.Entries[LevelDesign.Entry] = layout;
                        LevelAtmosphere.Store(archive,profile);
                        level = archive.BuildLevelPackage(dutch);
                    }
                    return await SafeHouseWorldPreview.Render(game,world,token,
                        atmosphere:level == null ? profile : null,level:level);
                },token);
            }
            finally { renderSlot.Release(); }
            token.ThrowIfCancellationRequested();
            if (photoRequest != request || previewClosed) return;
            if (profile == null) neutralFrame = frame;
            else { currentFrame = frame; displayedProfile = profile; }
            ShowFrame(frame);
            PhotoReady(profile);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception ex) { if (photoRequest == request && !previewClosed) PhotoError(ex); }
        finally
        {
            if (photoRequest == request)
            {
                photoRequest = null;
                PreviewProgress.Visibility = Visibility.Collapsed;
            }
            request.Dispose();
        }
    }
}
