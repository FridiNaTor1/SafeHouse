using System.Globalization;
using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

internal static partial class DevClient
{
    private static readonly string[] DebugMethods = ["debug.attach", "debug.setBreakpoint", "debug.pause",
        "debug.step", "debug.inspect", "debug.resume", "debug.detach"];
    private sealed record DebugRequest(string Instance, string[] Actions) : ReadRequest;
    private sealed record CaptureRequest(int Frames) : ReadRequest;
    private sealed class DebugRequestException(int code) : InvalidOperationException(code switch {
        -32004 => "The debug session expired or its world changed.",
        -32007 => "The selected mod has no debug grant.",
        -32008 => "No instrumented checkpoint is available for this action. Check the task and pause state.",
        -32009 => "The guest did not reach the requested checkpoint in time. Session revoked.",
        -32011 => "The guest has not reached that source checkpoint. List sites with debug <pid> <mod-id>.",
        _ => "The runtime rejected the debug request."
    });

    internal sealed record DebugLocation(string Source, string Function, uint Line, uint Depth);
    internal sealed record DebugVariable(string Name, string Type, object Value);
    internal sealed record DebugStep(string Action, DebugLocation? Location, string? Reason,
        ulong? SimulationFrame, DebugVariable[]? Variables);
    internal sealed record DebugReport(string Instance, DebugLocation[] Sites, DebugStep[] Steps, string Status);
    internal sealed record CapturedFrame(ulong Tick, ulong Frame, ulong WallNs, ulong? ThreadCpuNs,
        ulong GuestNs, ulong Callbacks, ulong HostCalls, ulong ServiceCalls, ulong Skipped, ulong Overruns);
    internal sealed record FrameCapture(uint WorldSerial, CapturedFrame[] Frames, ulong? GpuNs, ulong BudgetNs);

    internal static async Task<FrameCapture> CaptureAsync(int pid, int frames, CancellationToken token = default)
    {
        if (frames is < 1 or > 120) throw new ArgumentException("Capture 1 to 120 completed simulation steps.");
        return (await RunSession(pid, null, null, token, new CaptureRequest(frames)).ConfigureAwait(false)).Capture
            ?? throw new InvalidDataException();
    }

    private static async Task<FrameCapture> ReadCapture(Stream pipe, CaptureRequest request, CancellationToken token)
    {
        var result = await Call(pipe, 5, "profile.capture", new { frames = request.Frames }, token).ConfigureAwait(false);
        RequireFields(result, "worldSerial", "frames", "gpuNs", "budgetNs");
        var rows = result.GetProperty("frames");
        if (rows.GetArrayLength() != request.Frames || result.GetProperty("worldSerial").GetUInt32() == 0 ||
            result.GetProperty("gpuNs").ValueKind != JsonValueKind.Null ||
            result.GetProperty("budgetNs").GetUInt64() != 2_000_000) throw new InvalidDataException();
        foreach (var row in rows.EnumerateArray())
            RequireFields(row, "tick", "frame", "wallNs", "threadCpuNs", "guestNs", "callbacks",
                          "hostCalls", "serviceCalls", "skipped", "overruns");
        var capture = result.Deserialize<FrameCapture>(JsonSerializerOptions.Web) ?? throw new InvalidDataException();
        ulong last = 0;
        foreach (var frame in capture.Frames) {
            if (frame.Tick == 0 || last != 0 && frame.Tick != last + 1 ||
                frame.Overruns > 1 || frame.ServiceCalls > frame.HostCalls) throw new InvalidDataException();
            last = frame.Tick;
        }
        return capture;
    }

    private static bool Symbol(string? value, int maxLength, bool source = false) =>
        !string.IsNullOrEmpty(value) && value.Length <= maxLength && value[0] != '.' &&
        value.All(c => char.IsAsciiLetterOrDigit(c) || c == '_' || source && c is '.' or '-');

    private static (string Source, uint Line) ParseBreakpoint(string action)
    {
        string[] pair = action.Split(':');
        if (pair.Length != 2 || !pair[0].StartsWith("break=", StringComparison.Ordinal) ||
            !Symbol(pair[0][6..], 63, true) ||
            !uint.TryParse(pair[1], NumberStyles.None, CultureInfo.InvariantCulture, out uint line) ||
            line is 0 or > 10_000_000)
            throw new ArgumentException("Use pause, inspect, into, over, out, resume or break=main.cpp:25.");
        return (pair[0][6..], line);
    }

