using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

internal sealed partial class StudioAssistant
{
    private StudioMcpSession? bridge;
    private StudioAiRequest? shared;
    private TaskCompletionSource<bool>? pendingApproval;
    private readonly Dictionary<string,string> proposals = new(StringComparer.Ordinal);
    private string? currentProposal;
    private int linkEpoch;

    private void ToggleBridge(object sender,RoutedEventArgs e) => Safe(() =>
    {
        if (bridge != null)
        {
            EndBridge();
            Tell(T("Verbinding gestopt.","Connection stopped."));
        }
        else
        {
            _ = host.AssistantContext(Target);
            int generation = ++linkEpoch;
            bridge = new StudioMcpSession(
                (peer, token) => ApproveAccess(generation,peer,token),
                (name,args,token) => Dispatcher.InvokeAsync(() => InvokeTool(generation,name,args,token),
                    DispatcherPriority.Normal,token).Task.Unwrap());
            PickFormat(this,null!);
            WatchBridge(bridge,generation);
            Tell(T("Wacht op de eerste aanvraag vanuit je app.","Waiting for a request from your app."));
        }
        Render();
    });
    private async void WatchBridge(StudioMcpSession link,int generation)
    {
        try { await link.Completion; } catch { }
        if (closed || generation != linkEpoch) return;
        EndBridge();
        Tell(T("De tijdelijke verbinding is gesloten.","The temporary connection closed."),true);
        Render();
    }
    private void PickFormat(object sender,SelectionChangedEventArgs e)
    {
        if (bridge == null) return;
        Config.Text = Format.SelectedIndex switch
        {
            0 => bridge.DesktopJson,
            1 => bridge.CommandLine,
            2 => bridge.ClaudePowerShell,
            3 => bridge.CodexPowerShell,
            _ => bridge.CodexToml
        };
    }
    private void CopyConfiguration(object sender,RoutedEventArgs e) => Safe(() =>
    {
        if (bridge == null) return;
        Clipboard.SetText(Config.Text);
        Tell(T("Gekopieerd. Alleen geldig voor deze koppeling.","Copied. Valid for this connection only."));
    });
    private void EndBridge()
    {
        ++linkEpoch;
        pendingApproval?.TrySetResult(false);
        pendingApproval=null;
        if (JoinNotice != null) JoinNotice.Visibility=Visibility.Collapsed;
        bridge?.Dispose();
        bridge=null;
        shared=null;
        proposals.Clear();
        progress.Clear();
        currentProposal=null;
        if (Config != null) Config.Clear();
    }
    private void Decide(object sender,RoutedEventArgs e) =>
        pendingApproval?.TrySetResult(sender==AllowClient);

    private async Task<bool> ApproveAccess(int generation,StudioMcpPeer peer,CancellationToken token)
    {
        var answer=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        await Dispatcher.InvokeAsync(() =>
        {
            if (token.IsCancellationRequested || closed || generation!=linkEpoch || pendingApproval!=null ||
                bridge == null || AppsTab.IsChecked != true || Busy)
            { answer.TrySetResult(false); return; }
            SetCompact(false);
            pendingApproval=answer;
            JoinText.Text=T(
                $"Appnaam (niet geverifieerd)  {peer.ClientName} · PID {peer.BridgePid}\n",
                $"App name (unverified)  {peer.ClientName} · PID {peer.BridgePid}\n") +
                (peer.SingleRequest
                    ? T($"Eenmalige aanvraag voor {peer.Tool}.", $"One request for {peer.Tool}.")
                    : T("Dit programma kan context en SDK-uitleg lezen, stappen voorstellen en hun voortgang opvragen.",
                        "While connected this program can read context and SDK help, propose steps and check progress.")) +
                T(" Sta dit alleen toe als je de app net zelf hebt gestart.",
                  " Only allow this if you started the app yourself.");
            JoinNotice.Visibility=Visibility.Visible;
            Render();
            JoinNotice.BringIntoView();
        },DispatcherPriority.Normal,token);
        try { return await answer.Task.WaitAsync(token).ConfigureAwait(false); }
        finally
        {
            if (!Dispatcher.HasShutdownStarted) await Dispatcher.InvokeAsync(()=>
            {
                if (closed || pendingApproval!=answer) return;
                pendingApproval=null;
                JoinNotice.Visibility=Visibility.Collapsed;
                Render();
            });
        }
    }

    private void SetStatus(string status)
    {
        if (currentProposal != null && proposals.ContainsKey(currentProposal)) proposals[currentProposal]=status;
    }

