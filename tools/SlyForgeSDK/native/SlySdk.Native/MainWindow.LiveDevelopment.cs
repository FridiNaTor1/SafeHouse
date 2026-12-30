using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class LiveDevelopmentWindow : Window
{
    internal LiveDevelopmentWindow() => InitializeComponent();
}

public partial class MainWindow
{
    private LiveDevelopmentSession? liveDevelopment;

    private void OpenLiveDevelopment()
    {
        if (liveDevelopment is { View: var open })
        {
            if (open.WindowState == WindowState.Minimized) open.WindowState = WindowState.Normal;
            open.Activate();
            return;
        }
        var session = new LiveDevelopmentSession(this);
        liveDevelopment = session;
        session.View.Closed += (_, _) => { session.Dispose(); liveDevelopment = null; };
        session.View.Show();
        session.Tick();
    }

    private sealed partial class LiveDevelopmentSession : IDisposable
    {
        private readonly MainWindow host;
        internal readonly LiveDevelopmentWindow View;
        private readonly DispatcherTimer pulse = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(200) };
        private FileSystemWatcher? watcher;
        private CancellationTokenSource? checking;
        private int session = -1;
        private LiveTest? test;
        private bool disposed, reviewing, compiling, manual;
        private long due, poll, generation;
        private string? attempted, error, receipt;
        private string[] paths = [];
        private Dictionary<string,string> stamps = [];
        private readonly Dictionary<string,string> details = [];
        internal LiveDevelopmentBuild? Last { get; private set; }
        internal int Builds { get; private set; }
        internal bool Failed => error != null;
        private string T(string nl, string en) => host.T(nl, en);
        private bool Auto => View.Auto.IsChecked == true;
        private bool Dirty => host.modified || host.nativeWorldSession is { Dirty: true };
        private bool External => Last != null && Last.Revision != host.savedRevision;
        private bool SameTarget => session == host.projectSession && ReferenceEquals(test, host.liveTest);
        private bool Current => SameTarget && Last != null && Last.Revision == attempted &&
            ReferenceEquals(Last.Baseline, test?.ActiveAssets) && !Dirty && due == 0 && !compiling && error == null;

        internal LiveDevelopmentSession(MainWindow owner)
        {
            host = owner;
            View = new LiveDevelopmentWindow { Owner = owner, ShowActivated = !IsSmokeTest() };
            View.Auto.Click += (_, _) =>
            {
                if (Auto) Queue(0);
                else { due = 0; manual = false; generation++; checking?.Cancel(); }
                Render();
            };
            View.Rebuild.Click += (_, _) =>
            {
                if (!SameTarget || !View.Rebuild.IsEnabled || host.guestWorkspace == null) return;
                try
                {
                    if (host.modified) host.WriteProject(host.guestWorkspace.FileName, false);
                    manual = true;
                    Queue(0);
                }
                catch (Exception issue) { error = issue.Message; }
                Render();
            };
            View.Apply.Click += async (_, _) => await Run(false);
            View.CodeOnly.Click += async (_, _) => await Run(false, codeOnly:true);
            View.Restart.Click += async (_, _) => await Run(true);
            View.Resolve.Click += (_, _) => { if (SameTarget) host.ResolveDiskChange(); };
            pulse.Tick += (_, _) => Tick();
            pulse.Start();
        }

        public void Dispose()
        {
            disposed = true;
            pulse.Stop();
            watcher?.Dispose();
            checking?.Cancel();
            if (!reviewing) Last?.Dispose();
        }

        private string? Incompatible()
        {
            if (!host.IsGuestProject || host.guestWorkspace == null)
                return T("Open een opgeslagen C- of C++-mod om code en assets te volgen.",
                    "Open a saved C or C++ mod to watch code and assets.");
            if (host.HasUnsupportedGuestChanges) return host.UnsupportedGuestChanges;
            if (host.LevelBoundTest) return host.GuestLevelTestHint;
            if (ObjectSamples.Mode(host.project) != null)
                return T("Gebruik F5 voor een vlieg- of watertest.", "Use F5 for a flight or water test.");
            if (test != null && (test.Workspace != host.guestWorkspace || host.activeInstallation?.Region != test.Region))
                return T("De actieve live test hoort bij een ander project of een andere editie.",
                    "The running live test belongs to a different project or edition.");
            return null;
        }

