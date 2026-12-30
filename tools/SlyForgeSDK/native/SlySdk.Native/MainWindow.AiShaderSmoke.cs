using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeAssistantShaders(string output,string id)
    {
        if(!IsSmokeTest()) throw new InvalidOperationException();
        var before=CaptureProject();
        var context=AssistantContext();
        string Plan(params object[] actions) => JsonSerializer.Serialize(new{ revision=context.Revision,summary="GLSL",actions});
        async Task<StudioAiPlan> Preview(params object[] actions) =>
            await StudioPlanRepair.PreviewAsync(context,Plan(actions),CancellationToken.None);
        async Task Reject(object action)
        {
            try { await Preview(action); }
            catch(StudioAiException)
            {
                if(!SameWorkingCopy(before,CaptureProject())) throw new InvalidDataException("A failed module changed the editor.");
                return;
            }
            throw new InvalidDataException("Invalid module accepted.");
        }
        var sky=new {op="shader.module",name="dusk",body="float k = sfSkyMask(uv);\nreturn mix(rgb, rgb * vec3(1.09, 0.89, 0.81), k);"};
        var sea=new {op="shader.module",name="lagoon",body="vec2 p = sfWaterUV(uv);\nfloat m = sfWaterMask(uv);\nfloat a = sin(p.y * 8.0 - time * 1.5);\nreturn mix(rgb, rgb * vec3(0.82, 1.04, 1.1) + vec3(a * 0.02), m);"};
        await Reject(new{op=sky.op,name="../../outside",sky.body});
        await Reject(new{op=sky.op,name="raw",body="#include \"absolute\"\nreturn rgb;"});
        await Reject(new{op=sky.op,name="other",body="return rgb; } vec3 side() { return rgb;"});
        await Reject(new{op=sky.op,name="wrong",body="return vec2(0.2);"});
        await Reject(new{op=sky.op,replace=999,sky.body});
        var plan=await Preview(sky,sea);
        if(!SameWorkingCopy(before,CaptureProject())) throw new InvalidDataException("Module preview mutated the editor.");
        plan.Apply();
        var applied=CaptureProject();
        var fragment=applied.ReadText(GuestShaders.Fragment);
        if(!fragment.Contains("lib/fx_dusk.glsl") || !fragment.Contains("studioFx_lagoon(") ||
           !SameWorkingCopy(applied,plan.Steps[^1].Frame)) throw new InvalidDataException("Missing GLSL link.");
        var copy=Path.Combine(output,id+"effects.slyn");
        applied.SaveChecked(copy,null);
        var reopened=ProjectArchive.Load(copy);
        if(!GuestShaders.Read(applied).SequenceEqual(GuestShaders.Read(reopened)))
            throw new InvalidDataException("Shader data changed on reopen.");
        var next=AssistantContext();
        if(next.Context.Contains(sky.body) || next.Context.Contains("lib/fx_")) throw new InvalidDataException("Source in context.");
        var replace=JsonSerializer.Serialize(new{revision=next.Revision,summary="Adjust",
            actions=new[]{new {op=sky.op,replace=1,body="return mix(rgb, vec3(0.54, 0.38, 0.61), sfSkyMask(uv) * 0.25);"}}});
        var adjusted=await StudioPlanRepair.PreviewAsync(next,replace,CancellationToken.None);
        if(adjusted.Steps.Count!=1 || !SameWorkingCopy(applied,CaptureProject())) throw new InvalidDataException("Replace preview.");
        UndoAssistantChange();
        if(!SameWorkingCopy(before,CaptureProject())) throw new InvalidDataException("Shader module undo failed.");
    }
}
