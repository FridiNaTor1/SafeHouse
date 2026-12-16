using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Microsoft.Win32.SafeHandles;

namespace SlySdk.Native;

// Only validated, public fields can reach the IDE, CLI or build logs.
internal sealed record DevInspection(int Pid, string Runtime, string Channel, int Protocol,
    bool Read, bool Write, int MaxFrame, string[] Methods, bool InWorld, ulong Frame, uint WorldSerial,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] DevWorld? World = null);
internal sealed record DevWorld(int Record, bool Truncated, bool Paused, DevEntity[] Entities,
    float[]? PlayerPosition, float[]? PlayerVelocity, float[]? PlayerMatrix, DevCamera? Camera);
internal sealed record DevEntity(int Oid, int Cid, bool Controlled, float[] Position);
internal sealed record DevSelection(DevInspection Inspection, DevEntity Entity, float[] Matrix);
internal sealed record DevCamera(float[] Position, float[] Forward, float[] Up, float FovY, string Mode);
internal sealed record DevEvent(ulong Sequence, ulong Frame, uint WorldSerial, int Record, string Kind, string ModId);
internal sealed record DevEventPage(string Stream, DevEvent[] Events, ulong Next, ulong Dropped, bool More);
internal sealed record DevProfile(int Pid, uint WorldSerial, ulong Frame, ulong Ticks, ulong ElapsedNs,
    ulong PeakNs, ulong BudgetNs, ulong Overruns, uint HostCallLimit, uint ServiceCallLimit, uint UpdateInstructionLimit,
    DevModProfile[] Mods);
internal sealed record DevModProfile(string ModId, string Kind, bool Active, ulong Callbacks, ulong HostCalls,
    ulong ServiceCalls, ulong Skipped, ulong ElapsedNs, ulong PeakNs, ulong MemoryBytes, string Reason);
internal sealed class DevStreamChangedException() : InvalidOperationException(
    "The SafeHouse event stream changed. Read the history again without a stream or cursor.");

