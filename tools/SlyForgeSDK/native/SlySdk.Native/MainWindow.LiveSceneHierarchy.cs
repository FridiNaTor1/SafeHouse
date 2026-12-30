using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record LiveSceneObject(int Id, int Parent, int Oid, int Instance, string Group, int GroupId,
        string Name, string Kind, string Cls, bool Mesh, bool MeshEditable, LevelAbility Workshop = 0, bool ActorTemplate = false,
        int? Placement = null, bool? Removable = null, int Occurrence = 0)
    {
        public bool Allows(string action) => action switch
        {
            "delete" => Removable != false,
            "edit-model" => MeshEditable,
            "copy" or "duplicate" or "place-copy" => Placement is null || Placement == Id && Workshop.HasFlag(LevelAbility.Movable),
            _ => true
        };

        public string Category { get; } = Kind is "Other" or "Overig" ? Cls switch
        {
            "PE" => Kind == "Overig" ? "Deeltjeseffecten" : "Particle effects",
            "LOX" => Kind == "Overig" ? "Transformaties" : "Transforms",
            "GRIP" => Kind == "Overig" ? "Grepen" : "Grips",
            "GUARDMANAGER" => Kind == "Overig" ? "Bewakersbeheer" : "Guard managers",
            "LOLIST" => Kind == "Overig" ? "Objectlijsten" : "Object lists",
            _ when Cls is not null && Cls.StartsWith("CAMERA_LOX", StringComparison.Ordinal) => Kind == "Overig" ? "Cameratransformaties" : "Camera transforms",
            _ when Cls is not null && Cls.StartsWith("SCREEN_", StringComparison.Ordinal) => Kind == "Overig" ? "Scherm / UI" : "Screen / UI",
            _ => Kind == "Overig" ? "Enginerecords" : "Engine records",
        } : Kind;

        // A shared OID describes a definition. The instance and live row ID identify a placement.
        // Keep the command address (#row) separate from the human placement number.
        public string Label { get; } = Describe(Name ?? throw new JsonException(), Group ?? throw new JsonException(),
            Cls ?? throw new JsonException(), Oid, Instance, Kind ?? throw new JsonException(), Occurrence);

        private static string Describe(string name, string group, string cls, int oid, int instance, string category, int occurrence)
        {
            bool dutch = category == "Overig";
            bool fallback = category is "Other" or "Overig" || name.Length == 0;
            string label = name;
            string proxy = name.StartsWith("Instantie ", StringComparison.Ordinal) ? "Instantie (proxy) (" : "Instance (proxy) (";
            if (name.StartsWith(proxy, StringComparison.Ordinal) && name.EndsWith(')'))
                label = name[proxy.Length..^1];
            else if (fallback ||
                name.EndsWith(FormattableString.Invariant($" {oid}"), StringComparison.Ordinal))
            {
                string subject = group.Replace('_', ' ').Trim();
                if (subject.Length > 2 && subject[1] == ' ' && char.IsAsciiLetter(subject[0])) subject = subject[2..];
                if (subject.Length != 0) subject = char.ToUpperInvariant(subject[0]) + subject[1..];
                string kind = cls switch
                {
                    "PE" => dutch ? "Deeltjeseffect" : "Particle effect",
                    "LOX" => dutch ? "Transformatie" : "Transform",
                    "GRIP" => dutch ? "Greep" : "Grip",
                    "GUARDMANAGER" => dutch ? "Bewakersbeheer" : "Guard manager",
                    _ when fallback => cls,
                    _ => name[..name.LastIndexOf(' ')],
                };
                label = cls == "PROXY" && subject.Length != 0 ? subject : kind;
            }
            if (occurrence > 0) return FormattableString.Invariant($"{label} ({occurrence})");
            return instance < 0 ? label : FormattableString.Invariant($"{label} · {instance}");
        }

        public bool Matches(string[] terms)
        {
            // A linked climb point should be found by "spire", not returned as another lamp.
            // Include the owner's group for qualified searches such as "antenna particle".
            const StringComparison comparison = StringComparison.OrdinalIgnoreCase;
            bool useGroup = Parent <= 0 && (Placement is null || Placement == Id) ||
                terms.Any(t => t.Contains('_') || Cls.Equals(t, comparison) || Category.Contains(t, comparison) ||
                    Label.Contains(t, comparison) || Kind.Contains(t, comparison));
            foreach (var term in terms)
            {
                if (term.StartsWith('#'))
                {
                    if (!term.AsSpan(1).SequenceEqual(Id.ToString(System.Globalization.CultureInfo.InvariantCulture))) return false;
                    continue;
                }
                if (!Label.Contains(term, comparison) && !Name.Contains(term, comparison) && !(useGroup && Group.Contains(term, comparison)) &&
                    !Cls.Contains(term, comparison) && !Category.Contains(term, comparison) && !Kind.Contains(term, comparison) &&
                    !Oid.ToString(System.Globalization.CultureInfo.InvariantCulture).Contains(term, comparison) &&
                    (Instance < 0 || !Instance.ToString(System.Globalization.CultureInfo.InvariantCulture).Contains(term, comparison)))
                    return false;
            }
            return true;
        }
    }
    private sealed record LiveSceneSnapshot(int Epoch, LiveSceneObject[] Objects)
    {
        // Keep all loader ordinals for native commands and script selection.
        // Older editor builds omit ActorTemplate and display every row.
        public LiveSceneObject[] VisibleObjects { get; } = ValidateRows(Objects);

        private static LiveSceneObject[] ValidateRows(LiveSceneObject[] rows)
        {
            if (rows is null) throw new JsonException();
            // The game addresses a row by its load ordinal. Never remap duplicate or stale IDs.
            var visit = new byte[rows.Length + 1];
            for (int i = 0; i < rows.Length; ++i)
            {
                var row = rows[i];
                if (row is null || row.Id != i+1 || row.Parent < 0 || row.Parent > rows.Length || row.Occurrence < 0 ||
                    row.Placement is int placement && (placement < 0 || placement > rows.Length))
                    throw new JsonException();
            }
            // Trace every parent chain once. A corrupt cycle would otherwise recurse during reveal.
            // The children of a spare model are spare, even if a legacy host omitted their flag.
            var chain = new Stack<int>();
            for (int i = 1; i <= rows.Length; ++i)
            {
                if (visit[i] != 0) continue;
                int id = i;
                while (id != 0 && visit[id] == 0)
                {
                    visit[id] = 1;
                    id = rows[id - 1].Parent;
                }
                if (visit[id] == 1) throw new JsonException();
                for (id = i; visit[id] == 1; id = rows[id - 1].Parent) chain.Push(id);
                while (chain.TryPop(out int child))
                {
                    var item = rows[child - 1];
                    visit[child] = (byte)(item.ActorTemplate || visit[item.Parent] == 3 ? 3 : 2);
                }
            }
            return Array.FindAll(rows, row => visit[row.Id] == 2);
        }

        public bool Contains(LiveSceneSelection selected) => selected.Epoch == Epoch &&
            selected.Primary >= 0 && selected.Primary <= Objects.Length && selected.Ids != null &&
            selected.Ids.All(id => id > 0 && id <= Objects.Length) &&
            (selected.Primary == 0 || Array.IndexOf(selected.Ids, selected.Primary) >= 0);
    }
    private sealed record LiveSceneSelection(int Epoch, int Primary, int[] Ids, LevelDetails? Details = null);
    private static readonly JsonSerializerOptions liveSceneJson = new() { PropertyNameCaseInsensitive = true };
    private sealed class LiveSceneState
    {
        public LiveSceneSnapshot? Snapshot;
        public LiveSceneSelection? Selection;
        public DateTime SnapshotTime = DateTime.FromFileTimeUtc(0);
        public DateTime SelectionTime = DateTime.FromFileTimeUtc(0);
        public int AcknowledgedEpoch;
        public LiveSceneSnapshot? TreeSnapshot;
        public TreeViewItem? Tree;
        public bool ApplyingSelection;
        public bool Built;
        public LiveSceneSelection? LastSelection;
        public HashSet<int> SecondaryIds = [];
        public bool RevealPending = true;
        public string Query = string.Empty;
        public Dictionary<int, LiveSceneObject> Objects = [];
        public Dictionary<int, TreeViewItem> Rows = [];
        public List<int> SearchOrder = [];
        public bool Hierarchy;
        public Dictionary<string, TreeViewItem> Groups = [];
        public Dictionary<int, Action<int>> RevealPage = [];
        public ILookup<int, LiveSceneObject>? Children;
    }

    private TreeViewItem? liveSceneBranch;

    private void AddLiveSceneBranch(TreeViewItem level)
    {
        liveSceneBranch = null;
        if (!WorldLiveTab.IsEnabled) return;
        var branch = ExplorerNode(T("Scène-objecten", "Scene objects"), "ObjectsIcon", tooltip:
            T("Doorzoek de objecten die werkelijk in deze 3D-scène geladen zijn.",
               "Search the objects loaded in this 3D scene."));
        liveSceneBranch = branch;
        level.Items.Add(branch);
        if (nativeWorldSession is { } session && Equals(session.World, level.Tag))
            RenderSceneBranch(session);
        else
            branch.Items.Add(ExplorerNode(T("Open de 3D-editor", "Open 3D editor"), "ViewportIcon", "world-live"));
    }

    private async Task PollLiveSceneHierarchy(NativeWorldSession session, CancellationToken token)
    {
        if (session != nativeWorldSession || liveSceneBranch is null || activeWorld != session.World)
            return;
        var state = session.Scene;
        var scenePath = session.Link("scene-tree.json");
        var selectionPath = session.Link("scene-selection.json");
        var sceneTime = File.GetLastWriteTimeUtc(scenePath);
        var selectionTime = File.GetLastWriteTimeUtc(selectionPath);
        if (sceneTime != state.SnapshotTime || selectionTime != state.SelectionTime)
        {
            var changedScene = sceneTime != state.SnapshotTime;
            var changedSelection = selectionTime != state.SelectionTime;
            var updates = await Task.Run(() => (
                changedScene ? ReadSceneIndicator<LiveSceneSnapshot>(scenePath) : null,
                changedSelection ? ReadSceneIndicator<LiveSceneSelection>(selectionPath) : null), token);
            if (session != nativeWorldSession || token.IsCancellationRequested) return;
            if (updates.Item1 is { Epoch: > 0 } snapshot && snapshot.Epoch >= (state.Snapshot?.Epoch ?? 0))
            {
                state.SnapshotTime = sceneTime;
                if (state.Snapshot?.Epoch != snapshot.Epoch)
                {
                    state.SecondaryIds.Clear();
                    state.LastSelection = null;
                    state.Selection = null;
                    state.SelectionTime = default;
                }
                state.Snapshot = snapshot;
                state.Objects = snapshot.Objects.ToDictionary(item => item.Id);
                state.Children = snapshot.VisibleObjects.ToLookup(item => item.Parent);
            }
            if (updates.Item2 is { } selected && state.Snapshot?.Contains(selected) == true)
            {
                state.SelectionTime = selectionTime;
                state.Selection = selected;
            }
        }

        if (liveSceneBranch is not { } branch || activeWorld != session.World) return;
        if (!ReferenceEquals(branch, state.Tree) || !ReferenceEquals(state.Snapshot, state.TreeSnapshot))
            RenderSceneBranch(session);
        if (state.Built && state.Snapshot is { } currentSnapshot && state.AcknowledgedEpoch != currentSnapshot.Epoch)
        {
            try
            {
                WriteSceneCommandFile(session, "scene-tree-ready.txt", currentSnapshot.Epoch.ToString(System.Globalization.CultureInfo.InvariantCulture));
                state.AcknowledgedEpoch = currentSnapshot.Epoch;
            }
            catch (IOException) { }
        }
        ApplyLiveSceneSelection(session);
    }

    private static T? ReadSceneIndicator<T>(string path) where T : class
    {
        try
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            return JsonSerializer.Deserialize<T>(stream, liveSceneJson);
        }
        catch (IOException) { return null; }
        catch (JsonException) { return null; }
        catch (UnauthorizedAccessException) { return null; }
    }

    private void RenderSceneBranch(NativeWorldSession session)
    {
        if (liveSceneBranch is not { } branch) return;
        var state = session.Scene;
        bool firstDisplay = !state.Built;
        var previousSearch = state.Tree == branch && branch.Items.Count > 0 && branch.Items[0] is TextBox { IsKeyboardFocusWithin: true } field ? field : null;
        state.Tree = branch;
        state.RevealPending = true;
        state.TreeSnapshot = state.Snapshot;
        branch.Items.Clear();
        if (state.Snapshot is not { } snapshot)
        {
            branch.Items.Add(ExplorerNode(
                session.Ready ? T("Scène ophalen…", "Reading scene…") : T("Level openen…", "Opening level…"), "ViewportIcon"));
            return;
        }

        // The level is nested four levels deep. Align its scene browser with the explorer edge
        // and repeat the level name so the search and rows remain usable in the narrow dock.
        branch.Margin = new Thickness(-64, 0, 0, 0);
        var label = T($"{session.World.Code} · {snapshot.VisibleObjects.Length:N0} objecten", $"{session.World.Code} · {snapshot.VisibleObjects.Length:N0} objects");
        branch.Header = ((ExplorerEntry)branch.Header) with { Label = label };
        System.Windows.Automation.AutomationProperties.SetName(branch, label);
        var search = new TextBox
        {
            Text = state.Query,
            MinHeight = 24,
            Margin = new Thickness(0, 3, 5, 4),
            MaxLength = 256,
            ToolTip = T("Zoek op naam, groep, type, OID of #id. ↓ of Enter kiest het eerste resultaat. Esc wist de zoekopdracht.",
                "Search by name, group, type, OID or #id. ↓ or Enter selects the first result. Esc clears the search."),
        };
        System.Windows.Automation.AutomationProperties.SetName(search, T("Zoek scène-objecten", "Search scene objects"));
        // Preserve the TextBox itself as the first item for keyboard navigation and automation.
        var hint = new System.Windows.Media.VisualBrush(new Border
        {
            Background = (System.Windows.Media.Brush)FindResource("Input"),
            Padding = new Thickness(6, 0, 0, 0),
            Child = new TextBlock { Text = T("Object zoeken…", "Find object…"), FontSize = 12,
                Foreground = (System.Windows.Media.Brush)FindResource("Muted") }
        }) { Stretch = System.Windows.Media.Stretch.None, AlignmentX = System.Windows.Media.AlignmentX.Left };
        void UpdateHint()
        {
            if (search.Text.Length == 0 && !search.IsKeyboardFocusWithin) search.Background = hint;
            else search.ClearValue(Control.BackgroundProperty);
        }
        search.IsKeyboardFocusWithinChanged += (_, _) => UpdateHint();
        UpdateHint();
        branch.Items.Add(search);
        if (previousSearch is not null)
        {
            search.Select(previousSearch.SelectionStart, previousSearch.SelectionLength);
            Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Loaded,
                new Action(() => { if (state.Tree == branch && search.IsVisible) search.Focus(); }));
        }
        var mode = new ComboBox
        {
            ItemsSource = new[] { T("Per type", "By type"), T("Hiërarchie", "Hierarchy") },
            SelectedIndex = state.Hierarchy ? 1 : 0,
            Margin = new Thickness(0, 0, 5, 3),
            ToolTip = T("Groepeer per type of toon de oorspronkelijke hiërarchie.", "Group by type or view the original hierarchy.")
        };
        System.Windows.Automation.AutomationProperties.SetName(mode, T("Scèneweergave", "Scene view"));
        branch.Items.Add(mode);
        mode.SelectionChanged += (_, _) =>
        {
            state.Hierarchy = mode.SelectedIndex == 1;
            state.RevealPending = true;
            RebuildLiveSceneGroups(session, branch);
            ApplyLiveSceneSelection(session);
        };
        search.PreviewKeyDown += (_, args) =>
        {
            if (Keyboard.Modifiers == ModifierKeys.None && args.Key is Key.Down or Key.Up or Key.Enter)
            {
                args.Handled = MoveSceneTreeSelection(session, -1, args.Key);
                return;
            }
            if (args.Key == Key.Escape && search.Text.Length != 0)
            {
                search.Clear();
                args.Handled = true;
            }
        };
        search.TextChanged += (_, _) =>
        {
            UpdateHint();
            state.Query = search.Text;
            state.RevealPending = true;
            RebuildLiveSceneGroups(session, branch);
            ApplyLiveSceneSelection(session);
        };

        // This menu retains the engine's working visibility controls alongside the SlyForge tree.
        var menu = new ContextMenu();
        AddExplorerAction(menu, T("Zichtbaarheidsfilters tonen/verbergen", "Toggle viewport filters"), "ObjectsIcon",
            () => QueueSceneCommand(session, 0, "filters"));
        AddExplorerAction(menu, T("Alle objecten tonen", "Show all objects"), "ViewportIcon",
            () => QueueSceneCommand(session, 0, "show-all"));
        branch.ContextMenu = menu;
        RebuildLiveSceneGroups(session, branch);
        state.Built = true;
        if (firstDisplay)
        {
            branch.IsExpanded = true;
            Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Loaded, new Action(() =>
            {
                if (branch == liveSceneBranch && branch.IsVisible && branch.IsExpanded &&
                    state.Selection?.Primary is null or 0 && current == "worlds")
                    branch.BringIntoView(new Rect(0, 0, branch.ActualWidth, Math.Min(branch.ActualHeight, ProjectTree.ActualHeight * .74)));
            }));
        }
    }

    private static int SceneCategoryOrder(string category) => category switch
    {
        "Players" or "Spelers" => 0,
        "Guards" or "Bewakers" or "NPCs" or "NPC's" or "Bosses" => 1,
        "Props" or "Decorstukken" or "Instances (proxies)" or "Instanties (proxy's)" or
            "World meshes" or "Wereldmeshes" or "Breakables" or "Breekbare objecten" => 2,
        "Lights" or "Lichten" or "Water" or "Sky" or "Lucht" => 3,
        "Jobs" or "Opdrachten" or "Checkpoints" or "Controlepunten" or "Doors / exits" or "Deuren / uitgangen" => 4,
        "Engine records" or "Enginerecords" => 6,
        _ => 5
    };

    private void RebuildLiveSceneGroups(NativeWorldSession session, TreeViewItem branch)
    {
        var state = session.Scene;
        if (state.Snapshot is not { } snapshot || state.Children is not { } children) return;
        var opened = state.Groups.Where(pair => pair.Value.IsExpanded).Select(pair => pair.Key).ToHashSet();
        state.Rows.Clear();
        state.Groups.Clear();
        state.RevealPage.Clear();
        state.SearchOrder.Clear();
        while (branch.Items.Count > 2) branch.Items.RemoveAt(2);
        var terms = state.Query.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (!state.Hierarchy)
        {
            // Search the actual placements, including children. The parent of a match is not itself a result.
            var matches = terms.Length == 0 ? snapshot.VisibleObjects : snapshot.VisibleObjects.Where(o => o.Matches(terms)).ToArray();
            var groups = matches.GroupBy(o => o.Category).OrderBy(g => SceneCategoryOrder(g.Key))
                .ThenBy(g => g.Key, StringComparer.CurrentCultureIgnoreCase);
            foreach (var group in groups)
            {
                var ordered = group.OrderBy(o => o.Occurrence > 0 ? o.Name : o.Label, StringComparer.CurrentCultureIgnoreCase)
                    .ThenBy(o => o.Occurrence).ThenBy(o => o.Id).ToArray();
                var node = AddGroup(group.Key, group.Key, ordered.Length);
                state.SearchOrder.AddRange(ordered.Select(item => item.Id));
                AddCategoryRows(session, node, ordered);
                if (terms.Length == 0 ? opened.Contains(group.Key) : matches.Length <= 40)
                    node.IsExpanded = true;
            }
        }
        else
        {
            HashSet<int>? visible = null;
            if (terms.Length != 0)
            {
                visible = [];
                foreach (var item in snapshot.VisibleObjects.Where(o => o.Matches(terms)))
                {
                    var ancestor = item;
                    while (visible.Add(ancestor.Id) && state.Objects.TryGetValue(ancestor.Parent, out var parent))
                        ancestor = parent;
                }
            }
            var groups = children[0].Where(item => visible?.Contains(item.Id) != false)
                .GroupBy(item => item.GroupId)
                .OrderBy(group => group.Key >= 0)
                .ThenBy(group => group.First().Group, StringComparer.CurrentCultureIgnoreCase).ToArray();
            foreach (var group in groups)
            {
                string name = group.First().Group;
                if (name.Length == 0) name = T("Wereld", "World");
                var roots = group.ToArray();
                string key = $"group:{group.Key}";
                var node = AddGroup(key, name, roots.Length);
                // The visual tree contains ancestors for context. Keyboard search steps only through matches.
                var pending = new Stack<LiveSceneObject>(roots.Reverse());
                while (pending.TryPop(out var entry))
                {
                    if (terms.Length == 0 || entry.Matches(terms)) state.SearchOrder.Add(entry.Id);
                    foreach (var child in children[entry.Id].Reverse())
                        if (visible?.Contains(child.Id) != false) pending.Push(child);
                }
                AddLazySceneRows(session, node, roots, visible);
                if (opened.Contains(key) || visible is not null && groups.Length <= 3)
                    node.IsExpanded = true;
            }
        }
        if (state.Groups.Count == 0)
            branch.Items.Add(ExplorerNode(T("Geen objecten gevonden", "No objects found"), "ObjectsIcon"));

        TreeViewItem AddGroup(string key, string name, int count)
        {
            var caption = name switch
            {
                "Instances (proxies)" => "Instances",
                "Instanties (proxy's)" => "Instanties",
                _ => name
            };
            var node = ExplorerNode($"{caption} ({count:N0})", "FolderIcon");
            state.Groups[key] = node;
            branch.Items.Add(node);
            return node;
        }
    }

    private bool MoveSceneTreeSelection(NativeWorldSession session, int fromId, Key key)
    {
        var state = session.Scene;
        if (state.SearchOrder.Count == 0 || session != nativeWorldSession || state.Tree is not { IsVisible: true })
            return false;
        int n = state.SearchOrder.Count, old = state.SearchOrder.IndexOf(fromId);
        int page = Math.Max(1, (int)(ProjectTree.ActualHeight / 30.0) - 2);
        int next = key switch
        {
            Key.Up or Key.NumPad8 => old < 0 ? n - 1 : old - 1,
            Key.Down or Key.NumPad2 => old + 1,
            Key.Home or Key.NumPad7 or Key.Enter => 0,
            Key.End or Key.NumPad1 => n - 1,
            Key.PageUp or Key.NumPad9 => old - page,
            Key.PageDown or Key.NumPad3 => old + page,
            _ => -1
        };
        var id = state.SearchOrder[Math.Clamp(next, 0, n - 1)];
        if (RevealLiveSceneRow(state, id) is not { } target) return false;
        if (target.IsSelected)
        {
            if (fromId < 0) QueueSceneCommand(session, id, "frame");
        }
        else target.IsSelected = true;
        target.BringIntoView();
        target.Focus();
        return true;
    }

    private void AddCategoryRows(NativeWorldSession session, TreeViewItem node, LiveSceneObject[] objects)
    {
        // The WPF explorer isn't virtualized. Opening all 1,500 particle effects at once creates
        // thousands of UI controls. Keep the tree flat and jump directly to a selected object's page.
        const int pageSize = 48;
        if (objects.Length <= pageSize)
        {
            AddLazySceneRows(session, node, objects, null);
            return;
        }
        var state = session.Scene;
        int page = -1;
        node.Items.Add(new object());
        node.Expanded += (_, args) =>
        {
            if (args.OriginalSource == node && page == -1) ShowPage(0);
        };
        foreach (var item in objects) state.RevealPage[item.Id] = Reveal;

        void Reveal(int id)
        {
            int index = Array.FindIndex(objects, item => item.Id == id);
            if (index >= 0) ShowPage(index / pageSize);
        }

        void ShowPage(int next)
        {
            if (page == next || next < 0 || next * pageSize >= objects.Length) return;
            if (page >= 0)
                foreach (var old in objects.Skip(page * pageSize).Take(pageSize)) state.Rows.Remove(old.Id);
            page = next;
            node.Items.Clear();
            int last = (objects.Length - 1) / pageSize;
            var bar = new DockPanel();
            void Step(string glyph, string title, int delta, Dock dock, bool enabled)
            {
                var button = new Button { Content = glyph, ToolTip = title, Padding = new Thickness(5, 0, 5, 0),
                    MinWidth = 22, MinHeight = 22, IsEnabled = enabled };
                System.Windows.Automation.AutomationProperties.SetName(button, title);
                button.Click += (_, _) => { ShowPage(page + delta); ((DockPanel)node.Items[0]).BringIntoView(); };
                DockPanel.SetDock(button, dock);
                bar.Children.Add(button);
            }
            Step("‹", T("Vorige pagina", "Previous page"), -1, Dock.Left, page > 0);
            Step("›", T("Volgende pagina", "Next page"), 1, Dock.Right, page < last);
            bar.Children.Add(new TextBlock { Text = $"{page + 1} / {last + 1}", HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center });
            node.Items.Add(bar);
            foreach (var item in objects.Skip(page * pageSize).Take(pageSize))
            {
                var row = CreateLiveSceneRow(session, item, null);
                node.Items.Add(row);
                if (state.Selection is { } selected && selected.Epoch == state.Snapshot?.Epoch && selected.Primary == item.Id)
                {
                    bool previous = state.ApplyingSelection;
                    state.ApplyingSelection = true;
                    try { row.IsSelected = true; }
                    finally { state.ApplyingSelection = previous; }
                }
            }
        }
    }

    private void AddLazySceneRows(NativeWorldSession session, TreeViewItem node, LiveSceneObject[] objects, HashSet<int>? visible)
    {
        if (objects.Length == 0) return;
        node.Items.Add(new object());
        node.Expanded += (_, args) =>
        {
            if (args.OriginalSource != node || node.Items.Count != 1 || node.Items[0] is TreeViewItem) return;
            node.Items.Clear();
            foreach (var item in objects) node.Items.Add(CreateLiveSceneRow(session, item, visible));
        };
    }

    private TreeViewItem CreateLiveSceneRow(NativeWorldSession session, LiveSceneObject item, HashSet<int>? visible)
    {
        var state = session.Scene;
        var type = item.Instance < 0 ? item.Cls : T($"{item.Cls} · exemplaar {item.Instance}", $"{item.Cls} · instance {item.Instance}");
        var row = ExplorerNode($"#{item.Id} · {item.Label}", item.Mesh ? "MeshIcon" : "ObjectsIcon", tooltip:
            $"{item.Label} · #{item.Id}\n{item.Category} · {type} · OID {item.Oid}\n{item.Group}");
        if (!state.Hierarchy)
        {
            // The folder already names the type. Reserve separate space for the exact ID even on narrow docks.
            row.Margin = new Thickness(-16, 0, 0, 0);
            var header = new DockPanel();
            var badge = new TextBlock { Text = $"#{item.Id}", FontSize = 11, Margin = new Thickness(4, 0, 0, 0),
                VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(badge, Dock.Right);
            header.Children.Add(badge);
            header.Children.Add(new TextBlock { Text = item.Label.Split(" · ", 2)[0], TextTrimming = TextTrimming.CharacterEllipsis });
            row.HeaderTemplate = null;
            row.Header = header;
        }
        state.Rows[item.Id] = row;
        SetLiveSceneSecondary(row, state.SecondaryIds.Contains(item.Id) && state.Selection?.Primary != item.Id);
        if (state.Hierarchy && state.Children is { } children)
            AddLazySceneRows(session, row, children[item.Id].Where(child => visible?.Contains(child.Id) != false).ToArray(), visible);
        void Send(string action)
        {
            if (state.Objects.TryGetValue(item.Id, out var currentRow) && ReferenceEquals(item, currentRow))
                QueueSceneCommand(session, item.Id, action);
        }

        row.PreviewMouseLeftButtonDown += (_, args) =>
        {
            if (FindExplorerNode(args.OriginalSource as DependencyObject) != row
                || args.OriginalSource is DependencyObject source && IsSceneTreeToggle(source, row)) return;
            if ((Keyboard.Modifiers & ModifierKeys.Control) != 0)
            {
                Send("toggle");
                args.Handled = true;
            }
            else if (row.IsSelected)
            {
                Send("frame");
                row.Focus();
                args.Handled = true;
            }
        };
        row.Selected += (_, args) =>
        {
            if (args.OriginalSource == row && !state.ApplyingSelection && !updatingProjectTree)
            {
                state.RevealPending = false;
                Send("select");
            }
        };
        row.PreviewKeyDown += (_, args) =>
        {
            if (!row.IsSelected || FindExplorerNode(args.OriginalSource as DependencyObject) != row) return;
            // Keep the normal arrow behaviour in a collapsed hierarchy. Filtered results and
            // paged categories can otherwise strand the keyboard on page controls.
            if (Keyboard.Modifiers == ModifierKeys.None &&
                (args.Key is Key.NumPad8 or Key.NumPad2 or Key.NumPad7 or Key.NumPad1 or Key.NumPad9 or Key.NumPad3 ||
                 ((!state.Hierarchy || !string.IsNullOrWhiteSpace(state.Query)) &&
                  args.Key is Key.Up or Key.Down or Key.Home or Key.End or Key.PageUp or Key.PageDown)))
            {
                args.Handled = MoveSceneTreeSelection(session, item.Id, args.Key);
                return;
            }
            if (Keyboard.Modifiers == ModifierKeys.None && args.Key == Key.Escape)
            {
                if (state.Tree?.Items[0] is TextBox filter)
                {
                    filter.Focus();
                    filter.SelectAll();
                    args.Handled = true;
                }
                return;
            }
            if (args.IsRepeat) return;
            var action = (Keyboard.Modifiers, args.Key) switch
            {
                (ModifierKeys.None, Key.Enter or Key.F or Key.Decimal) => "frame",
                (ModifierKeys.None, Key.Delete) => "delete",
                (ModifierKeys.Control, Key.D) => "duplicate",
                _ => null
            };
            if (action is null) return;
            args.Handled = true;
            Send(action);
        };

        var menu = new ContextMenu();
        void Add(string nl, string en, string action, string glyph = "ObjectsIcon") =>
            AddExplorerAction(menu, T(nl, en), glyph, () => Send(action), item.Allows(action),
                T("Selecteer een bewerkbare plaatsing.", "Select an editable placement."));
        if (item.Placement is > 0 && item.Placement != item.Id)
            AddExplorerAction(menu, T($"Selecteer plaatsing #{item.Placement}", $"Select placement #{item.Placement}"),
                "FrameIcon", () => Send("placement"));
        Add("Toon in 3D", "Frame in 3D", "frame", "ViewportIcon");
        if (item.Mesh)
            AddExplorerAction(menu, T("Bewerk model in SlyForge", "Edit model in SlyForge"), "MeshIcon",
                () => Send("edit-model"), item.MeshEditable,
                T("Vereist opgeslagen statische geometrie met één native shader.",
                  "Requires stored static geometry with one native shader."));
        Add("Selecteer dit type", "Select all of this type", "same-type");
        menu.Items.Add(new Separator());
        Add("Verberg", "Hide", "hide");
        Add("Isoleer", "Isolate", "isolate");
        Add("Toon alle objecten", "Show all objects", "show-all");
        menu.Items.Add(new Separator());
        Add("Kopieer", "Copy", "copy");
        Add("Dupliceer", "Duplicate", "duplicate");
        Add("Verwijder", "Delete", "delete");
        row.ContextMenu = menu;
        return row;
    }

    private static bool IsSceneTreeToggle(DependencyObject source, TreeViewItem row)
    {
        while (source != row && source is System.Windows.Media.Visual)
        {
            if (source is System.Windows.Controls.Primitives.ToggleButton) return true;
            source = System.Windows.Media.VisualTreeHelper.GetParent(source);
            if (source is null) return false;
        }
        return false;
    }

    private void ApplyLiveSceneSelection(NativeWorldSession session)
    {
        var state = session.Scene;
        if (!state.Built || state.Snapshot is not { } graph || state.Selection is not { } selected
            || selected.Epoch != graph.Epoch || current != "worlds" || !LiveWorldVisible)
            return;
        var desired = selected.Primary;
        // Acknowledge native multiselection while leaving keyboard navigation on the primary row.
        if (state.LastSelection != selected)
        {
            var selectedIds = selected.Ids.ToHashSet();
            state.SecondaryIds = selectedIds;
            foreach (var pair in state.Rows)
                SetLiveSceneSecondary(pair.Value, selectedIds.Contains(pair.Key) && pair.Key != desired);
            state.LastSelection = selected;
            state.RevealPending = true;
        }
        if (!state.RevealPending) return;
        state.RevealPending = false;
        state.ApplyingSelection = true;
        try
        {
            if (desired != 0 && RevealLiveSceneRow(state, desired) is { } target)
            {
                target.IsSelected = true;
                if (state.Tree?.Items[0] is not TextBox { IsKeyboardFocusWithin: true }) target.BringIntoView();
            }
            else if (ProjectTree.SelectedItem is TreeViewItem previous && state.Rows.ContainsValue(previous))
                previous.IsSelected = false;
        }
        finally { state.ApplyingSelection = false; }
    }

    private TreeViewItem? RevealLiveSceneRow(LiveSceneState state, int desired)
    {
        if (state.Tree is not { } branch || !state.Objects.TryGetValue(desired, out var item) || item.ActorTemplate) return null;
        if (!state.Hierarchy)
        {
            if (!state.Groups.TryGetValue(item.Category, out var category) || !item.Matches(
                state.Query.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))) return null;
            if (state.RevealPage.TryGetValue(desired, out var reveal)) reveal(desired);
            branch.IsExpanded = category.IsExpanded = true;
            return state.Rows.GetValueOrDefault(desired);
        }
        var ancestors = new Stack<int>();
        while (item.Parent != 0 && state.Objects.TryGetValue(item.Parent, out var parent))
        {
            if (ancestors.Count >= state.Objects.Count) return null;
            ancestors.Push(item.Id);
            item = parent;
        }
        if (!state.Groups.TryGetValue($"group:{item.GroupId}", out var group)) return null;
        branch.IsExpanded = group.IsExpanded = true;
        int id = item.Id;
        while (state.Rows.TryGetValue(id, out var row))
        {
            if (id == desired) return row;
            if (!ancestors.TryPop(out id)) break;
            row.IsExpanded = true;
        }
        return null;
    }

    private void SetLiveSceneSecondary(TreeViewItem row, bool selected)
    {
        var color = (System.Windows.Media.Brush)FindResource(selected ? "AccentHover" : "Muted");
        if (row.Header is ExplorerEntry entry) row.Header = entry with { Color = color };
        else if (row.Header is DockPanel header && header.Children[0] is TextBlock badge) badge.Foreground = color;
    }

    private void QueueSceneCommand(NativeWorldSession session, int id, string action)
    {
        if (session != nativeWorldSession || session.Scene.Snapshot is not { } snapshot) return;
        if (id != 0)
        {
            if (!session.Scene.Objects.TryGetValue(id, out var target) || target.ActorTemplate) return;
            if (action == "placement" && target.Placement is > 0)
            {
                id = target.Placement.Value;
                action = "select";
            }
            else if (!target.Allows(action))
            {
                Log(T("Selecteer eerst een bewerkbare plaatsing.", "Select an editable placement first."));
                return;
            }
        }
        if (current != "worlds") Show("worlds");
        if (!LiveWorldVisible) ShowNativeWorldTab();
        session.Commands = SendSceneCommand(session, session.Commands, FormattableString.Invariant($"{snapshot.Epoch}\n{id}\n{action}"));
    }

    private async Task SendSceneCommand(NativeWorldSession session, Task previous, string text)
    {
        try
        {
            await previous;
            var path = session.Link("scene-command.txt");
            await WaitForNativeWorld(session, () => !File.Exists(path), TimeSpan.FromSeconds(15));
            WriteSceneCommandFile(session, "scene-command.txt", text);
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { Log(issue.Message, true); }
    }

    private static void WriteSceneCommandFile(NativeWorldSession session, string name, string text)
    {
        var pending = Path.Combine(session.Scratch.FullName, name + ".tmp");
        File.WriteAllText(pending, text, Encoding.ASCII);
        File.Move(pending, session.Link(name), overwrite: true);
    }
}