        private void Bind()
        {
            watcher?.Dispose();
            watcher = null;
            Last?.Dispose();
            Last = null;
            attempted = receipt = error = null;
            stamps.Clear();
            ClearAssets();
            paths = [];
            session = host.projectSession;
            test = host.liveTest;
            due = poll = 0;
            manual = false;
            if (host.guestWorkspace is not { } ws) return;
            try
            {
                var bound = session;
                var monitor = ProjectDisk.Watch(ws.FileName, true, () =>
                    host.Dispatcher.InvokeAsync(() => { if (!disposed && bound == session && Auto) Queue(700); }));
                watcher = monitor;
                monitor.Error += (_, _) => host.Dispatcher.InvokeAsync(() =>
                {
                    if (watcher != monitor) return;
                    watcher = null;
                    monitor.Dispose();
                });
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException) { }
            if (Auto) Queue(150);
            poll = Environment.TickCount64 + 5000;
        }

        private void Queue(int delay)
        {
            generation++;
            due = Environment.TickCount64 + delay;
            checking?.Cancel();
        }

        internal void Tick()
        {
            if (disposed || reviewing) return;
            if (!SameTarget)
            {
                if (checking != null) { checking.Cancel(); return; }
                Bind();
            }
            if (test != null && Last != null && !ReferenceEquals(test.ActiveAssets, Last.Baseline))
            {
                if (Last.Info.Digest == test.ConfirmedDigest)
                    Last = Last with { Code = Last.Full, CodeInfo = Last.Info, Deferred = [], Replacement = null,
                        Baseline = test.ActiveAssets };
                else
                {
                    // A toolbar action accepted another private set while this panel was open.
                    Last.Dispose();
                    Last = null;
                    attempted = null;
                    if (Auto) Queue(0);
                }
            }
            var now = Environment.TickCount64;
            if (checking == null && (manual || Auto) && !Dirty && Incompatible() == null &&
                host.guestCancellation == null && test?.Busy != true && !host.inspectorBusy &&
                (due != 0 ? now >= due : now >= poll))
            {
                var force = manual;
                manual = false;
                due = 0;
                poll = now + 5000;
                _ = Check(force);
            }
            Render();
        }

        private async Task Check(bool force)
        {
            using var cancel = new CancellationTokenSource();
            checking = cancel;
            var ticket = generation;
            var file = host.guestWorkspace!.FileName;
            var guid = host.project!.Manifest["projectGuid"]?.ToString();
            var target = test?.BuildTarget;
            LiveDevelopmentBuild? next = null;
            bool Relevant() => !disposed && !reviewing && SameTarget && generation == ticket &&
                ReferenceEquals(target?.ActiveAssets, test?.ActiveAssets) && !cancel.IsCancellationRequested;
            try
            {
                var disk = await Task.Run(() => ProjectDisk.Open(file), cancel.Token);
                if (!Relevant() || Dirty || (!force && attempted == disk.Revision)) return;
                if (disk.Archive.Manifest["projectGuid"]?.ToString() != guid || disk.Guest == null)
                    throw new InvalidDataException(T("De projectidentiteit is gewijzigd. Open het project opnieuw.",
                        "Project identity changed. Reopen this project."));
                compiling = true;
                error = receipt = null;
                ClearAssets();
                var files = disk.Archive.Entries.Where(x => GuestWorkspace.Source(x.Key) ||
                    x.Key == GuestWorkspace.Manifest || x.Key.StartsWith("files/", StringComparison.Ordinal))
                    .ToDictionary(x => x.Key, x => GuestWorkspace.Hash(x.Value));
                paths = files.Keys.Union(stamps.Keys).Where(k => files.GetValueOrDefault(k) != stamps.GetValueOrDefault(k))
                    .Order().ToArray();
                attempted = disk.Revision;
                Builds++;
                Render();
                next = await Task.Run(() => LiveDevelopmentBuild.Compile(disk, target, cancel.Token), cancel.Token);
                if (!Relevant() || Dirty) { attempted = null; return; }
                Last?.Dispose();
                Last = next;
                next = null;
                stamps = files;
                DescribeAssets(disk.Archive, Last);
            }
            catch (OperationCanceledException) when (cancel.IsCancellationRequested) { attempted = null; }
            catch (Exception issue)
            {
                if (!Relevant()) { attempted = null; return; }
                error = issue.Message;
                if (!compiling || issue is IOException) attempted = null;
                if (issue is IOException && (issue.HResult & 0xFFFF) is 32 or 33 && Auto)
                    due = Environment.TickCount64 + 1200;
            }
            finally
            {
                next?.Dispose();
                compiling = false;
                checking = null;
                if (!disposed && SameTarget) Render();
            }
        }