    private async Task<JsonElement> InvokeTool(int generation,string name,JsonElement args,CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (closed || generation != linkEpoch || bridge == null || AppsTab.IsChecked != true)
            throw new StudioMcpToolException("Studio connection closed.");
        async Task<StudioAiPlan> Verify(string text)
        {
            var snapshot=shared ?? throw new StudioMcpToolException("Call get_context to refresh the snapshot.");
            var result=await StudioPlanCheck.PreviewAsync(snapshot,text,token);
            token.ThrowIfCancellationRequested();
            if (closed || generation!=linkEpoch || bridge==null || AppsTab.IsChecked!=true ||
                Busy || Reviewing || !ReferenceEquals(snapshot,shared))
                throw new StudioMcpToolException("Studio changed while validating. Refresh with get_context.");
            return result;
        }
        if (name == "proposal_status")
        {
            string id = args.GetProperty("id").GetString()!;
            return JsonSerializer.SerializeToElement(new {status=proposals.GetValueOrDefault(id,"unknown")});
        }
        if (name=="get_activity")
        {
            string key=args.GetProperty("id").GetString()!;
            return JsonSerializer.SerializeToElement(new {status=proposals.GetValueOrDefault(key,"unknown"),
                stepsDispatched=progress.GetValueOrDefault(key)});
        }
        static int Number(JsonElement obj,string key,int fallback)=>
            obj.TryGetProperty(key,out var v) ? v.GetInt32() : fallback;
        static string Arg(JsonElement obj,string key)=>StudioMcpWire.Field(obj,key) ?? "";
        if(name=="search_sdk") return JsonSerializer.SerializeToElement(new {sources=StudioKnowledge.Search(
            Arg(args,"query"),Number(args,"limit",6))});
        if(name=="read_sdk") return JsonSerializer.SerializeToElement(new {page=StudioKnowledge.Read(
            Arg(args,"id"),Number(args,"offset",0),Number(args,"limit",6000))});
        if (Busy || Reviewing) throw new StudioMcpToolException("A proposal is being reviewed in Studio. Wait for the creator.");
        try
        {
            if(name=="search_assets")
            {
                if(Target!=AiTarget.Current || shared==null || !host.AssistantHasScene(shared))
                    throw new StudioMcpToolException("Select Current project in a scene or level and call get_context first.");
                shared.CheckCurrent();
                string json=host.AssistantSearchAssets(Arg(args,"query"),Number(args,"offset",0),Number(args,"limit",16));
                return JsonSerializer.Deserialize<JsonElement>(json);
            }
            if(name=="list_editors") return JsonSerializer.SerializeToElement(new {mode=Target.ToString(),
                instructions=ControlsStudio?MainWindow.StudioGuide:host.AssistantContext(Target).Instructions});
            if(name is "list_controls" or "get_logic" or "get_rig" or "get_level_budget" or "propose_steps")
            {
                if(!ControlsStudio) throw new StudioMcpToolException("The creator needs to select Control Studio before connecting.");
                if(shared?.Controls==null) throw new StudioMcpToolException("First call get_context for a new view.");
                shared.CheckCurrent();
                if(name=="get_level_budget") return JsonSerializer.SerializeToElement(host.AssistantLevelBudget()
                    ?? throw new StudioMcpToolException("Open a C++ project in the main window and call get_context again."));
                if(name=="get_rig") return JsonSerializer.SerializeToElement(new {
                    rig=StudioRigTools.Context(host.AssistantScope),schema=StudioRigTools.Instructions});
                if(name=="list_controls") return JsonSerializer.SerializeToElement(
                    shared.Controls.List(Arg(args,"query"),Number(args,"offset",0)));
                if(name=="get_logic") return JsonSerializer.SerializeToElement(new {
                    graph=StudioLogicTools.Context(host.AssistantScope),schema=StudioLogicTools.Instructions});
            }
            if (name == "get_context")
            {
                shared = host.AssistantContext(Target);
                Tell(T("Deelbare projectcontext opgevraagd.","The app requested project context."));
                return JsonSerializer.SerializeToElement(new {instructions=shared.Instructions,
                    context=JsonSerializer.Deserialize<JsonElement>(shared.Context)});
            }
            if (name=="validate_plan" && shared!=null)
            {
                try
                {
                    var checkedPlan=await Verify(args.GetProperty("plan").GetRawText());
                    token.ThrowIfCancellationRequested();
                    return JsonSerializer.SerializeToElement(new {valid=true,steps=checkedPlan.Steps.Count,applied=false});
                }
                catch (StudioAiException issue)
                {
                    if(issue.Stale) shared=null;
                    return JsonSerializer.SerializeToElement(new {valid=false,stale=issue.Stale,
                        hint=issue.Guidance,applied=false});
                }
            }
            if (name is ("plan_changes" or "propose_steps") && shared != null)
            {
                string plan=name=="plan_changes" ? args.GetProperty("plan").GetRawText() :
                    JsonSerializer.Serialize(new{revision=Arg(args,"revision"),summary=Arg(args,"summary"),
                        actions=args.GetProperty("steps")});
                var preview = await Verify(plan);
                token.ThrowIfCancellationRequested();
                shared=null;
                SetCompact(false);
                Present(preview,T("Gekoppelde app","Linked app"));
                string id=Guid.NewGuid().ToString("N");
                currentProposal=id;
                if (proposals.Count >= 48) {var old=proposals.Keys.First(); proposals.Remove(old); progress.Remove(old);}
                string status=Reviewing ? "pending" : "answered";
                proposals[id]=status;
                return JsonSerializer.SerializeToElement(new {id,status});
            }
            throw new StudioMcpToolException("Call get_context to obtain a current revision before sending a proposal.");
        }
        catch (StudioAiException issue)
        {
            Tell(issue.Message,true);
            if(issue.Stale) shared=null;
            throw new StudioMcpToolException(issue.Guidance);
        }
    }
}
