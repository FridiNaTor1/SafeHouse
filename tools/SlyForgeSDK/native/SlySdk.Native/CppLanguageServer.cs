using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

internal sealed class CppLanguageServer : IDisposable
{
    private const int MessageLimit = 8 * 1024 * 1024;
    private const string CheckoutPrefix = "safehouse/";
    private const string GarageHeader = SdkHeaders.Prefix + "sly/garage.h";
    private const string GarageIcons = SdkHeaders.Prefix + "sly/detail/garage_icons.h";
    internal int LineOffset { get; private set; }
    private int fragmentLines;
    private readonly DirectoryInfo workspace;
    private readonly bool ownsWorkspace;
    private readonly Process process;
    private readonly string compiler;
    private readonly ConcurrentDictionary<int, TaskCompletionSource<JsonElement>> replies = new();
    private readonly SemaphoreSlim writer = new(1, 1);
    private readonly Dictionary<string, string> files = new(StringComparer.OrdinalIgnoreCase);
    private string? openFile;
    private string? openText;
    private int version;
    internal event Action<JsonElement>? Published;
    // Set before sending to avoid dropping diagnostics for a very fast parse.
    private (string Uri, string Text, int Version)? pending;
    internal bool IsCurrent(string path, string text, string uri, int documentVersion) =>
        pending is { } p && p.Version == documentVersion && p.Text == text && p.Uri == UriFor(LocalPath(path))
        && Uri.TryCreate(uri, UriKind.Absolute, out var actual) && actual == new Uri(p.Uri);
    private int nextId;
    private int disposed;

    private CppLanguageServer(DirectoryInfo workspace, bool ownsWorkspace, Process process, string executable)
    {
        this.workspace = workspace;
        this.ownsWorkspace = ownsWorkspace;
        this.process = process;
        var sibling = Path.Combine(Path.GetDirectoryName(executable)!, "clang++.exe");
        compiler = File.Exists(sibling) ? sibling : "clang++";
        process.ErrorDataReceived += static (_, _) => { };
        process.BeginErrorReadLine();
        _ = Task.Run(ReadMessages);
    }

