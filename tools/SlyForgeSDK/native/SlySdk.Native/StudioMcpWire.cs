using System.Buffers.Binary;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Win32.SafeHandles;

namespace SlySdk.Native;

// This protocol is private to the editor and its own stdio subprocess. An endpoint
// is a routing hint and may be public. It does not grant access to the project.
internal static class StudioMcpWire
{
    internal const int Limit = 256 * 1024;
    internal const int MaxDepth = 32;
    internal const string Switch = "--studio-mcp";
    internal static string Executable => Environment.ProcessPath ?? throw new InvalidOperationException();
    internal static string NewEndpoint() => FormattableString.Invariant($"{Environment.ProcessId}-{Guid.NewGuid():N}");

    internal static bool EndpointPid(string endpoint, out int pid)
    {
        pid = 0;
        int split = endpoint.Length - 33;
        return split is >= 1 and <= 10 && endpoint[split] == '-' && endpoint[0] != '0' &&
               int.TryParse(endpoint.AsSpan(0, split), NumberStyles.None, CultureInfo.InvariantCulture, out pid) &&
               pid > 0 && endpoint[(split + 1)..].All(char.IsAsciiHexDigitLower);
    }

    private static string PipeName(string endpoint) => EndpointPid(endpoint, out _)
        ? "SlyForge-Studio-MCP-" + endpoint : throw new InvalidDataException();

    // Only the current account may connect. Explicitly deny network logons,
    // including SMB connections made using the same account. Keep the first
    // instance open for the entire session so a second server cannot take over.
    internal static NamedPipeServerStream Listen(string endpoint)
    {
        var pipe = NamedPipeServerStreamAcl.Create(PipeName(endpoint), PipeDirection.InOut, 1,
            PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly |
            PipeOptions.FirstPipeInstance, 0, 0, null, HandleInheritability.None, PipeAccessRights.ChangePermissions);
        try
        {
            using var self = WindowsIdentity.GetCurrent();
            var security = new PipeSecurity();
            security.SetAccessRuleProtection(true, false);
            security.AddAccessRule(new PipeAccessRule(new SecurityIdentifier(WellKnownSidType.NetworkSid, null),
                PipeAccessRights.FullControl, AccessControlType.Deny));
            security.AddAccessRule(new PipeAccessRule(self.User ?? throw new UnauthorizedAccessException(),
                PipeAccessRights.FullControl, AccessControlType.Allow));
            pipe.SetAccessControl(security);
            return pipe;
        }
        catch { pipe.Dispose(); throw; }
    }