        private void ClearAssets()
        {
            details.Clear();
            View.Thumbnail.Source = null;
            View.AssetPreview.Visibility = Visibility.Collapsed;
        }

        private void DescribeAssets(ProjectArchive archive, LiveDevelopmentBuild build)
        {
            foreach (var name in (paths.Length == 0 ? build.Files : paths).Union(build.Deferred))
            {
                if (!archive.Entries.TryGetValue(name, out var bytes) || !build.Files.Contains(name)) continue;
                var span = bytes.AsSpan();
                var size = span.Length < 1024 ? $"{span.Length}\u00A0B" : $"{span.Length / 1024d:0.#}\u00A0KiB";
                if (name.EndsWith(".glb")) details[name] = $"GLB 2.0 · {size}";
                if (name.EndsWith(".wav"))
                {
                    details[name] = $"WAV · {size}";
                    for (int p = 12; p <= span.Length - 8;)
                    {
                        uint length = BinaryPrimitives.ReadUInt32LittleEndian(span[(p + 4)..]);
                        if (length > span.Length - p - 8) break;
                        if (span[p..].StartsWith("fmt "u8) && length >= 16)
                        {
                            uint hz = BinaryPrimitives.ReadUInt32LittleEndian(span[(p + 12)..]);
                            details[name] = $"{hz:N0} Hz · {size}";
                            break;
                        }
                        p += 8 + (int)length + (int)(length & 1);
                    }
                }
                if (!name.EndsWith(".png") || !GuestLibrary.IsCover(bytes)) continue;
                int width = BinaryPrimitives.ReadInt32BigEndian(span[16..]);
                int height = BinaryPrimitives.ReadInt32BigEndian(span[20..]);
                details[name] = $"{width} × {height} · {size}";
                if (View.Thumbnail.Source != null) continue;
                try
                {
                    using var input = new MemoryStream(bytes, writable:false);
                    var image = new BitmapImage();
                    image.BeginInit();
                    image.CacheOption = BitmapCacheOption.OnLoad;
                    image.CreateOptions = BitmapCreateOptions.IgnoreColorProfile;
                    image.StreamSource = input;
                    if (width >= height) image.DecodePixelWidth = Math.Min(width, 104);
                    else image.DecodePixelHeight = Math.Min(height, 104);
                    image.EndInit();
                    image.Freeze();
                    View.Thumbnail.Source = image;
                    View.Thumbnail.ToolTip = name;
                    View.AssetPreview.Visibility = Visibility.Visible;
                }
                catch (Exception issue) when (issue is IOException or NotSupportedException or ArgumentException or
                    FormatException or InvalidOperationException or System.Runtime.InteropServices.COMException)
                { details[name] += T(" · geen voorbeeld", " · no preview"); }
            }
        }