    internal static string? Find(string? configured)
    {
        if (!string.IsNullOrWhiteSpace(configured) && Path.IsPathFullyQualified(configured) && File.Exists(configured))
            return configured;

        var tools = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "SafeHouse-Sly3-PAL-Tools");
        var candidates = new[] { SafeHouseNativeBuild.BundledClangd }.Concat(InstalledToolchains(tools))
            .Concat([
                Path.Combine(AppContext.BaseDirectory, "Toolchains", "bin", "clangd.exe"),
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "LLVM", "bin", "clangd.exe")
            ])
            .Concat((Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)
                .Select(path => path.Trim('"')).Where(Path.IsPathFullyQualified).Select(path => Path.Combine(path, "clangd.exe")));
        return candidates.Where(Path.IsPathFullyQualified).FirstOrDefault(File.Exists);

        static IEnumerable<string> InstalledToolchains(string tools)
        {
            try
            {
                return Directory.GetDirectories(tools, "llvm-mingw-*").OrderDescending(StringComparer.OrdinalIgnoreCase)
                    .Select(directory => Path.Combine(directory, "bin", "clangd.exe"));
            }
            catch (Exception issue) when (issue is IOException or UnauthorizedAccessException) { return []; }
        }
    }

    internal static Task<CppLanguageServer> StartAsync(string executable, CancellationToken token)
    {
        var workspace = Directory.CreateTempSubdirectory("slyforge-clangd-");
        return StartAsync(executable, workspace, workspace.FullName, ownsWorkspace: true, token);
    }

    internal static Task<CppLanguageServer> StartCheckoutAsync(string executable, string source, string build, CancellationToken token)
    {
        var workspace = new DirectoryInfo(source);
        var buildDirectory = Path.GetFullPath(build);
        if (!workspace.Exists || !File.Exists(Path.Combine(buildDirectory, "compile_commands.json")))
            throw new InvalidDataException("Configure the SafeHouse build to generate compile_commands.json first.");
        return StartAsync(executable, workspace, buildDirectory, ownsWorkspace: false, token);
    }

    private static async Task<CppLanguageServer> StartAsync(string executable, DirectoryInfo workspace, string build,
        bool ownsWorkspace, CancellationToken token)
    {
        try
        {
            var start = new ProcessStartInfo(executable)
            {
                WorkingDirectory = workspace.FullName,
                UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true
            };
            foreach (var argument in new[]
            {
                ownsWorkspace ? "--background-index" : "--background-index=false",
                "--enable-config=false", "--header-insertion=never",
                "--completion-parse=always", "--completion-style=detailed", "--limit-results=70", "--pch-storage=memory",
                $"--compile-commands-dir={build}"
            })
                start.ArgumentList.Add(argument);
            var process = Process.Start(start) ?? throw new IOException("Unable to start clangd.");
            var server = new CppLanguageServer(workspace, ownsWorkspace, process, executable);
            try
            {
                var root = UriFor(workspace.FullName);
                await server.RequestAsync("initialize", new
                {
                    processId = Environment.ProcessId, rootUri = root,
                    workspaceFolders = new[] { new { uri = root, name = "SlyForge C++" } },
                    capabilities = new
                    {
                        general = new { positionEncodings = new[] { "utf-16" } },
                        offsetEncoding = new[] { "utf-16" },
                        textDocument = new
                        {
                            publishDiagnostics = new { versionSupport = true, codeActionsInline = true },
                            completion = new { completionItem = new { snippetSupport = false } },
                            hover = new { contentFormat = new[] { "markdown", "plaintext" } }
                        }
                    }
                }, token).ConfigureAwait(false);
                await server.NotifyAsync("initialized", new { }, token).ConfigureAwait(false);
                return server;
            }
            catch { server.Dispose(); throw; }
        }
        catch
        {
            if (ownsWorkspace) DeleteWorkspace(workspace);
            throw;
        }
    }

    internal async Task SyncAsync(IReadOnlyDictionary<string, string> sources, string selected, CancellationToken token, bool refresh = false)
    {
        if (!ownsWorkspace) throw new InvalidOperationException("Project mirroring requires an isolated C++ workspace.");
        if (!sources.ContainsKey(selected)) throw new InvalidDataException("The selected C++ file is outside the project.");
        var guest = GuestWorkspace.EntrySource(sources.Keys) != null;
        if (guest)
        {
            // Mirror the verified kit once, with its original directory structure. A
            // header must see its siblings even when it is the first tab opened.
            var snapshot = new Dictionary<string, string>(sources, StringComparer.OrdinalIgnoreCase);
            foreach (var header in SdkHeaders.All)
                if (!snapshot.ContainsKey(header))
                    snapshot.Add(header, files.TryGetValue(header, out var cached) ? cached : SdkHeaders.Read(header));
            sources = snapshot;
        }
        var changed = new List<(string Path, int Change)>();
        // A completion can reuse a stale preamble on an open translation unit after a header edit.
        var rebuildPreamble = sources.Any(source => !string.Equals(source.Key, selected, StringComparison.OrdinalIgnoreCase)
            && (!files.TryGetValue(source.Key, out var stored) || stored != source.Value))
            || files.Keys.Any(path => !sources.ContainsKey(path));
        if (openFile is not null && (rebuildPreamble || !string.Equals(openFile, selected, StringComparison.OrdinalIgnoreCase)))
            await CloseOpenFileAsync(token).ConfigureAwait(false);

        foreach (var removed in files.Keys.Where(path => !sources.ContainsKey(path)).ToArray())
        {
            File.Delete(LocalPath(removed));
            files.Remove(removed);
            changed.Add((removed, 3));
        }
        foreach (var (path, text) in sources)
        {
            bool existed = files.TryGetValue(path, out var old);
            if (existed && old == text) continue;
            string file = LocalPath(path);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            await File.WriteAllTextAsync(file, text, token).ConfigureAwait(false);
            files[path] = text;
            changed.Add((path, existed ? 2 : 1));
        }
        if (changed.Any(change => change.Change != 2))
        {
            var compileCommands = files.Keys.Select(path => new
            {
                directory = workspace.FullName,
                file = LocalPath(path),
                arguments = guest
                    ? GuestCommand(path)
                    : new[] { compiler, "-std=c++20", "-x", "c++", "-I", Path.Combine(workspace.FullName, "native"), "-c", LocalPath(path) }
            });
            await File.WriteAllTextAsync(Path.Combine(workspace.FullName, "compile_commands.json"),
                JsonSerializer.Serialize(compileCommands), token).ConfigureAwait(false);
            changed.Add(("compile_commands.json", 2));
        }
        if (changed.Count > 0)
        {
            await NotifyAsync("workspace/didChangeWatchedFiles", new
            {
                changes = changed.Select(change => new
                {
                    uri = UriFor(change.Path == "compile_commands.json"
                        ? Path.Combine(workspace.FullName, change.Path) : LocalPath(change.Path)),
                    type = change.Change
                })
            }, token).ConfigureAwait(false);
        }

        await SyncOpenFileAsync(selected, sources[selected], token, refresh).ConfigureAwait(false);
    }

    // The SDK helpers use C++ even when the project entry point is C.
    private bool UsesC(string path) => (!SdkHeaders.Is(path) || path == SdkHeaders.Prefix + "sly/sdk.h")
        && GuestWorkspace.UsesC(path, files.Keys);

    private string[] GuestCommand(string path)
    {
        bool c = UsesC(path);
        string language = c ? "c" : "c++";
        if (SdkHeaders.Is(path)) language += "-header";
        string[] context = path == GarageIcons ? ["-iquote", Path.GetDirectoryName(LocalPath(GarageHeader))!] : [];
        return ["clang", .. GuestBuild.Flags(workspace.FullName, c), .. context, "-x", language, "-c", LocalPath(path)];
    }

    // The icon list is a fragment inside a switch. Keep the entire function
    // in one clangd buffer (a precompiled preamble cannot end mid-function).
    // Only the LSP view gets the surrounding text.
    private string AnalysisText(string path, string text)
    {
        LineOffset = 0;
        if (path != GarageIcons) return text;
        const string include = "#include \"detail/garage_icons.h\"";
        string garage = files[GarageHeader];
        int at = garage.IndexOf(include, StringComparison.Ordinal);
        if (at < 0) throw new InvalidDataException("Missing garage icon include.");
        LineOffset = garage.AsSpan(0, at).Count('\n');
        fragmentLines = text.AsSpan().Count('\n') + 1;
        return garage[..at] + text + garage[(at + include.Length)..];
    }

    internal (string Path, int Line) DefinitionLocation(string path, int line)
    {
        if (path != GarageIcons || LineOffset == 0) return (path, line + 1);
        if (line < LineOffset) return (GarageHeader, line + 1);
        if (line >= LineOffset + fragmentLines) return (GarageHeader, line - fragmentLines + 2);
        return (path, line - LineOffset + 1);
    }

    internal async Task SyncCheckoutAsync(string selected, string text, CancellationToken token, bool refresh = false)
    {
        if (ownsWorkspace) throw new InvalidOperationException("Linked source buffers require a SafeHouse checkout.");
        if (!File.Exists(LocalPath(selected))) throw new FileNotFoundException("The selected source file is missing.", selected);
        if (openFile is not null && !string.Equals(openFile, selected, StringComparison.OrdinalIgnoreCase))
            await CloseOpenFileAsync(token).ConfigureAwait(false);
        await SyncOpenFileAsync(selected, text, token, refresh).ConfigureAwait(false);
    }

    private async Task CloseOpenFileAsync(CancellationToken token)
    {
        await NotifyAsync("textDocument/didClose", new { textDocument = new { uri = UriFor(LocalPath(openFile!)) } }, token).ConfigureAwait(false);
        pending = null;
        openFile = null;
        openText = null;
    }

    private async Task SyncOpenFileAsync(string selected, string text, CancellationToken token, bool refresh)
    {
        string uri = UriFor(LocalPath(selected));
        // The same buffer can become current again after visiting a non-C++ tab
        // or undoing an edit before the debounce timer fires.
        // clangd can suppress identical diagnostics for a no-op didChange.
        if (refresh && openFile != null && openText == text)
            await CloseOpenFileAsync(token).ConfigureAwait(false);
        if (openFile is not null && openText == text) return;
        string contents = AnalysisText(selected, text);
        pending = (uri, text, ++version);
        if (openFile is null)
        {
            await NotifyAsync("textDocument/didOpen", new
            {
                textDocument = new { uri, languageId = UsesC(selected) ? "c" : "cpp", version, text = contents }
            }, token).ConfigureAwait(false);
            openFile = selected;
            openText = text;
        }
        else
        {
            await NotifyAsync("textDocument/didChange", new
            {
                textDocument = new { uri, version }, contentChanges = new[] { new { text = contents } }
            }, token).ConfigureAwait(false);
            openText = text;
        }
    }

    internal Task<JsonElement> QueryAsync(string method, string path, int line, int character, CancellationToken token) =>
        method=="textDocument/documentSymbol"
            ? RequestAsync(method,new { textDocument = new { uri=UriFor(LocalPath(path)) } },token)
            : RequestAsync(method, new { textDocument = new { uri = UriFor(LocalPath(path)) }, position = new { line = line + LineOffset, character } }, token);

    internal string? ProjectPath(string uri)
    {
        if (!Uri.TryCreate(uri, UriKind.Absolute, out var location) || !location.IsFile) return null;
        var relative = Path.GetRelativePath(workspace.FullName, location.LocalPath).Replace('\\', '/');
        if (!ownsWorkspace)
        {
            if (relative is "." or ".." || relative.StartsWith("../", StringComparison.Ordinal)
                || Path.IsPathRooted(relative) || !File.Exists(location.LocalPath)) return null;
            return CheckoutPrefix + relative;
        }
        return files.Keys.FirstOrDefault(path => path.Equals(relative, StringComparison.OrdinalIgnoreCase))
            ?? (GuestWorkspace.EntrySource(files.Keys) != null ? SdkHeaders.ForFile(location.LocalPath) : null);
    }

    private string LocalPath(string path)
    {
        if (!ownsWorkspace)
        {
            if (!path.StartsWith(CheckoutPrefix, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Expected a linked SafeHouse source path.");
            path = path[CheckoutPrefix.Length..];
        }
        var folder = workspace.FullName;
        if (ownsWorkspace)
        {
            // Guest paths have exactly one directory and a validated filename.
            // Legacy translation units keep their original native/ boundary.
            folder = Path.Combine(folder, GuestWorkspace.Source(path) || SdkHeaders.Is(path) ? path.Split('/')[0] : "native");
        }
        var root = Path.TrimEndingDirectorySeparator(folder) + Path.DirectorySeparatorChar;
        var file = Path.GetFullPath(Path.Combine(workspace.FullName, path));
        if (!file.StartsWith(root, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Invalid C++ project path.");
        return file;
    }

    private static string UriFor(string path) => new Uri(path).AbsoluteUri;

    private async Task<JsonElement> RequestAsync(string method, object arguments, CancellationToken token)
    {
        if (process.HasExited) throw new IOException("clangd exited.");
        var id = Interlocked.Increment(ref nextId);
        var result = new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);
        replies.TryAdd(id, result);
        try
        {
            await WriteAsync(new { jsonrpc = "2.0", id, method, @params = arguments }, token).ConfigureAwait(false);
            return await result.Task.WaitAsync(token).ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            _ = CancelRequestAsync(id);
            throw;
        }
        finally { replies.TryRemove(id, out _); }
    }

    private async Task CancelRequestAsync(int id)
    {
        try { await NotifyAsync("$/cancelRequest", new { id }, default).ConfigureAwait(false); }
        catch (Exception issue) when (issue is IOException or InvalidOperationException) { }
    }

    private Task NotifyAsync(string method, object arguments, CancellationToken token) =>
        WriteAsync(new { jsonrpc = "2.0", method, @params = arguments }, token);

    private async Task WriteAsync(object message, CancellationToken token)
    {
        var data = JsonSerializer.SerializeToUtf8Bytes(message);
        var header = Encoding.ASCII.GetBytes($"Content-Length: {data.Length.ToString(CultureInfo.InvariantCulture)}\r\n\r\n");
        await writer.WaitAsync(token).ConfigureAwait(false);
        try
        {
            var input = process.StandardInput.BaseStream;
            // Once a message starts, finish its frame before observing the request cancellation.
            await input.WriteAsync(header).ConfigureAwait(false);
            await input.WriteAsync(data).ConfigureAwait(false);
            await input.FlushAsync().ConfigureAwait(false);
        }
        finally { writer.Release(); }
    }

    private async Task ReadMessages()
    {
        Exception? error = null;
        try
        {
            using var output = new BufferedStream(process.StandardOutput.BaseStream);
            while (ReadHeader(output) is { } length)
            {
                var bytes = new byte[length];
                await output.ReadExactlyAsync(bytes).ConfigureAwait(false);
                using var document = JsonDocument.Parse(bytes);
                var message = document.RootElement;
                if (!message.TryGetProperty("id", out var id))
                {
                    if (message.TryGetProperty("method", out var method) && method.GetString() == "textDocument/publishDiagnostics"
                        && message.TryGetProperty("params", out var diagnostics))
                        Published?.Invoke(diagnostics.Clone());
                    continue;
                }
                if (message.TryGetProperty("method", out _))
                {
                    await WriteAsync(new { jsonrpc = "2.0", id, error = new { code = -32601, message = "Unsupported client method" } }, default)
                        .ConfigureAwait(false);
                }
                else if (id.ValueKind == JsonValueKind.Number && id.TryGetInt32(out int request) && replies.TryRemove(request, out var result))
                {
                    if (message.TryGetProperty("result", out var response)) result.TrySetResult(response.Clone());
                    else result.TrySetException(new IOException("clangd rejected the current C++ request."));
                }
            }
        }
        catch (Exception issue) when (issue is IOException or InvalidOperationException or JsonException)
        {
            error = issue;
        }
        finally
        {
            foreach (var reply in replies.Values) reply.TrySetException(error ?? new IOException("clangd disconnected."));
        }
    }

    private static int? ReadHeader(Stream input)
    {
        var header = new StringBuilder();
        while (header.Length < 4096)
        {
            int current = input.ReadByte();
            if (current < 0) return null;
            header.Append((char)current);
            int count = header.Length;
            if (count < 4 || header[count - 4] != '\r' || header[count - 3] != '\n'
                || header[count - 2] != '\r' || header[count - 1] != '\n') continue;
            foreach (var line in header.ToString().Split("\r\n", StringSplitOptions.RemoveEmptyEntries))
            {
                const string key = "Content-Length:";
                if (line.StartsWith(key, StringComparison.OrdinalIgnoreCase) && int.TryParse(line.AsSpan(key.Length),
                        NumberStyles.Integer, CultureInfo.InvariantCulture, out int length) && length is > 0 and <= MessageLimit)
                    return length;
            }
            break;
        }
        throw new IOException("Invalid clangd message header.");
    }

    internal bool IsAlive => !process.HasExited;

    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        try
        {
            if (!process.HasExited) process.Kill();
            process.WaitForExit(2000);
        }
        catch (Exception issue) when (issue is InvalidOperationException or System.ComponentModel.Win32Exception) { }
        finally
        {
            process.Dispose();
            foreach (var reply in replies.Values) reply.TrySetCanceled();
            if (ownsWorkspace) DeleteWorkspace(workspace);
        }
    }

    private static void DeleteWorkspace(DirectoryInfo workspace)
    {
        try { workspace.Delete(recursive: true); }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException) { }
    }
}
