using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

internal sealed partial class StudioAssistant
{
    internal bool ControlsStudio => !closed && Target==AiTarget.Studio;
    private TaskCompletionSource<bool>? editorOpened;
    private bool walking, paused;
    private int completed;
    private readonly Dictionary<string,int> progress = new(StringComparer.Ordinal);

    internal void FollowEditor()
    {
        if (closed) return;
        if(!IsVisible) Show();
        if(compact) PlaceMini(null,true);
        editorOpened?.TrySetResult(true);
        if (!Busy && !Reviewing) RefreshContext();
        Render();
    }

    private void PauseClicked(object sender,RoutedEventArgs e)
    {
        paused=!paused;
        UpdateWalk();
    }
    private void UpdateWalk()
    {
        PauseSteps.Content=paused ? T("Hervatten","Resume") : T("Pauzeren","Pause");
        LiveActions.Visibility=V(walking);
        if(compact) MiniState();
        if(walking && displayed is { } plan)
            LiveProgress.Text=T($"{completed} van {plan.Steps.Count} verwerkt",$"{completed} of {plan.Steps.Count} handled");
    }

    // A real modal window has its own dispatcher loop. Continue there as soon
    // as it is rendered. All other dialogs stay under normal user control.
    private async Task DispatchStep(Action step,CancellationToken token)
    {
        var opened=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        editorOpened=opened;
        try
        {
            var call=Dispatcher.InvokeAsync(()=> {
                token.ThrowIfCancellationRequested();
                try { step(); } catch(Exception error) { opened.TrySetException(error); }
            },DispatcherPriority.Normal,token).Task;
            await Task.WhenAny(call,opened.Task);
            if(opened.Task.IsCompleted) await opened.Task;
            else await call;
            await Dispatcher.Yield(DispatcherPriority.Background);
        }
        finally { if(editorOpened==opened) editorOpened=null; }
    }

    private async Task WalkVisible(StudioAiPlan proposal,StudioWalk walk)
    {
        if(!ControlsStudio || Busy || displayed!=proposal || !Reviewing) return;
        await RunRequest(async token=>{
            playback.Stop();
            walking=true;
            paused=false;
            completed=0;
            UpdateWalk();
            Render();
            SetStatus("running");
            string status="stopped";
            try
            {
                walk.Start();
                followAutomatically=AutoCompact.IsChecked==true;
                if(followAutomatically) SetCompact(true);
                int n=proposal.Steps.Count;
                for(int index=0;index<n;index++)
                {
                    token.ThrowIfCancellationRequested();
                    if(closed || displayed!=proposal) return;
                    ShowFrame(index+1);
                    var row=(Button)Steps.Children[index];
                    row.BringIntoView();
                    Tell(T("Bezig in ","Working in ")+host.AssistantScope.GetType().Name);
                    var (focus,run)=walk.Prepare(index);
                    focus?.BringIntoView();
                    await Dispatcher.Yield(DispatcherPriority.Loaded);
                    MiniState();
                    PlaceMini(focus);
                    using var ring=focus==null ? null : new StudioFocusRing(focus);
                    ring?.Highlight();
                    await Task.Delay(480,token);
                    while(paused) await Task.Delay(80,token);
                    if (closed || displayed!=proposal) return;
                    await DispatchStep(run,token);
                    token.ThrowIfCancellationRequested();
                    completed=index+1;
                    if(currentProposal!=null) progress[currentProposal]=completed;
                    if (row.Content is TextBlock line) line.Text="✓  "+line.Text;
                    UpdateWalk();
                    await Task.Delay(240,token);
                }
                status="dispatched";
                Tell(T("Stappen uitgevoerd. Controleer het resultaat en eventuele buildmeldingen in de editor.",
                    "Steps dispatched. Check the result and any build messages in the editor."));
            }
            catch(Exception ex) when (ex is not OutOfMemoryException)
            {
                if(closed || displayed!=proposal) return;
                status=ex is OperationCanceledException ? "cancelled" : "stopped";
                var why=ex is StudioAiException ? " "+ex.Message : "";
                Tell(T($"Gestopt na {completed} stappen. Eerdere wijzigingen blijven bewerkbaar.",
                    $"Stopped after {completed} steps. Earlier edits remain editable.")+why,true);
            }
            finally
            {
                walking=false;
                if(followAutomatically && !closed) SetCompact(false);
                paused=false;
                UpdateWalk();
                if (displayed==proposal)
                {
                    applied=true;
                    SetStatus(status);
                    Render();
                }
            }
        });
    }

    private string ReferencesFor(string prompt)
    {
        if (string.IsNullOrWhiteSpace(prompt)) return "";
        string query=string.Join(' ',prompt.Split((char[]?)null,StringSplitOptions.RemoveEmptyEntries));
        var sources=StudioKnowledge.Search(query[..Math.Min(query.Length,180)],5);
        return sources[..Math.Min(sources.Length,5500)];
    }
}