        private async Task Run(bool restart, bool codeOnly = false)
        {
            if (disposed || reviewing || !SameTarget || !(restart ? View.Restart : codeOnly ? View.CodeOnly : View.Apply).IsEnabled ||
                !Current || Last is not { } build || Incompatible() != null) return;
            reviewing = true;
            receipt = null;
            Render();
            try
            {
                build.Source.CheckDisk();
                if (restart && test != null) await Restart(test, build);
                else if (test is { Busy:false, Unconfirmed:false } current && host.GuestReloadButton.IsEnabled &&
                         build.CodeInfo != null && (build.CodeInfo.Digest != current.ConfirmedDigest ||
                             !codeOnly && build.Replacement != null && build.Info.Digest != current.ConfirmedDigest))
                {
                    var reply = await (current.Pending = host.ReloadCode(current, build, codeOnly));
                    receipt = reply?.Applied == true && build.Deferred.Length > 0 && (codeOnly || build.Replacement == null)
                        ? T($"Alleen code bevestigd op frame {reply.Frame}. De getoonde assets wachten nog.",
                            $"Only code was applied at frame {reply.Frame}. The displayed assets are still pending.")
                        : reply?.Applied == true ? T($"Pakket bevestigd op frame {reply.Frame}.", $"Package confirmed at frame {reply.Frame}.")
                        : reply?.Status == "restartRequired" ? T("De game vraagt een nieuwe test.", "The game requires a new test.")
                        : reply == null ? T("Geen nieuw pakket bevestigd. Bekijk de bouwuitvoer.",
                            "No new package confirmed. See the build output.")
                        : T("De game heeft het pakket geweigerd.", "The game rejected the package.");
                }
                else if (test == null && !host.playtestRunning && !External && host.GuestReloadButton.IsEnabled)
                    _ = host.PlaytestAsync(testWorld:true, inspect:true, liveReload:true);
            }
            catch (Exception issue) { receipt = issue.Message; }
            finally
            {
                reviewing = false;
                if (disposed) Last?.Dispose();
                else Tick();
            }
        }

        private async Task Restart(LiveTest active, LiveDevelopmentBuild build)
        {
            if (host.activePlayWindow is not { TestWorld:true, Inspect:true } game || active.Pid != game.Pid ||
                active.Busy || host.guestCancellation != null || host.inspectorBusy ||
                (External && host.recoveryFolder == null)) return;
            var prompt = T($"De Testwereld (PID {game.Pid}) sluit. De speltoestand gaat verloren. Je project blijft open. Bevestig daarna de nieuwe build met alle assets.",
                $"The Test World (PID {game.Pid}) will close and its game state will be lost. Your project stays open. Then review the new build with all assets.");
            if (External) prompt += "\n\n" + T("De editor opent de gecontroleerde versie op schijf opnieuw.",
                "The editor will reopen the reviewed version on disk.");
            if (MessageBox.Show(View, prompt, T("Test opnieuw starten?", "Restart the test?"), MessageBoxButton.YesNo,
                MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return;
            if (!Current || host.activePlayWindow != game || game.Stop.IsCancellationRequested || active.Busy ||
                host.guestCancellation != null || host.inspectorBusy || Incompatible() != null) return;
            build.Source.CheckDisk();
            using var process = Process.GetProcessById(game.Pid);
            _ = process.SafeHandle;
            if (process.StartTime.ToUniversalTime() != game.Started.ToUniversalTime() ||
                !string.Equals(Path.GetFileName(process.MainModule?.FileName), "Sly3-Release.exe", StringComparison.OrdinalIgnoreCase) ||
                !process.CloseMainWindow())
                throw new InvalidOperationException(T("Sluit de Testwereld zelf. Er is niets geforceerd.",
                    "Close the Test World manually. Nothing was forced."));
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(20));
            while (host.playtestRunning && !disposed && !timeout.IsCancellationRequested)
                await Task.Delay(150);
            if (host.playtestRunning && !disposed && timeout.IsCancellationRequested)
                throw new TimeoutException(T("De Testwereld staat nog open. Start de test opnieuw nadat je ze hebt gesloten.",
                    "The Test World is still open. Start the test again after closing it."));
            if (host.playtestRunning || disposed || session != host.projectSession || Dirty || host.guestCancellation != null ||
                host.activeInstallation?.Region != active.Region || host.guestWorkspace != active.Workspace) return;
            build.Source.CheckDisk();
            if (External)
            {
                await host.ReopenChangedProject(build.Source.FileName, host.checkVersion, host.recoveryFolder!);
                if (disposed || host.savedRevision != build.Revision || Dirty ||
                    !SameProject(host.projectPath, build.Source.FileName) || host.activeInstallation?.Region != active.Region) return;
            }
            if (!host.GuestReloadButton.IsEnabled || host.playtestRunning || host.guestCancellation != null) return;
            _ = host.PlaytestAsync(testWorld:true, inspect:true, liveReload:true);
        }
    }
}
