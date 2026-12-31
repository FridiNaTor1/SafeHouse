using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed record StudioMcpPeer(
    string ClientName, string ClientVersion, int BridgePid, string SessionId, string Tool, bool SingleRequest);

// Only messages intentionally designated for the external client may cross
// this boundary. Never wrap raw exception, file, environment or log text.
internal sealed class StudioMcpToolException(string message) : Exception(message);

// One explicit opt-in per editor project. Dispose on Stop, project change or
// window close. Both callbacks run off the UI thread and must honor cancellation
// inside their dispatcher operation before reading or queuing anything.
internal sealed class StudioMcpSession : IDisposable
{
    private readonly Func<StudioMcpPeer, CancellationToken, Task<bool>> approve;
    private readonly Func<string, JsonElement, CancellationToken, Task<JsonElement>> invoke;
    private readonly NamedPipeServerStream pipe;
    private readonly CancellationTokenSource stop = new();
    private readonly Queue<long> joins = new();
    private readonly Queue<long> calls = new();
    private int disposed;

    internal string Endpoint { get; } = StudioMcpWire.NewEndpoint();
    internal Task Completion { get; }
    internal bool IsActive => Volatile.Read(ref disposed) == 0 && !Completion.IsCompleted;

    internal StudioMcpSession(Func<StudioMcpPeer, CancellationToken, Task<bool>> approve,
        Func<string, JsonElement, CancellationToken, Task<JsonElement>> invoke)
    {
        this.approve = approve ?? throw new ArgumentNullException(nameof(approve));
        this.invoke = invoke ?? throw new ArgumentNullException(nameof(invoke));
        pipe = StudioMcpWire.Listen(Endpoint);
        Completion = Task.Run(() => ServeAsync(stop.Token));
    }

    private string Config(bool pretty) => new JsonObject
    {
        ["mcpServers"] = new JsonObject
        {
            ["slyforge"] = new JsonObject
            {
                ["command"] = StudioMcpWire.Executable,
                ["args"] = new JsonArray(StudioMcpWire.Switch, Endpoint)
            }
        }
    }.ToJsonString(new JsonSerializerOptions { WriteIndented = pretty });