    [DllImport("kernel32.dll")]
    private static extern bool GetNamedPipeClientProcessId(SafePipeHandle pipe, out int pid);
    [DllImport("kernel32.dll")]
    private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe, out int pid);
    [DllImport("kernel32.dll")]
    private static extern bool GetNamedPipeClientSessionId(SafePipeHandle pipe, out int session);
    [DllImport("kernel32.dll")]
    private static extern bool GetNamedPipeServerSessionId(SafePipeHandle pipe, out int session);
    [DllImport("advapi32.dll")]
    private static extern bool OpenProcessToken(SafeProcessHandle process, uint access, out SafeAccessTokenHandle token);

    // Check OS identity in both directions. The clientInfo advertised in MCP
    // is unverified and is never examined for authorization.
    private static void Verify(int pid, int session)
    {
        using var self = Process.GetCurrentProcess();
        if (pid <= 0 || pid == Environment.ProcessId || session != self.SessionId)
            throw new UnauthorizedAccessException();
        using var other = Process.GetProcessById(pid);
        if (!OpenProcessToken(other.SafeHandle, 8 /* TOKEN_QUERY */, out var token))
            throw new UnauthorizedAccessException();
        using (token)
        using (var identity = new WindowsIdentity(token.DangerousGetHandle()))
        using (var us = WindowsIdentity.GetCurrent())
        {
            if (other.SessionId != session || us.User == null || identity.User == null || !us.User.Equals(identity.User) ||
                us.Owner == null || identity.Owner == null || !us.Owner.Equals(identity.Owner) ||
                !string.Equals(other.MainModule?.FileName, Executable, StringComparison.OrdinalIgnoreCase) ||
                other.HasExited)
                throw new UnauthorizedAccessException();
        }
    }

    internal static int BridgePid(NamedPipeServerStream pipe)
    {
        if (!GetNamedPipeClientProcessId(pipe.SafePipeHandle, out int pid) ||
            !GetNamedPipeClientSessionId(pipe.SafePipeHandle, out int session))
            throw new UnauthorizedAccessException();
        Verify(pid, session);
        return pid;
    }

    internal static async Task<NamedPipeClientStream> ConnectAsync(string endpoint, CancellationToken token)
    {
        var pipe = new NamedPipeClientStream(".", PipeName(endpoint), PipeDirection.InOut,
            PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly, TokenImpersonationLevel.Anonymous);
        try
        {
            await pipe.ConnectAsync(1600, token).ConfigureAwait(false);
            if (!EndpointPid(endpoint, out int expected) ||
                !GetNamedPipeServerProcessId(pipe.SafePipeHandle, out int pid) || pid != expected ||
                !GetNamedPipeServerSessionId(pipe.SafePipeHandle, out int session))
                throw new UnauthorizedAccessException();
            Verify(pid, session);
            return pipe;
        }
        catch { pipe.Dispose(); throw; }
    }

    internal static bool Has(JsonElement obj, string name, JsonValueKind kind, out JsonElement value)
    {
        value = default;
        return obj.ValueKind == JsonValueKind.Object && obj.TryGetProperty(name, out value) && value.ValueKind == kind;
    }

    internal static string? Field(JsonElement obj, string name)
        => Has(obj, name, JsonValueKind.String, out var item) ? item.GetString() : null;

    internal static bool Only(JsonElement obj, params string[] keys)
        => obj.ValueKind == JsonValueKind.Object && obj.EnumerateObject().All(entry => keys.Contains(entry.Name));

    private static bool TextArg(JsonElement args,string field,int max) =>
        Field(args,field) is {Length:>0} value && value.Length<=max && !value.Any(char.IsControl);
    private static bool IntArg(JsonElement args,string field,int min,int max) =>
        !args.TryGetProperty(field,out var v) || (v.ValueKind==JsonValueKind.Number &&
        v.TryGetInt32(out int n) && n>=min && n<=max);

    internal static bool ValidTool(string? name) => name is "get_context" or "plan_changes" or "proposal_status" or
        "search_sdk" or "read_sdk" or "search_assets" or "list_editors" or "list_controls" or "get_logic" or "get_rig" or "get_level_budget" or "validate_plan" or "propose_steps" or "get_activity";

    // Match the static MCP schemas at both trust boundaries. Studio performs
    // the semantic validation against the approved, current project snapshot.
    internal static bool ValidArgs(string name, JsonElement args) => name switch
    {
        "get_context" or "list_editors" or "get_logic" or "get_rig" or "get_level_budget" => Only(args),
        "list_controls" => Only(args,"query","offset") && IntArg(args,"offset",0,4096) &&
            (!args.TryGetProperty("query",out _) || Field(args,"query") == "" || TextArg(args,"query",120)),
        "search_assets" => Only(args,"query","offset","limit") && IntArg(args,"offset",0,2000000) &&
            IntArg(args,"limit",1,16) && (!args.TryGetProperty("query",out _) ||
                Field(args,"query") is {Length: <= 160} term && !term.Any(char.IsControl)),
        "search_sdk" => Only(args,"query","limit") && TextArg(args,"query",180) && IntArg(args,"limit",1,12),
        "read_sdk" => Only(args,"id","offset","limit") && TextArg(args,"id",180) &&
            IntArg(args,"offset",0,2000000) && IntArg(args,"limit",1,12000),
        "propose_steps" => Only(args,"revision","summary","steps") && TextArg(args,"revision",96) &&
            TextArg(args,"summary",1500) && Has(args,"steps",JsonValueKind.Array,out var steps) &&
            steps.GetArrayLength() is >=1 and <=48 && steps.EnumerateArray().All(x=>x.ValueKind==JsonValueKind.Object)
            && Encoding.UTF8.GetByteCount(steps.GetRawText())<=45000,
        "plan_changes" or "validate_plan" => Only(args, "plan") && Has(args, "plan", JsonValueKind.Object, out var plan)
            && plan.EnumerateObject().Any() && Encoding.UTF8.GetByteCount(plan.GetRawText()) <= 192 * 1024,
        "proposal_status" or "get_activity" => Only(args, "id") && Field(args, "id") is { Length: > 0 and <= 96 } id
            && id.All(c => char.IsAsciiLetterOrDigit(c) || c is '.' or '_' or '-' or ':'),
        _ => false
    };

    internal static JsonElement Parse(ReadOnlyMemory<byte> bytes)
    {
        using var document = JsonDocument.Parse(bytes, new JsonDocumentOptions { MaxDepth = MaxDepth });
        int count = 0;
        Check(document.RootElement);
        return document.RootElement.Clone();

        void Check(JsonElement value)
        {
            if (++count > 16384) throw new JsonException();
            if (value.ValueKind == JsonValueKind.Object)
            {
                var names = new HashSet<string>(StringComparer.Ordinal);
                foreach (var field in value.EnumerateObject())
                {
                    if (!names.Add(field.Name)) throw new JsonException();
                    Check(field.Value);
                }
            }
            else if (value.ValueKind == JsonValueKind.Array)
                foreach (var item in value.EnumerateArray()) Check(item);
            else if (value.ValueKind == JsonValueKind.String)
                _ = value.GetString(); // Check Unicode before using any metadata or arguments.
        }
    }

    // Private pipe framing is length-prefixed. The public stdio interface
    // separately uses newline-delimited UTF-8 JSON-RPC, as required by MCP.
    internal static async Task<JsonElement> ReceiveAsync(Stream pipe, CancellationToken token)
    {
        var prefix = new byte[4];
        await pipe.ReadExactlyAsync(prefix, token).ConfigureAwait(false);
        int size = BinaryPrimitives.ReadInt32LittleEndian(prefix);
        if (size is < 2 or > Limit) throw new InvalidDataException();
        var body = new byte[size];
        await pipe.ReadExactlyAsync(body, token).ConfigureAwait(false);
        return Parse(body);
    }

    internal static async Task SendAsync(Stream pipe, JsonObject message, CancellationToken token)
    {
        var bytes = Encoding.UTF8.GetBytes(message.ToJsonString());
        if (bytes.Length > Limit) throw new InvalidDataException();
        var prefix = new byte[4];
        BinaryPrimitives.WriteInt32LittleEndian(prefix, bytes.Length);
        token.ThrowIfCancellationRequested();
        await pipe.WriteAsync(prefix, token).ConfigureAwait(false);
        await pipe.WriteAsync(bytes, token).ConfigureAwait(false);
    }
}
