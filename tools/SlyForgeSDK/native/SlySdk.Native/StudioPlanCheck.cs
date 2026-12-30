using System.IO;

namespace SlySdk.Native;

internal static class StudioPlanCheck
{
    // Parse locally, then ask the bundled renderer to type-check generated GLSL.
    // Preview never applies the proposed bytes or starts a game.
    internal static async Task<StudioAiPlan> PreviewAsync(StudioAiRequest context,string text,CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var plan=context.Preview(text);
        if(plan.Steps.Any(s=>s.Operation is "shader.module" or "shader.waterTint"))
        {
            try { await GuestShaders.Check(plan.Steps[^1].Frame,token); }
            catch(Exception e) when (e is IOException or InvalidDataException or TimeoutException or UnauthorizedAccessException)
            {
                token.ThrowIfCancellationRequested();
                context.CheckCurrent();
                throw new StudioAiException(e.Message,
                    "Local shader validation failed. Use a valid vec3 return, matching GLSL argument types and only documented functions.");
            }
            token.ThrowIfCancellationRequested();
            context.CheckCurrent();
        }
        return plan;
    }
}