    private static string TomlString(string value) =>
        "\"" + value.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
    private static string Ps(string value) => "'" + value.Replace("'", "''") + "'";
    private string TomlArgs => $"[{TomlString(StudioMcpWire.Switch)}, {TomlString(Endpoint)}]";
    internal string DesktopJson => Config(true);
    // The two parts of any client's "stdio server" form: the program and its arguments.
    internal string CommandLine => $"\"{StudioMcpWire.Executable}\" {StudioMcpWire.Switch} {Endpoint}";
    internal string CodexToml => $"[mcp_servers.slyforge]\ncommand = {TomlString(StudioMcpWire.Executable)}\nargs = {TomlArgs}\n";
    internal string ClaudePowerShell => "claude --mcp-config " + Ps(Config(false));
    internal string CodexPowerShell => "codex -c " + Ps("mcp_servers.slyforge={command=" +
        TomlString(StudioMcpWire.Executable) + ",args=" + TomlArgs + "}");

    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        try { stop.Cancel(); }
        finally { pipe.Dispose(); }
        _ = Completion.ContinueWith(_ => stop.Dispose(), TaskScheduler.Default);
    }

    // One authorized peer at a time. The listener remains bound when a peer
    // disconnects. Neither approval nor a pending invocation survives that event.
    private async Task ServeAsync(CancellationToken token)
    {
        try
        {
            while (!token.IsCancellationRequested)
            {
                await pipe.WaitForConnectionAsync(token).ConfigureAwait(false);
                try { await ServePeerAsync(StudioMcpWire.BridgePid(pipe), token).ConfigureAwait(false); }
                catch (Exception) when (!token.IsCancellationRequested)
                {
                    // A broken peer, malformed message or callback failure cannot
                    // reveal editor state, including private exception messages.
                }
                if (!token.IsCancellationRequested)
                    pipe.Disconnect();
            }
        }
        catch (Exception) when (token.IsCancellationRequested) { }
        finally { pipe.Dispose(); }
    }

    private static string Label(JsonElement message, string field, int limit)
    {
        string raw = StudioMcpWire.Field(message, field) ?? "";
        // Display untrusted labels without control characters, markup, bidi
        // controls or line breaks. They must be labelled unverified in the UI.
        var text = new StringBuilder();
        foreach (char c in raw.Take(limit))
            text.Append(char.IsAsciiLetterOrDigit(c) || c is ' ' or '.' or '-' or '_' or '/' or '+' ? c : '?');
        return text.ToString().Trim() is { Length: > 0 } clean ? clean : "?";
    }

    // Both queues are bounded and owned by the single listener. A new
    // subprocess cannot reset the editor's prompt budget by reconnecting.
    private static bool Admit(Queue<long> visits, int limit, int windowMs)
    {
        long now = Environment.TickCount64;
        while (visits.TryPeek(out long oldest) && now - oldest >= windowMs) visits.Dequeue();
        if (visits.Count >= limit) return false;
        visits.Enqueue(now);
        return true;
    }

    // Only one request may be outstanding on this private channel. During a
    // callback the peer must stay connected and silent. EOF, extra bytes,
    // cancellation or an expired deadline all cancel the dispatcher operation.
    private async Task<T> WhileConnectedAsync<T>(Func<CancellationToken, Task<T>> run, CancellationToken token)
    {
        using var operation = CancellationTokenSource.CreateLinkedTokenSource(token);
        using var monitor = CancellationTokenSource.CreateLinkedTokenSource(token);
        var probe = pipe.ReadAsync(new byte[1].AsMemory(), monitor.Token).AsTask();
        try
        {
            operation.Token.ThrowIfCancellationRequested();
            if (probe.IsCompleted) throw new EndOfStreamException();
            var response = run(operation.Token).WaitAsync(operation.Token);
            if (await Task.WhenAny(response, probe).ConfigureAwait(false) == probe)
                throw new EndOfStreamException();
            return await response.ConfigureAwait(false);
        }
        finally
        {
            operation.Cancel();
            monitor.Cancel();
            try
            {
                await probe.ConfigureAwait(false);
                throw new EndOfStreamException();
            }
            catch (OperationCanceledException) when (monitor.IsCancellationRequested) { }
        }
    }

    private async Task ServePeerAsync(int pid, CancellationToken token)
    {
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(token);
        deadline.CancelAfter(TimeSpan.FromSeconds(4));
        var join = await StudioMcpWire.ReceiveAsync(pipe, deadline.Token).ConfigureAwait(false);
        string? tool = StudioMcpWire.Field(join, "tool");
        if (StudioMcpWire.Field(join, "op") != "JOIN" || !StudioMcpWire.ValidTool(tool) ||
            !StudioMcpWire.Only(join, "op", "name", "version", "tool", "single") ||
            !join.TryGetProperty("single", out var single) || single.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
            return;

        var peer = new StudioMcpPeer(Label(join, "name", 80), Label(join, "version", 40), pid,
            Endpoint, tool!, single.GetBoolean());
        deadline.CancelAfter(TimeSpan.FromSeconds(40));
        bool granted = Admit(joins, 6, 30000) &&
            await WhileConnectedAsync(ct => approve(peer, ct), deadline.Token).ConfigureAwait(false);
        deadline.CancelAfter(TimeSpan.FromSeconds(4));
        await StudioMcpWire.SendAsync(pipe, new JsonObject { ["joined"] = granted }, deadline.Token).ConfigureAwait(false);
        if (!granted)
        {
            await WaitForPeerCloseAsync(deadline.Token).ConfigureAwait(false);
            return;
        }

        bool first = true;
        do
        {
            deadline.CancelAfter(first ? TimeSpan.FromSeconds(5) : TimeSpan.FromMinutes(5));
            var request = await StudioMcpWire.ReceiveAsync(pipe, deadline.Token).ConfigureAwait(false);
            string? name = StudioMcpWire.Field(request, "tool");
            if (!StudioMcpWire.Only(request, "tool", "arguments") || !StudioMcpWire.ValidTool(name) ||
                first && name != peer.Tool || !StudioMcpWire.Has(request, "arguments", JsonValueKind.Object, out var args) ||
                !StudioMcpWire.ValidArgs(name!, args)) return;
            deadline.CancelAfter(TimeSpan.FromSeconds(name is "validate_plan" or "plan_changes" ? 35 : 10));
            JsonObject response;
            try
            {
                if (!Admit(calls, 30, 60000))
                    throw new StudioMcpToolException("Too many Studio requests. Wait one minute.");
                var result = await WhileConnectedAsync(ct => invoke(name!, args, ct), deadline.Token).ConfigureAwait(false);
                if (result.ValueKind != JsonValueKind.Object ||
                    Encoding.UTF8.GetByteCount(result.GetRawText()) > 192 * 1024)
                    throw new StudioMcpToolException("Studio did not provide a bounded JSON object.");
                if (name == "proposal_status" && (!StudioMcpWire.Only(result, "status") ||
                    StudioMcpWire.Field(result, "status") is not { Length: > 0 and <= 80 }))
                    throw new StudioMcpToolException("Studio did not provide a valid proposal status.");
                response = new JsonObject { ["result"] = JsonNode.Parse(result.GetRawText()) };
            }
            catch (StudioMcpToolException error)
            {
                response = new JsonObject { ["error"] = error.Message.Length is > 0 and <= 400
                    ? error.Message : "Studio declined this request." };
            }
            deadline.Token.ThrowIfCancellationRequested();
            await StudioMcpWire.SendAsync(pipe, response, deadline.Token).ConfigureAwait(false);
            first = false;
        }
        while (!peer.SingleRequest && !token.IsCancellationRequested);
        deadline.CancelAfter(TimeSpan.FromSeconds(4));
        await WaitForPeerCloseAsync(deadline.Token).ConfigureAwait(false);
    }

    // DisconnectNamedPipe would otherwise discard any unread final response.
    // A bounded read lets the child consume it, then close its end of the pipe.
    private async Task WaitForPeerCloseAsync(CancellationToken token)
        => _ = await pipe.ReadAsync(new byte[1].AsMemory(), token).ConfigureAwait(false);
}
