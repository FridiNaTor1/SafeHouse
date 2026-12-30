using System.Text;
using System.Text.Json;
using SlySdk.Native;

// Standalone fixture only. No project, WPF, editor files or credentials.
if (args.Length != 0 && args[0] == "--studio-mcp") return StudioMcpStdio.Run(args);
if (args is ["--responses"])
{
    await ChatGptPlanClient.VerifyResponsesAsync();
    Console.WriteLine("PASS simulated assistant response transport");
    return 0;
}
if (args is ["auth",var clean])
{
    if (!Path.IsPathFullyQualified(clean) || Directory.Exists(clean) || File.Exists(clean)) return 3;
    Directory.CreateDirectory(clean);
    await ChatGptPlanOfflineTests.RunAsync(clean);
    Console.WriteLine("PASS simulated account and model responses");
    return 0;
}
if (args.Length != 1 || args[0] != "--mock-studio") return 2;
Console.OutputEncoding = new UTF8Encoding(false);
var grants = new System.Collections.Concurrent.ConcurrentQueue<TaskCompletionSource<bool>>();
using var session = new StudioMcpSession(async (peer, token) =>
{
    var consent = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
    grants.Enqueue(consent);
    Emit(new { join = peer });
    using var cancellation = token.Register(() => consent.TrySetCanceled(token));
    try { return await consent.Task; }
    catch (OperationCanceledException) { Emit(new { cancelled = true }); throw; }
}, (name, input, token) =>
{
    token.ThrowIfCancellationRequested();
    Emit(new { called = name });
    return Task.FromResult(name switch
    {
        "get_context" => JsonSerializer.SerializeToElement(new { shared = "voorbeeld 🍋\ntweede regel" }),
        "plan_changes" when input.GetProperty("plan").TryGetProperty("bad", out _)
            => throw new StudioMcpToolException("Rejected by mock review."),
        "plan_changes" when input.GetProperty("plan").TryGetProperty("unexpected", out _)
            => throw new InvalidOperationException("private-mock-text"),
        "plan_changes" => JsonSerializer.SerializeToElement(new { id = "a-42", status = "pending" }),
        "proposal_status" => JsonSerializer.SerializeToElement(new { status = "pending" }),
        _ => throw new InvalidOperationException()
    });
});
Emit(new { session.Endpoint, session.DesktopJson, session.CodexToml,
    session.ClaudePowerShell, session.CodexPowerShell });
while (Console.ReadLine() is { } line)
{
    if (line == "STOP")
    {
        session.Dispose();
        await session.Completion.WaitAsync(TimeSpan.FromSeconds(4));
        Emit(new { stopped = true });
        return 0;
    }
    if (line is "ALLOW" or "DENY")
    {
        while (grants.TryDequeue(out var pending))
            if (pending.TrySetResult(line == "ALLOW")) break;
    }
}
return 0;

static void Emit(object value)
{
    Console.WriteLine(JsonSerializer.Serialize(value));
    Console.Out.Flush();
}