internal static partial class DevClient
{
    private const int MaxFrame = 65536;
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);
    private static readonly string[] Methods = ["runtime.ping", "runtime.getVersion", "runtime.getCapabilities", "engine.getState"];

    private static readonly string[] WorldMethods = [.. Methods, "world.getCurrent", "world.listEntities",
        "entity.getTransform", "player.getState", "camera.getState"];
    private static readonly string[] CameraMethods = [.. WorldMethods, "camera.preview", "camera.reset"];
    private static readonly string[] ReloadMethods = [.. WorldMethods, "package.reload"];
    private static readonly string[] EventMethods = ["events.subscribe", "events.poll", "events.unsubscribe"];
    private const string ProfileMethod = "runtime.getProfile";
    private const int ProfilePageSize = 128;
    // Six requests authenticate the client and pin a snapshot within a 32-call session.
    private const int MaxProfilePages = 32 - 6;
    private static readonly string[] ProfileCounters = ["frame", "ticks", "elapsedNs", "peakNs", "budgetNs",
        "overruns", "hostCallLimit", "serviceCallLimit", "updateInstructionLimit"];
    private const int EventPageSize = 16;
    private abstract record ReadRequest;
    private sealed record EventRequest(string? Stream, ulong Cursor) : ReadRequest;
    private sealed record ProfileRequest : ReadRequest;
    private sealed record SelectionRequest(Func<DevInspection, CancellationToken, Task<DevEntity?>> Choose) : ReadRequest;
    private sealed record SessionResult(DevInspection? Inspection = null, GuestReload.Result? Reload = null,
        DevEventPage? Events = null, DevProfile? Profile = null, DevSelection? Selection = null,
        DebugReport? Debug = null, FrameCapture? Capture = null);
    internal const int SelectionSeconds = 10;
    internal const int PreviewSeconds = 8;
    private sealed record CameraRequest(float FovY, int Seconds, uint? WorldSerial, IProgress<int>? Remaining);

    private static string SessionDirectory()
    {
        string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        string root = Path.Combine(local, "SlyForge");
        string sessions = Path.Combine(root, "Sessions");
        if (!Path.IsPathFullyQualified(local) || local.StartsWith(@"\\", StringComparison.Ordinal) ||
            IsLink(root) || IsLink(sessions)) throw new InvalidDataException();
        return sessions;
    }

    private static bool IsLink(string path) => (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0;

    // Discovery is a list of candidates. A server must prove ownership again on the connected pipe.
    internal static int[] Discover()
    {
        if (!OperatingSystem.IsWindows()) throw new InvalidOperationException("Developer sessions require Windows.");
        List<int> found = [];
        try {
            string root = SessionDirectory();
            foreach (var file in Directory.EnumerateFiles(root, "*.json").Take(256)) {
                if (!int.TryParse(Path.GetFileNameWithoutExtension(file), NumberStyles.None,
                    CultureInfo.InvariantCulture, out int pid) || pid <= 0 ||
                    Path.GetFileName(file) != FormattableString.Invariant($"{pid}.json")) continue;
                try {
                    ReadSession(file, pid);
                    if (SameUser(pid)) found.Add(pid);
                } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException
                    or JsonException or ArgumentException or InvalidOperationException or FormatException or OverflowException) {
                    // Ignore incomplete, expired or malformed entries without printing their contents.
                }
            }
        } catch (DirectoryNotFoundException) {
            return [];
        } catch (FileNotFoundException) {
            return [];
        } catch (Exception) {
            throw new InvalidOperationException("Cannot read the local SlyForge session directory.");
        }
        found.Sort();
        return found.ToArray();
    }

    private static (string Pipe, string Token) ReadSession(string file, int pid)
    {
        if (pid <= 0 || IsLink(file)) throw new InvalidDataException();
        using var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        long size = stream.Length;
        if (size is <= 0 or > 1024) throw new InvalidDataException();
        byte[] bytes = new byte[size];
        stream.ReadExactly(bytes);
        using var json = Parse(bytes);
        var entry = json.RootElement;
        RequireFields(entry, "pid", "pipe", "token");
        string pipe = entry.GetProperty("pipe").GetString() ?? "";
        string token = entry.GetProperty("token").GetString() ?? "";
        string prefix = FormattableString.Invariant($"SlyForge-{pid}-");
        if (entry.GetProperty("pid").GetInt32() != pid ||
            !pipe.StartsWith(prefix, StringComparison.Ordinal) || pipe.Length != prefix.Length + 32 ||
            !pipe.Skip(prefix.Length).All(char.IsAsciiHexDigitLower) ||
            token.Length != 64 || !token.All(char.IsAsciiHexDigitLower)) throw new InvalidDataException();
        return (pipe, token);
    }

    [DllImport("kernel32.dll")]
    private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe, out int pid);

    [DllImport("kernel32.dll")]
    private static extern SafeProcessHandle OpenProcess(uint access, bool inherit, int pid);

    [DllImport("advapi32.dll")]
    private static extern bool OpenProcessToken(SafeProcessHandle process, uint access, out SafeAccessTokenHandle token);

    [SupportedOSPlatform("windows")]
    private static bool SameUser(int pid)
    {
        const uint QueryLimitedInformation = 0x1000, TokenQuery = 8;
        using var process = OpenProcess(QueryLimitedInformation, false, pid);
        if (process.IsInvalid || !OpenProcessToken(process, TokenQuery, out var token)) return false;
        using (token)
        using (var server = new WindowsIdentity(token.DangerousGetHandle()))
        using (var current = WindowsIdentity.GetCurrent())
            return current.User is { } own && server.User is { } peer && own.Equals(peer);
    }

    internal static async Task<DevInspection> InspectAsync(int pid, CancellationToken cancellationToken = default)
        => (await RunSession(pid, null, null, cancellationToken).ConfigureAwait(false)).Inspection
            ?? throw new InvalidOperationException("Missing inspection response.");

    // Choose an actual row from this callback's snapshot. A result is a historical readback, never a reusable handle.
    internal static async Task<DevSelection?> SelectAsync(int pid,
        Func<DevInspection, CancellationToken, Task<DevEntity?>> choose, CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(choose);
        return (await RunSession(pid, null, null, cancellationToken, new SelectionRequest(choose))
            .ConfigureAwait(false)).Selection;
    }

    internal static async Task<DevEventPage> EventsAsync(int pid, string? stream = null, ulong cursor = 0,
        CancellationToken cancellationToken = default)
    {
        if (stream == null ? cursor != 0 : !ValidHandle(stream))
            throw new ArgumentException("Supply a valid event stream to resume history.", nameof(stream));
        return (await RunSession(pid, null, null, cancellationToken, new EventRequest(stream, cursor)).ConfigureAwait(false)).Events
            ?? throw new InvalidOperationException("Missing event history response.");
    }

    internal static async Task<DevProfile> ProfileAsync(int pid, CancellationToken cancellationToken = default)
        => (await RunSession(pid, null, null, cancellationToken, new ProfileRequest()).ConfigureAwait(false)).Profile
            ?? throw new InvalidOperationException("Missing runtime profile response.");

    internal static async Task<GuestReload.Result> ReloadAsync(int pid, GuestReload.Request request, CancellationToken token)
        => (await RunSession(pid, null, request, token).ConfigureAwait(false)).Reload
            ?? throw new InvalidOperationException("Missing package reload response.");

    internal static Task PreviewCameraAsync(int pid, float fovY, int seconds, CancellationToken reset,
        uint? worldSerial = null, IProgress<int>? remaining = null)
    {
        if (!float.IsFinite(fovY) || fovY is < 20 or > 110 || seconds is < 1 or > PreviewSeconds)
            throw new ArgumentOutOfRangeException(nameof(fovY), "Use 20–110 degrees and 1–8 seconds.");
        return RunSession(pid, new(fovY, seconds, worldSerial, remaining), null, reset);
    }

    private static async Task<SessionResult> RunSession(int pid, CameraRequest? preview, GuestReload.Request? reload,
        CancellationToken cancellationToken, ReadRequest? read = null)
    {
        if (!OperatingSystem.IsWindows()) throw new InvalidOperationException("Developer sessions require Windows.");
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        deadline.CancelAfter(TimeSpan.FromSeconds(read is SelectionRequest or DebugRequest ? 14 : 5));
        bool writeStarted = false;
        try {
            deadline.Token.ThrowIfCancellationRequested();
            string file = Path.Combine(SessionDirectory(), FormattableString.Invariant($"{pid}.json"));
            var session = ReadSession(file, pid);
            using var pipe = new NamedPipeClientStream(".", session.Pipe, PipeDirection.InOut,
                PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly, TokenImpersonationLevel.Anonymous);
            await pipe.ConnectAsync(1500, deadline.Token).ConfigureAwait(false);
            if (!GetNamedPipeServerProcessId(pipe.SafePipeHandle, out int server) || server != pid || !SameUser(pid))
                throw new InvalidDataException();

            object credentials = read switch {
                EventRequest => new { token = session.Token, events = true },
                ProfileRequest => new { token = session.Token, profile = true },
                DebugRequest => new { token = session.Token, debug = true },
                CaptureRequest => new { token = session.Token, capture = true },
                _ => new { token = session.Token }
            };
            var hello = await Call(pipe, 1, "session.hello", credentials, deadline.Token).ConfigureAwait(false);
            RequireFields(hello, "authenticated");
            if (!hello.GetProperty("authenticated").GetBoolean()) throw new InvalidDataException();

            var ping = await Call(pipe, 2, Methods[0], null, deadline.Token).ConfigureAwait(false);
            RequireFields(ping, "pong");
            if (!ping.GetProperty("pong").GetBoolean()) throw new InvalidDataException();

            var version = await Call(pipe, 3, Methods[1], null, deadline.Token).ConfigureAwait(false);
            RequireFields(version, "runtime", "protocol", "channel");
            int protocol = version.GetProperty("protocol").GetInt32();
            if (version.GetProperty("runtime").GetString() != "SafeHouse" ||
                version.GetProperty("channel").GetString() != "development" ||
                protocol is not (1 or 2 or 3 or 4)) throw new InvalidDataException();
            var expected = protocol switch { 1 => Methods, 2 => WorldMethods, 3 => CameraMethods, _ => ReloadMethods };
            if (read != null && protocol == 1) throw new InvalidDataException();
            if (read is EventRequest) expected = [.. expected, .. EventMethods];
            if (read is ProfileRequest) expected = [.. expected, ProfileMethod];
            if (read is CaptureRequest) expected = [.. expected, "profile.capture"];
            if (read is DebugRequest) {
                if (protocol != 2) throw new InvalidDataException();
                expected = [.. expected, .. DebugMethods];
            }

            var caps = await Call(pipe, 4, Methods[2], null, deadline.Token).ConfigureAwait(false);
            RequireFields(caps, "read", "write", "maxFrame", "methods");
            var methods = caps.GetProperty("methods");
            bool write = caps.GetProperty("write").GetBoolean();
            if (!caps.GetProperty("read").GetBoolean() || write != (protocol is 3 or 4 || read is DebugRequest) ||
                caps.GetProperty("maxFrame").GetInt32() != MaxFrame || methods.GetArrayLength() != expected.Length ||
                !methods.EnumerateArray().Select(m => m.GetString()).ToHashSet().SetEquals(expected))
                throw new InvalidDataException();

            if (read is EventRequest events)
                return new(Events: await ReadEvents(pipe, events, session.Token, deadline.Token).ConfigureAwait(false));
            if (read is DebugRequest debug)
                return new(Debug: await ReadDebug(pipe, debug, deadline.Token).ConfigureAwait(false));
            if (read is CaptureRequest capture)
                return new(Capture: await ReadCapture(pipe, capture, deadline.Token).ConfigureAwait(false));

            var state = await Call(pipe, 5, Methods[3], null, deadline.Token).ConfigureAwait(false);
            RequireFields(state, "inWorld", "frame", "worldSerial");
            var inspection = new DevInspection(pid, "SafeHouse", "development", protocol, true, write, MaxFrame,
                [.. expected], state.GetProperty("inWorld").GetBoolean(), state.GetProperty("frame").GetUInt64(),
                state.GetProperty("worldSerial").GetUInt32());
            if (inspection.InWorld != (inspection.WorldSerial != 0)) throw new InvalidDataException();
            if (read is ProfileRequest) {
                if (!inspection.InWorld) throw new ProfileUnavailableException();
                var snapshot = await PinWorld(pipe, inspection, deadline.Token).ConfigureAwait(false);
                return new(Profile: await ReadProfile(pipe, pid, snapshot, session.Token, deadline.Token).ConfigureAwait(false));
            }
            if (reload != null) {
                if (protocol != 4 || !inspection.InWorld) throw new ReloadUnavailableException();
                var snapshot = await PinWorld(pipe, inspection, deadline.Token).ConfigureAwait(false);
                if (snapshot.Paused) throw new ReloadUnavailableException();
                deadline.Token.ThrowIfCancellationRequested();
                writeStarted = true;
                var reply = await Call(pipe, 7, "package.reload", new {
                    world = snapshot.World, modId = reload.ModId, digest = reload.Digest, stage = reload.Stage
                }, deadline.Token).ConfigureAwait(false);
                RequireFields(reply, "applied", "digest", "frame", "status");
                bool applied = reply.GetProperty("applied").GetBoolean();
                string? status = reply.GetProperty("status").GetString();
                ulong frame = reply.GetProperty("frame").GetUInt64();
                if (reply.GetProperty("digest").GetString() != reload.Digest || frame < snapshot.Frame ||
                    status is not ("applied" or "rejected" or "restartRequired") || applied != (status == "applied"))
                    throw new InvalidDataException();
                return new(inspection, new(applied, reload.Digest, frame, status));
            }
            if (preview != null) {
                if (protocol != 3 || !inspection.InWorld || (preview.WorldSerial != null && preview.WorldSerial != inspection.WorldSerial))
                    throw new CameraUnavailableException();
                var snapshot = await PinWorld(pipe, inspection, deadline.Token).ConfigureAwait(false);
                deadline.Token.ThrowIfCancellationRequested();
                writeStarted = true;
                await HoldPreview(pipe, snapshot.World, preview, cancellationToken).ConfigureAwait(false);
                return new(inspection);
            }
            if (read is SelectionRequest && !inspection.InWorld) throw new InvalidDataException();
            return protocol >= 2 && inspection.InWorld
                ? await ReadWorld(pipe, inspection, read as SelectionRequest, deadline.Token).ConfigureAwait(false)
                : new(inspection);
        } catch (DevStreamChangedException) {
            throw;
        } catch (DebugRequestException) {
            throw;
        } catch (ProfileUnavailableException) {
            throw new InvalidOperationException("Load a Test World with --dev-inspect to read guest profiling data.");
        } catch (ProfileTooLargeException) {
            throw new InvalidOperationException("The full mod profile exceeds the inspector's response budget. Active mods are unaffected.");
        } catch (ReloadUnavailableException) {
            throw new InvalidOperationException("Live reload unavailable. Use an unpaused Test World with --dev-inspect --dev-reload and an isolated guest library.");
        } catch (CameraUnavailableException) {
            throw new InvalidOperationException("Start a loaded Test World with --dev-inspect --dev-edit.");
        } catch (Exception) when (writeStarted) {
            if (reload != null) throw new GuestReload.UnconfirmedException();
            throw new InvalidOperationException("Camera preview or reset unconfirmed. The session was closed without retrying.");
        } catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested) {
            throw;
        } catch (Exception) when (read is DebugRequest) {
            throw new InvalidOperationException("Debug session closed. Check --dev-inspect --dev-debug and the isolated instrumented project.");
        } catch (Exception) when (read is CaptureRequest) {
            throw new InvalidOperationException("Frame capture unavailable. Check --dev-inspect and wait for enough simulation steps.");
        } catch (Exception e) when (e is TimeoutException or OperationCanceledException) {
            if (read is SelectionRequest) throw new TimeoutException("Live selection expired. Start a new selection.");
            throw new InvalidOperationException("SafeHouse did not respond in time.");
        } catch (Exception) when (read is SelectionRequest) {
            throw new InvalidOperationException("The selected Test World snapshot is unavailable. Start a new selection.");
        } catch (Exception) {
            // Neither JSON parser messages nor RPC error strings from a peer belong in a user log.
            throw new InvalidOperationException("Could not verify the SafeHouse developer session. Refresh and retry.");
        }
    }

    private sealed class CameraUnavailableException : Exception;
    private sealed class ReloadUnavailableException : Exception;
    private sealed class ProfileUnavailableException : Exception;
    private sealed class ProfileTooLargeException : Exception;

    private static async Task<DevProfile> ReadProfile(Stream pipe, int pid, Snapshot snapshot, string sessionToken,
        CancellationToken token)
    {
        var result = await Call(pipe, 7, ProfileMethod, new { world = snapshot.World }, token).ConfigureAwait(false);
        bool paged = result.TryGetProperty("next", out _);
        string[] fields = paged ? [.. ProfileCounters, "mods", "next", "total"] : [.. ProfileCounters, "mods"];
        RequireFields(result, fields);
        // The profiler reports the last completed simulation tick, which can precede the pinned frame.
        ulong frame = result.GetProperty("frame").GetUInt64();
        ulong ticks = result.GetProperty("ticks").GetUInt64();
        ulong elapsed = result.GetProperty("elapsedNs").GetUInt64();
        ulong peak = result.GetProperty("peakNs").GetUInt64();
        ulong budget = result.GetProperty("budgetNs").GetUInt64();
        ulong overruns = result.GetProperty("overruns").GetUInt64();
        uint hostLimit = result.GetProperty("hostCallLimit").GetUInt32();
        uint serviceLimit = result.GetProperty("serviceCallLimit").GetUInt32();
        uint updateLimit = result.GetProperty("updateInstructionLimit").GetUInt32();
        // A legacy response is bounded by MaxFrame. Verify the advertised size
        // of a paged profile before allocating any space for subsequent replies.
        int count = paged ? result.GetProperty("total").GetInt32() : result.GetProperty("mods").GetArrayLength();
        if (paged && (count <= ProfilePageSize || count > MaxProfilePages * ProfilePageSize))
            throw new InvalidDataException();
        if (budget != 2_000_000 || hostLimit != 128 || serviceLimit != 8 || updateLimit != 100_000 ||
            peak > elapsed || overruns > ticks) throw new InvalidDataException();

        var mods = new DevModProfile[count];
        HashSet<string> ids = new(StringComparer.Ordinal);
        var page = result;
        int cursor = 0, request = 7;
        while (true) {
            var rows = page.GetProperty("mods");
            int end = cursor + rows.GetArrayLength();
            if (paged && (page.GetProperty("total").GetInt32() != count ||
                page.GetProperty("next").GetInt32() != end || end != Math.Min(count, cursor + ProfilePageSize)))
                throw new InvalidDataException();
            foreach (var row in rows.EnumerateArray())
                mods[cursor++] = ReadModProfile(row, ids, count, sessionToken, snapshot.World);
            if (cursor == count) break;
            page = await Call(pipe, ++request, ProfileMethod,
                new { world = snapshot.World, cursor, count = ProfilePageSize }, token).ConfigureAwait(false);
            RequireFields(page, fields);
            foreach (string key in ProfileCounters)
                if (page.GetProperty(key).GetUInt64() != result.GetProperty(key).GetUInt64())
                    throw new InvalidDataException();
        }
        return new(pid, snapshot.Serial, frame, ticks, elapsed, peak, budget, overruns, hostLimit, serviceLimit, updateLimit, mods);
    }

    private static DevModProfile ReadModProfile(JsonElement row, HashSet<string> ids, int count,
        string sessionToken, string world)
    {
        RequireFields(row, "modId", "kind", "active", "callbacks", "hostCalls", "serviceCalls", "skipped",
            "elapsedNs", "peakNs", "memoryBytes", "reason");
        string? id = row.GetProperty("modId").GetString();
        string? kind = row.GetProperty("kind").GetString();
        bool active = row.GetProperty("active").GetBoolean();
        ulong callbacks = row.GetProperty("callbacks").GetUInt64();
        ulong calls = row.GetProperty("hostCalls").GetUInt64();
        ulong services = row.GetProperty("serviceCalls").GetUInt64();
        ulong skipped = row.GetProperty("skipped").GetUInt64();
        ulong duration = row.GetProperty("elapsedNs").GetUInt64();
        ulong worst = row.GetProperty("peakNs").GetUInt64();
        ulong memory = row.GetProperty("memoryBytes").GetUInt64();
        string? reason = row.GetProperty("reason").GetString();
        if (id == null || id == sessionToken || id == world || !ids.Add(id) ||
            (id == "" ? count != 1 : !GuestLibrary.ValidId(id)) || kind is not ("hud" or "ability" or "vehicle") ||
            services > calls || worst > duration || memory > 16 * 1024 * 1024 ||
            (active ? reason != "" : memory != 0 || reason is not ("instructionLimit" or "hostCallLimit" or
                "invalidResponse" or "dependencyStopped" or "trap"))) throw new InvalidDataException();
        return new(id, kind, active, callbacks, calls, services, skipped, duration, worst, memory, reason);
    }

    // Each page owns one connection. On failure or cancellation, closing it releases the subscription.
    private static async Task<DevEventPage> ReadEvents(Stream pipe, EventRequest request, string sessionToken,
        CancellationToken token)
    {
        var start = await Call(pipe, 5, EventMethods[0], new { topic = "lifecycle" }, token).ConfigureAwait(false);
        RequireFields(start, "subscription", "stream");
        string subscription = Handle(start.GetProperty("subscription"));
        string stream = Handle(start.GetProperty("stream"));
        if (stream == subscription) throw new InvalidDataException();
        if (request.Stream != null && request.Stream != stream) throw new DevStreamChangedException();

        ulong cursor = request.Cursor;
        var result = await Call(pipe, 6, EventMethods[1], new { subscription, cursor, count = EventPageSize }, token)
            .ConfigureAwait(false);
        RequireFields(result, "events", "next", "dropped", "more");
        var rows = result.GetProperty("events");
        int count = rows.GetArrayLength();
        ulong dropped = result.GetProperty("dropped").GetUInt64();
        ulong next = result.GetProperty("next").GetUInt64();
        bool more = result.GetProperty("more").GetBoolean();
        // An overwrite implies the entire 64-entry ring is available, including another page.
        if (count > EventPageSize || (more && (count != EventPageSize || next == ulong.MaxValue)) ||
            (dropped > 0 && !more) || next != checked(cursor + dropped + (ulong)count))
            throw new InvalidDataException();

        var events = new DevEvent[count];
        for (int i = 0; i < count; ++i) {
            var row = rows[i];
            RequireFields(row, "sequence", "frame", "worldSerial", "record", "kind", "modId");
            ulong sequence = row.GetProperty("sequence").GetUInt64();
            ulong frame = row.GetProperty("frame").GetUInt64();
            uint serial = row.GetProperty("worldSerial").GetUInt32();
            int record = row.GetProperty("record").GetInt32();
            string? kind = row.GetProperty("kind").GetString();
            string? modId = row.GetProperty("modId").GetString();
            if (sequence != cursor + dropped + (ulong)i + 1 || serial == 0 || record < 0 ||
                kind is not ("world.loaded" or "world.unloaded" or "world.paused" or "world.resumed" or
                    "mod.started" or "mod.stopped" or "mod.failed" or "reload.applied" or "reload.rejected" or
                    "reload.restartRequired") || modId == null || modId == sessionToken || modId == subscription ||
                (kind.StartsWith("world.", StringComparison.Ordinal) ? modId != "" : !GuestLibrary.ValidId(modId)))
                throw new InvalidDataException();
            events[i] = new(sequence, frame, serial, record, kind, modId);
        }

        var end = await Call(pipe, 7, EventMethods[2], new { subscription }, token).ConfigureAwait(false);
        RequireFields(end, "unsubscribed");
        if (!end.GetProperty("unsubscribed").GetBoolean()) throw new InvalidDataException();
        return new(stream, events, next, dropped, more);
    }

    // Reset on this pipe even when the user stops early. Never reconnect to repeat a mutation.
    private static async Task HoldPreview(Stream pipe, string world, CameraRequest preview, CancellationToken reset)
    {
        using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        int id = 7;
        var result = await Call(pipe, id++, "camera.preview", new { world, fovY = preview.FovY }, limit.Token).ConfigureAwait(false);
        RequireFields(result, "active", "fovY");
        if (!result.GetProperty("active").GetBoolean() || result.GetProperty("fovY").GetSingle() != preview.FovY)
            throw new InvalidDataException();
        for (int left = preview.Seconds; left > 0 && !reset.IsCancellationRequested; --left) {
            preview.Remaining?.Report(left);
            try { await Task.Delay(1000, reset).ConfigureAwait(false); }
            catch (OperationCanceledException) when (reset.IsCancellationRequested) { break; }
            if (left == 1 || reset.IsCancellationRequested) break;
            var ping = await Call(pipe, id++, "runtime.ping", null, limit.Token).ConfigureAwait(false);
            RequireFields(ping, "pong");
            if (!ping.GetProperty("pong").GetBoolean()) throw new InvalidDataException();
        }
        var restored = await Call(pipe, id, "camera.reset", new { world }, limit.Token).ConfigureAwait(false);
        RequireFields(restored, "active", "fovY");
        if (restored.GetProperty("active").GetBoolean() || restored.GetProperty("fovY").ValueKind != JsonValueKind.Null)
            throw new InvalidDataException();
    }

    private sealed record Snapshot(string World, ulong Frame, uint Serial, int Record, int Count, bool Truncated, bool Paused);

    private static async Task<Snapshot> PinWorld(Stream pipe, DevInspection inspection, CancellationToken token)
    {
        var snapshot = await Call(pipe, 6, "world.getCurrent", null, token).ConfigureAwait(false);
        RequireFields(snapshot, "world", "frame", "worldSerial", "record", "count", "truncated", "paused");
        string world = Handle(snapshot.GetProperty("world"));
        ulong frame = snapshot.GetProperty("frame").GetUInt64();
        uint serial = snapshot.GetProperty("worldSerial").GetUInt32();
        int record = snapshot.GetProperty("record").GetInt32();
        int count = snapshot.GetProperty("count").GetInt32();
        bool truncated = snapshot.GetProperty("truncated").GetBoolean();
        bool paused = snapshot.GetProperty("paused").GetBoolean();
        if (serial != inspection.WorldSerial || frame < inspection.Frame || record < 0 || count is < 0 or > 4096)
            throw new InvalidDataException();
        return new(world, frame, serial, record, count, truncated, paused);
    }

    // A snapshot is valid only on this pipe. Neither handles nor partial pages leave the client.
    private static async Task<SessionResult> ReadWorld(Stream pipe, DevInspection inspection, SelectionRequest? select,
        CancellationToken token)
    {
        const int pageSize = 256;
        int id = 7;
        var (world, frame, serial, record, count, truncated, paused) =
            await PinWorld(pipe, inspection, token).ConfigureAwait(false);

        var player = await Call(pipe, id++, "player.getState", new { world }, token).ConfigureAwait(false);
        RequireFields(player, "entity", "position", "velocity");
        var controlled = player.GetProperty("entity");
        var center = player.GetProperty("position");
        string? entity = controlled.ValueKind == JsonValueKind.Null ? null : Handle(controlled);
        float[]? position = center.ValueKind == JsonValueKind.Null ? null : Vector(center);
        var speed = player.GetProperty("velocity");
        float[]? velocity = speed.ValueKind == JsonValueKind.Null ? null : Vector(speed);
        if ((entity == null) != (position == null) || (entity == null) != (velocity == null))
            throw new InvalidDataException();

        var view = await Call(pipe, id++, "camera.getState", new { world }, token).ConfigureAwait(false);
        DevCamera? camera = null;
        if (view.GetProperty("available").GetBoolean()) {
            RequireFields(view, "available", "position", "forward", "up", "fovY", "mode");
            string? mode = view.GetProperty("mode").GetString();
            if (mode is not ("default" or "follow" or "recon" or "lookAt" or "actuated" or "timed"
                or "free" or "attach" or "pair" or "unknown")) throw new InvalidDataException();
            float fov = view.GetProperty("fovY").GetSingle();
            if (!float.IsFinite(fov) || fov is <= 0 or >= 180) throw new InvalidDataException();
            camera = new DevCamera(Vector(view.GetProperty("position")), Vector(view.GetProperty("forward")),
                Vector(view.GetProperty("up")), fov, mode);
        } else RequireFields(view, "available");

        var entities = new DevEntity[count];
        HashSet<string> handles = [world];
        Dictionary<DevEntity, (string Handle, float[] Position)>? choices =
            select == null ? null : new(ReferenceEqualityComparer.Instance);
        DevEntity? owner = null;
        for (int cursor = 0; cursor < count;) {
            var page = await Call(pipe, id++, "world.listEntities", new { world, cursor, count = pageSize }, token)
                .ConfigureAwait(false);
            RequireFields(page, "entities", "next");
            var entries = page.GetProperty("entities");
            if (entries.GetArrayLength() != Math.Min(pageSize, count - cursor)) throw new InvalidDataException();
            foreach (var item in entries.EnumerateArray()) {
                RequireFields(item, "entity", "oid", "cid", "controlled", "position");
                string handle = Handle(item.GetProperty("entity"));
                bool active = item.GetProperty("controlled").GetBoolean();
                if (!handles.Add(handle) || active != (entity == handle)) throw new InvalidDataException();
                var row = new DevEntity(item.GetProperty("oid").GetInt32(), item.GetProperty("cid").GetInt32(),
                    active, Vector(item.GetProperty("position")));
                choices?.Add(row, (handle, (float[])row.Position.Clone()));
                if (active) owner = row;
                entities[cursor++] = row;
            }
            var next = page.GetProperty("next");
            if (cursor == count ? next.ValueKind != JsonValueKind.Null : next.GetInt32() != cursor)
                throw new InvalidDataException();
        }
        float[]? matrix = null;
        if (entity != null) {
            if (owner == null) throw new InvalidDataException();
            matrix = await ReadTransform(pipe, id++, entity, owner.Position, token).ConfigureAwait(false);
        }
        var pinned = inspection with {
            Frame = frame, WorldSerial = serial,
            World = new DevWorld(record, truncated, paused, entities, position, velocity, matrix, camera)
        };
        if (select == null) return new(pinned);

        using var choice = CancellationTokenSource.CreateLinkedTokenSource(token);
        choice.CancelAfter(TimeSpan.FromSeconds(SelectionSeconds));
        try {
            var pending = Task.Run(() => select.Choose(pinned, choice.Token), choice.Token);
            // The server allows 32 exchanges, 3 s idle and 15 s total. At most 25 setup requests,
            // six epoch-checked empty tail pages and one final transform. Never repin on this pipe.
            while (!pending.IsCompleted) {
                var pulse = Task.Delay(1600, choice.Token);
                if (await Task.WhenAny(pending, pulse).ConfigureAwait(false) == pending) break;
                await pulse.ConfigureAwait(false);
                if (id >= 32) throw new TimeoutException();
                var tail = await Call(pipe, id++, "world.listEntities", new { world, cursor = count, count = 1 },
                    choice.Token).ConfigureAwait(false);
                RequireFields(tail, "entities", "next");
                if (tail.GetProperty("entities").GetArrayLength() != 0 || tail.GetProperty("next").ValueKind != JsonValueKind.Null)
                    throw new InvalidDataException();
            }
            var selected = await pending.ConfigureAwait(false);
            choice.Token.ThrowIfCancellationRequested();
            if (selected == null) return new(pinned);
            if (!choices!.TryGetValue(selected, out var item) || !selected.Position.AsSpan().SequenceEqual(item.Position))
                throw new InvalidDataException();
            // Also refresh the controlled row: the epoch can change while the chooser is open.
            var transform = await ReadTransform(pipe, id, item.Handle, item.Position, token).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            return new(pinned, Selection: new(pinned, selected, transform));
        } finally {
            choice.Cancel();
        }
    }

    private static async Task<float[]> ReadTransform(Stream pipe, int id, string entity, float[] position,
        CancellationToken token)
    {
        var transform = await Call(pipe, id, "entity.getTransform", new { entity }, token).ConfigureAwait(false);
        RequireFields(transform, "matrix");
        var matrix = Vector(transform.GetProperty("matrix"), 16);
        if (!matrix.AsSpan(12, 3).SequenceEqual(position)) throw new InvalidDataException();
        return matrix;
    }

    internal static bool ValidHandle(string handle) => handle.Length == 16 && handle != "0000000000000000" &&
        handle.All(char.IsAsciiHexDigitLower);

    private static string Handle(JsonElement value)
    {
        if (value.GetString() is not { } handle || !ValidHandle(handle)) throw new InvalidDataException();
        return handle;
    }

    private static float[] Vector(JsonElement value, int length = 3)
    {
        if (value.GetArrayLength() != length) throw new InvalidDataException();
        var result = new float[length];
        for (int i = 0; i < length; ++i) {
            result[i] = value[i].GetSingle();
            if (!float.IsFinite(result[i])) throw new InvalidDataException();
        }
        return result;
    }

    private static JsonDocument Parse(byte[] bytes)
    {
        StrictUtf8.GetCharCount(bytes);
        return JsonDocument.Parse(bytes, new JsonDocumentOptions { MaxDepth = 8 });
    }

    // Exact shape at each level rejects unknown fields and duplicate names (including escaped names).
    private static void RequireFields(JsonElement obj, params string[] names)
    {
        if (obj.ValueKind != JsonValueKind.Object || obj.EnumerateObject().Count() != names.Length ||
            !names.All(key => obj.TryGetProperty(key, out _))) throw new InvalidDataException();
    }

    private static async Task<JsonElement> Call(Stream pipe, int id, string method, object? args, CancellationToken cancel)
    {
        var request = args is null
            ? JsonSerializer.SerializeToUtf8Bytes(new { jsonrpc = "2.0", id, method })
            : JsonSerializer.SerializeToUtf8Bytes(new { jsonrpc = "2.0", id, method, @params = args });
        byte[] header = new byte[4];
        BinaryPrimitives.WriteInt32LittleEndian(header, request.Length);
        await pipe.WriteAsync(header, cancel).ConfigureAwait(false);
        await pipe.WriteAsync(request, cancel).ConfigureAwait(false);
        await pipe.ReadExactlyAsync(header, cancel).ConfigureAwait(false);
        int size = BinaryPrimitives.ReadInt32LittleEndian(header);
        if (size is <= 0 or > MaxFrame) throw new InvalidDataException();
        byte[] reply = new byte[size];
        await pipe.ReadExactlyAsync(reply, cancel).ConfigureAwait(false);
        using var json = Parse(reply);
        var envelope = json.RootElement;
        if (envelope.GetProperty("jsonrpc").GetString() != "2.0" || envelope.GetProperty("id").GetInt32() != id)
            throw new InvalidDataException();
        if (DebugMethods.Contains(method) && envelope.TryGetProperty("error", out var debugError)) {
            RequireFields(envelope, "jsonrpc", "id", "error");
            RequireFields(debugError, "code", "message");
            throw new DebugRequestException(debugError.GetProperty("code").GetInt32());
        }
        if (method == ProfileMethod && envelope.TryGetProperty("error", out var profileError)) {
            RequireFields(envelope, "jsonrpc", "id", "error");
            RequireFields(profileError, "code", "message");
            if (profileError.GetProperty("message").ValueKind == JsonValueKind.String &&
                profileError.GetProperty("code").GetInt32() == -32010) throw new ProfileTooLargeException();
            throw new InvalidDataException();
        }
        if (method == "package.reload" && envelope.TryGetProperty("error", out var error)) {
            RequireFields(envelope, "jsonrpc", "id", "error");
            RequireFields(error, "code", "message");
            // These are pre-commit failures. A timeout or an unknown error remains unconfirmed.
            if (error.GetProperty("message").ValueKind == JsonValueKind.String &&
                error.GetProperty("code").GetInt32() is -32004 or -32008)
                throw new ReloadUnavailableException();
            throw new InvalidDataException();
        }
        RequireFields(envelope, "jsonrpc", "id", "result");
        return envelope.GetProperty("result").Clone();
    }
}
