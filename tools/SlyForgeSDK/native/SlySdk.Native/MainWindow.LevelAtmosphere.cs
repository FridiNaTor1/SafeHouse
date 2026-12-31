using System.IO;
using System.Windows;
using System.Windows.Controls;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;
using AtmosphereStore = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Button? environmentButton;
    private bool launchDesignedLevel;
    private bool PlayDesignedLevel => HasDesignedLevel && (launchDesignedLevel || activeWorld == null);

    private void UpdateEnvironmentAction()
    {
        if (!ready || WorldViewTabs == null) return;
        if (environmentButton == null)
        {
            environmentButton=new Button { Margin=new Thickness(0,0,4,0), Padding=new Thickness(6,3,6,3) };
            environmentButton.Click += (_,_) => EditEnvironment(this);
            WorldViewTabs.Children.Insert(WorldViewTabs.Children.IndexOf(WorldEditorTools),environmentButton);
        }
        environmentButton.Content=T("Water en licht…","Water and lighting…");
        environmentButton.ToolTip=T("Pas de omgeving aan en kies ‘Toepassen en spelen’ om het resultaat te bekijken.",
            "Edit the environment and choose Apply and play to see the result.");
        environmentButton.IsEnabled=CanEditEnvironment;
    }

    private bool CanEditEnvironment => activeWorld is { Code: not ("dvd_menu" or "sampler_menu") } &&
        activeInstallation != null && !playtestRunning && guestCancellation == null && !preparingEditorPlay &&
        !savingNativeWorld && !buildingWorldMod && !environmentDialogOpen && !closingNativeWorld &&
        nativeWorldSession is not { Ready:false };

    private async void EditEnvironment(Window owner)
    {
        if (!CanEditEnvironment || activeInstallation is not { } game || activeWorld is not { } world) return;
        environmentDialogOpen=true;
        UpdateEnvironmentAction();
        try { await OpenEnvironment(owner,game,world,nativeWorldSession); }
        catch (OperationCanceledException) { }
        catch (Exception issue)
        {
            LogBuild(issue.Message,OutputLevel.Error);
            if (!closingNativeWorld && IsVisible)
                MessageBox.Show(this,issue.Message,T("Water en licht","Water and lighting"),MessageBoxButton.OK,MessageBoxImage.Warning);
        }
        finally
        {
            environmentDialogOpen=false;
            UpdateEnvironmentAction();
        }
    }

    private async Task OpenEnvironment(Window owner,Game game,World world,NativeWorldSession? session,
        Action<LevelAtmosphereWindow>? opened=null)
    {
        var originalSession=projectSession;
        bool live=session!=null && await EnvironmentLinkReady(session);
        var bounds=live ? await DetectWater(session!) : null;
        void RequireSameLevel()
        {
            if (session!=null) CheckEnvironmentSession(session);
            if (game!=activeInstallation || world!=activeWorld || session!=nativeWorldSession ||
                projectSession!=originalSession || !owner.IsVisible || closingNativeWorld)
                throw new OperationCanceledException();
            if (playtestRunning || savingNativeWorld || buildingWorldMod || guestCancellation!=null)
                throw new InvalidOperationException(EnvironmentConflict);
        }
        RequireSameLevel();
        SyncNativeAtmosphere();
        originalSession=projectSession;
        var input=project;
        var prior=AtmosphereStore.LoadAtmosphere(input,game,world);
        bool applied=false;
        void ValidateTarget()
        {
            RequireSameLevel();
            if (project!=input || !LevelAtmosphere.Same(prior,AtmosphereStore.LoadAtmosphere(project,game,world)))
                throw new InvalidOperationException(EnvironmentConflict);
            if (project!=null && !project.Regions.Contains(game.Region))
                throw new InvalidOperationException(T("Kies eerst de juiste game-editie voor dit project.",
                    "Select this project's game edition first."));
        }
        var scope=GameLabel(game)+" · "+world.Code+" · "+world.Record+"\n"+
            T("Alleen dit level. Bewaar je project na toepassen.","Only this level. Save the project after applying.");
        if (live) scope+=T(" Je selectie en camera blijven staan."," Selection and camera stay in place.");
        else if (session!=null)
            scope+=T(" Deze oudere 3D-editor opent het level opnieuw.",
                " This older 3D editor reopens the level.");

        async Task Commit(byte[]? next)
        {
            ValidateTarget();
            if (LevelAtmosphere.Same(prior,next)) return;
            void Publish()
            {
                EnsureAssetProject();
                if (project==null) throw new InvalidOperationException(EnvironmentConflict);
                if (next!=null) AtmosphereStore.CaptureAtmosphere(project,game,world,next);
                else AtmosphereStore.RemoveAtmosphere(project,game,world);
                modified=true;
                applied=true;
            }
            if (live) await ReloadEnvironment(session!,prior,next,ValidateTarget,Publish);
            else
            {
                if (session!=null)
                {
                    if (session.Dirty && !await SaveNativeWorldEdits()) throw new IOException(EnvironmentConflict);
                    if (session.Dirty) throw new IOException(EnvironmentConflict);
                    ValidateTarget();
                    CaptureNativeWorld(session);
                    ValidateTarget();
                }
                Publish();
                if (session!=null) StopNativeWorld();
            }
        }

        CancelWorldRender();
        previewImages.TryGetValue((previewCache.Key(game,world),world.Record),out var cached);
        var dialog=new LevelAtmosphereWindow(owner,world.Code+" · "+GameLabel(game),settings.Language!="en",
            world,prior,false,false,scope,bounds,Commit,game,cached:cached);
        if (opened!=null)
        {
            dialog.ShowActivated=false;
            dialog.WindowStartupLocation=WindowStartupLocation.Manual;
            dialog.Left=dialog.Top=-12000;
            dialog.Width=690;
            dialog.Height=520;
            dialog.ContentRendered+=(_,_)=>opened(dialog);
        }
        if (dialog.ShowDialog()!=true) return;
        if (applied)
        {
            UpdateWorldEditControls();
            RefreshProjectOverview();
            LogBuild(T($"Water en licht bijgewerkt · {world.Code}",$"Water and lighting updated · {world.Code}"));
        }
        try
        {
            if (!dialog.PlayRequested || world!=activeWorld || game!=activeInstallation) return;
            if (session!=null && PlayableEditor==session)
            {
                currentEditorPlay=PlayCurrentLevel(session);
                await currentEditorPlay;
            }
            else if (session==null || session==nativeWorldSession || (!live && applied))
                await PlaytestAsync(world);
        }
        finally
        {
            if (applied && !live && session!=null && game==activeInstallation && world==activeWorld && current=="worlds")
                ShowNativeWorldTab();
        }
    }

    private string EnvironmentConflict => T("Dit level is intussen gewijzigd. Open Water en licht opnieuw.",
        "The level changed. Reopen Water and lighting.");
}