    internal static async Task<DebugReport> DebugAsync(int pid, string instance, string[] actions,
                                                       CancellationToken token = default)
    {
        // Leave space for hello, ping, version, capabilities, attach and detach.
        if (!Symbol(instance, 64, true) || actions.Length > 26)
            throw new ArgumentException("Supply the required project ID and up to 26 debug actions.");
        foreach (string action in actions)
            if (action is not ("pause" or "inspect" or "into" or "over" or "out" or "resume")) ParseBreakpoint(action);
        return (await RunSession(pid, null, null, token, new DebugRequest(instance, [.. actions]))
            .ConfigureAwait(false)).Debug ?? throw new InvalidDataException();
    }

    private static DebugLocation ReadLocation(JsonElement location)
    {
        RequireFields(location, "source", "function", "line", "depth");
        var site = location.Deserialize<DebugLocation>(JsonSerializerOptions.Web) ?? throw new InvalidDataException();
        if (!Symbol(site.Source, 63, true) || !Symbol(site.Function, 47) || site.Line is 0 or > 10_000_000 ||
            site.Depth > 7) throw new InvalidDataException();
        return site;
    }

    private static DebugVariable[] ReadVariables(JsonElement values)
    {
        if (values.GetArrayLength() > 8) throw new InvalidDataException();
        List<DebugVariable> variables = [];
        foreach (var entry in values.EnumerateArray()) {
            RequireFields(entry, "name", "type", "value");
            string name = entry.GetProperty("name").GetString() ?? "";
            string type = entry.GetProperty("type").GetString() ?? "";
            if (!Symbol(name, 31) || variables.Any(v => v.Name == name)) throw new InvalidDataException();
            var value = entry.GetProperty("value");
            object scalar = type switch {
                "int" => value.GetInt32(),
                "unsigned" => value.GetUInt32(),
                "float" when float.IsFinite(value.GetSingle()) => value.GetSingle(),
                "bool" => value.GetBoolean(),
                _ => throw new InvalidDataException()
            };
            variables.Add(new(name, type, scalar));
        }
        return [.. variables];
    }

    private static async Task<DebugReport> ReadDebug(Stream pipe, DebugRequest request, CancellationToken token)
    {
        int id = 5;
        var attached = await Call(pipe, id++, "debug.attach", new { instance = request.Instance }, token).ConfigureAwait(false);
        RequireFields(attached, "session", "sites");
        string session = Handle(attached.GetProperty("session"));
        var entries = attached.GetProperty("sites");
        if (entries.GetArrayLength() is < 1 or > 64) throw new InvalidDataException();
        var sites = entries.EnumerateArray().Select(ReadLocation).ToArray();
        List<DebugStep> steps = [];
        foreach (string action in request.Actions) {
            if (action.StartsWith("break=", StringComparison.Ordinal)) {
                var (source, line) = ParseBreakpoint(action);
                var binding = await Call(pipe, id++, "debug.setBreakpoint", new { session, source, line }, token)
                    .ConfigureAwait(false);
                RequireFields(binding, "breakpoint", "location");
                Handle(binding.GetProperty("breakpoint"));
                var site = ReadLocation(binding.GetProperty("location"));
                if (site.Source != source || site.Line != line) throw new InvalidDataException();
                steps.Add(new("break", site, null, null, null));
                continue;
            }
            if (action == "resume") {
                var running = await Call(pipe, id++, "debug.resume", new { session }, token).ConfigureAwait(false);
                RequireFields(running, "status");
                if (running.GetProperty("status").GetString() != "running") throw new InvalidDataException();
                steps.Add(new(action, null, null, null, null));
                continue;
            }
            var stop = action switch {
                "inspect" => await Call(pipe, id++, "debug.inspect", new { session, frame = 0 }, token).ConfigureAwait(false),
                "pause" => await Call(pipe, id++, "debug.pause", new { session }, token).ConfigureAwait(false),
                _ => await Call(pipe, id++, "debug.step", new { session, mode = action }, token).ConfigureAwait(false)
            };
            string[] fields = ["location", "simulationFrame", "reason"];
            DebugVariable[]? variables = null;
            if (action == "inspect") {
                RequireFields(stop, [.. fields, "variables"]);
                variables = ReadVariables(stop.GetProperty("variables"));
            } else if (action == "pause") {
                RequireFields(stop, [.. fields, "ticket"]);
                Handle(stop.GetProperty("ticket"));
            } else RequireFields(stop, fields);
            var reason = stop.GetProperty("reason").GetString();
            if (reason is not ("breakpoint" or "step" or "pause")) throw new InvalidDataException();
            steps.Add(new(action, ReadLocation(stop.GetProperty("location")), reason,
                stop.GetProperty("simulationFrame").GetUInt64(), variables));
        }
        var end = await Call(pipe, id, "debug.detach", new { session }, token).ConfigureAwait(false);
        RequireFields(end, "status");
        if (end.GetProperty("status").GetString() != "detached") throw new InvalidDataException();
        return new(request.Instance, sites, [.. steps], "detached");
    }
}
