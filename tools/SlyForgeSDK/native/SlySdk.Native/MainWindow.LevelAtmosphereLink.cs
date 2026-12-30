using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json.Nodes;
using EnvironmentStore = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

public partial class MainWindow
{
    private NativeWorldSession? applyingEnvironment;
    private bool environmentDialogOpen;

    private void CheckEnvironmentSession(NativeWorldSession session)
    {
        if (nativeWorldSession!=session || !session.Ready || session.Stop.IsCancellationRequested ||
            session.Execution is { IsCompleted:true } || session.World!=activeWorld ||
            session.Game.Region!=activeInstallation?.Region || closingNativeWorld)
            throw new OperationCanceledException();
    }

    private async Task<T> EnvironmentIo<T>(NativeWorldSession session,Func<T> operation)
    {
        var clock=Stopwatch.StartNew();
        while (true)
        {
            CheckEnvironmentSession(session);
            try { return operation(); }
            catch (Exception issue) when ((issue is IOException or UnauthorizedAccessException) &&
                (issue.HResult & 0xffff) is 5 or 32 or 33 && clock.ElapsedMilliseconds<1200)
            {
                await Task.Delay(25,session.Stop.Token);
            }
        }
    }

    private async Task<bool> EnvironmentLinkReady(NativeWorldSession session) =>
        await EnvironmentIo(session,()=>
        {
            string marker=session.Link("environment-link.txt");
            return File.Exists(marker) && Encoding.ASCII.GetString(EnvironmentStore.ReadEnvironmentReply(marker,8)).Trim()=="1";
        });

    // Hold this editor's action slot through the reply. A failed operation must
    // not poison the subsequent native command queue.
    private async Task<byte[]> AskEnvironment(NativeWorldSession session,string request,string response,
        int limit,Action? stage=null)
    {
        CheckEnvironmentSession(session);
        var prior=session.Commands;
        var gate=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        session.Commands=Task.WhenAll(prior,gate.Task);
        string temporary=session.Link("request-"+Guid.NewGuid().ToString("N")+".tmp");
        string action=session.Link("action.txt");
        string reply=session.Link(response);
        bool sent=false;
        try
        {
            await prior.WaitAsync(TimeSpan.FromSeconds(5),session.Stop.Token);
            await WaitForNativeWorld(session,()=>!File.Exists(action),TimeSpan.FromSeconds(5));
            await EnvironmentIo(session,()=> { File.Delete(reply); return true; });
            CheckEnvironmentSession(session);
            File.WriteAllText(temporary,request,Encoding.ASCII);
            if (stage!=null) await EnvironmentIo(session,()=> { stage(); return true; });
            await EnvironmentIo(session,()=> { File.Move(temporary,action); return true; });
            sent=true;
            await WaitForNativeWorld(session,()=>File.Exists(reply) && !File.Exists(action),TimeSpan.FromSeconds(6));
            return await EnvironmentIo(session,()=>EnvironmentStore.ReadEnvironmentReply(reply,limit));
        }
        catch (TimeoutException)
        {
            if (sent && session==nativeWorldSession && ReadNativeIndicator(action)==request)
                await EnvironmentIo(session,()=> { File.Delete(action); return true; });
            throw new TimeoutException(T("De 3D-editor antwoordt niet. Probeer het opnieuw.",
                "The 3D editor did not respond. Please try again."));
        }
        finally
        {
            gate.TrySetResult();
            try { if (File.Exists(temporary)) File.Delete(temporary); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }

    private async Task<JsonObject?> DetectWater(NativeWorldSession session)
    {
        var reply=await AskEnvironment(session,"water-bounds","water-bounds.json",EnvironmentStore.AtmosphereLimit);
        if (Encoding.UTF8.GetString(reply).Trim()=="{}") return null;
        EnvironmentStore.ValidateAtmosphere(session.World,reply);
        var water=JsonNode.Parse(reply)!.AsObject();
        if (!LevelAtmosphere.Flag(water,"water") || water["waterCenter"] is not JsonArray ||
            water["waterHalfSize"] is not JsonArray || water["waterAreas"] is not JsonArray { Count:>0 })
            return null;
        return water;
    }

    private async Task ReloadEnvironment(NativeWorldSession session,byte[]? before,byte[]? next,
        Action validate,Action publish)
    {
        if (applyingEnvironment!=null) throw new InvalidOperationException(EnvironmentConflict);
        bool staged=false, rejected=false;
        applyingEnvironment=session;
        try
        {
            var answer=await AskEnvironment(session,"reload-atmosphere","atmosphere-loaded.txt",32,()=>
            {
                validate();
                EnvironmentStore.ReplaceEditorAtmosphere(session.Game,session.World,session.ProjectDirectory,
                    before,next,EnvironmentConflict);
                staged=true;
            });
            if (Encoding.ASCII.GetString(answer).Trim()!="ok")
            {
                rejected=true;
                throw new InvalidDataException(T("De editor heeft de omgeving geweigerd. De vorige instellingen blijven behouden.",
                    "The editor rejected this environment. Previous settings were kept."));
            }
            validate();
            var installed=await EnvironmentIo(session,()=>EnvironmentStore.ReadEditorAtmosphere(
                session.Game,session.World,session.ProjectDirectory));
            if (!LevelAtmosphere.Same(installed,next)) throw new InvalidOperationException(EnvironmentConflict);
            validate();
            publish();
            session.AtmosphereStamp=DateTime.MinValue;
        }
        catch
        {
            if (staged && session==nativeWorldSession && !session.Stop.IsCancellationRequested)
            {
                await EnvironmentIo(session,()=>
                {
                    EnvironmentStore.ReplaceEditorAtmosphere(session.Game,session.World,session.ProjectDirectory,
                        next,before,EnvironmentConflict);
                    return true;
                });
                // A rejected profile never reached the viewport. An interrupted
                // acknowledgement may have done so, so restore that view too.
                if (!rejected)
                    await AskEnvironment(session,"reload-atmosphere","atmosphere-loaded.txt",32);
            }
            throw;
        }
        finally { applyingEnvironment=null; }
    }
}
