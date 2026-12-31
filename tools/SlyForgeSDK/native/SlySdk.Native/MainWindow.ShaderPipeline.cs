using Microsoft.Win32;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string PipelineFieldPrefix = "v2/";
    private readonly Dictionary<string, Expander> pipelineGroups = new(StringComparer.Ordinal);
    private string? pipelineOrder;
    private static bool HasPipeline(ProjectArchive? p) => p?.Entries.ContainsKey(GuestShaders.Pipeline) == true;
    private static readonly JsonObject PipelineSchema = GuestShaderPipeline.Schema;
    private string PipelineLabel(JsonNode node) => T(node["nl"]!.GetValue<string>(), node["en"]!.GetValue<string>());
    private static string[] PassIds(JsonObject pipe) =>
        pipe["passes"]!.AsArray().Select(p => p!.GetValue<string>()).ToArray();

    private void OpenPipelineSource(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (!ShaderEditing || !HasPipeline(project)) return;
        OpenText(GuestShaders.Pipeline);
        RevealShaderCode();
    });

    private void BuildPipelineControls(Action<Panel, string, string, string, string, double, double, double> add)
    {
        BuildShaderAssets();
        pipelineOrder = null;
        pipelineGroups.Clear();
        shaderPointButton = null;
        lightParameterRows = null;
        ResetLutPanel();
        pipelineSelectors.Clear();
        PipelineParameters.Children.Clear();
        if (pipelineExamples != null) PipelineEditor.Children.Remove(pipelineExamples);
        if (!HasPipeline(project)) return;
        if (PipelineSchema["examples"] is JsonArray { Count: > 0 } examples)
        {
            pipelineExamples = new Button { Content = T("Nieuwe variant… ▾", "New variant… ▾"),
                Margin = new Thickness(0, 0, 0, 6), Padding = new Thickness(4) };
            AutomationProperties.SetAutomationId(pipelineExamples, "ShaderPipelineExamples");
            pipelineExamples.Click += (_, _) => ChoosePipelineExample(examples);
            PipelineEditor.Children.Insert(0, pipelineExamples);
        }
        PipelineTitle.Text = T("Renderstappen · v2", "Render passes · v2");
        PipelineLibraries.Content = T("GLSL-bibliotheken…", "GLSL libraries…");
        PipelineModeName.Text = T("Techniek", "Technique");
        PipelineViewName.Text = T("Speluitvoer", "Game output");
        PipelineView.ToolTip = T("Ook deze keuze wordt opgeslagen in het pakket.", "This view is saved in the package, too.");
        PipelinePassHeading.Text = T("Volgorde", "Order");
        Fill(PipelineMode, "techniques");
        Fill(PipelineView, "debug");
        foreach (var group in PipelineSchema["params"]!.AsArray().OfType<JsonObject>()
                     .GroupBy(item => item["group"]!.GetValue<string>()))
        {
            var meta = PipelineSchema["passes"]!.AsArray().OfType<JsonObject>()
                .Single(x => x["id"]!.GetValue<string>() == group.Key);
            var fields = new StackPanel();
            var expander = new Expander
            {
                Content = fields, Foreground = ShaderBrush("Text"), Margin = new Thickness(0, 5, 0, 1),
                Header = new TextBlock { Text = PipelineLabel(meta), Foreground = ShaderBrush("AccentHover"),
                    FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap },
                ToolTip = PipelineLabel(meta["help"]!)
            };
            expander.SizeChanged += (_, e) =>
            {
                if (e.WidthChanged && expander.Header is TextBlock heading)
                    heading.MaxWidth = Math.Max(20, e.NewSize.Width - 38);
            };
            pipelineGroups.Add(group.Key, expander);
            PipelineParameters.Children.Add(expander);
            if (group.Key == "lights") fields = AddShaderPointAction(fields);
            if (group.Key == "grade") fields = AddLutPanel(fields);
            foreach (var item in group)
            {
                if (item["choices"] is JsonArray { Count: > 0 } choices)
                {
                    AddPipelineChoice(fields, item, choices);
                    continue;
                }
                var unit = item["unit"]!.GetValue<string>();
                var key = item["id"]!.GetValue<string>();
                add(key == GuestShaderLut.MixKey ? lutPanel!.Mix : fields, PipelineFieldPrefix + key, PipelineLabel(item),
                    unit == "linear" ? T("lineair", "linear") : unit, PipelineLabel(item["help"]!),
                    item["min"]!.GetValue<double>(), item["max"]!.GetValue<double>(), item["step"]!.GetValue<double>());
            }
        }

        void Fill(ComboBox selector, string key)
        {
            selector.Items.Clear();
            foreach (var item in PipelineSchema[key]!.AsArray().OfType<JsonObject>())
                selector.Items.Add(new ComboBoxItem { Content = new TextBlock { Text = PipelineLabel(item),
                    TextWrapping = TextWrapping.Wrap }, Tag = item["id"]!.GetValue<string>(), ToolTip = PipelineLabel(item) });
            selector.SelectedValuePath = "Tag";
            selector.SizeChanged -= SizePipelineChoice;
            selector.SizeChanged += SizePipelineChoice;
            SizePipelineLabels(selector);
        }
    }

    // The Studio theme places combo content and check labels in horizontal
    // presenters. Constrain the actual text without reducing font size.
    private static void SizePipelineChoice(object sender, SizeChangedEventArgs args)
    {
        if (args.WidthChanged) SizePipelineLabels((ComboBox)sender);
    }

    private static void SizePipelineLabels(ComboBox selector)
    {
        if (selector.ActualWidth <= 0) return;
        foreach (ComboBoxItem choice in selector.Items)
            if (choice.Content is TextBlock label)
                label.MaxWidth = Math.Max(20, selector.ActualWidth - 38);
    }

    private readonly Dictionary<string, ComboBox> pipelineSelectors = new(StringComparer.Ordinal);

    private void AddPipelineChoice(Panel host, JsonObject item, JsonArray choices)
    {
        string key = item["id"]!.GetValue<string>();
        string caption = PipelineLabel(item);
        var row = new StackPanel { Margin = new Thickness(0, 4, 0, 1), ToolTip = PipelineLabel(item["help"]!) };
        var line = new DockPanel();
        var selector = new ComboBox { SelectedValuePath = "Tag" };
        AutomationProperties.SetAutomationId(selector, "ShaderChoice_" + key);
        AutomationProperties.SetName(selector, caption);
        foreach (var choice in choices.OfType<JsonObject>())
        {
            var label = PipelineLabel(choice);
            selector.Items.Add(new ComboBoxItem { Tag = choice["id"]!.GetValue<double>(),
                Content = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap }, ToolTip = label });
        }
        selector.SizeChanged += SizePipelineChoice;
        selector.SelectionChanged += (_, _) =>
        {
            if (shaderSync || selector.SelectedValue is not double value) return;
            Try(() => EditPipeline(settings => settings["params"]![key] = value));
        };
        var reset = new Button { Content = "↺", Tag = PipelineFieldPrefix + key, MinWidth = 24, MinHeight = 23,
            Margin = new Thickness(3, 0, 0, 0), Padding = new Thickness(4, 0, 4, 0),
            ToolTip = T("Herstel ", "Reset ") + caption };
        AutomationProperties.SetName(reset, (string)reset.ToolTip);
        reset.Click += ResetShaderValues;
        DockPanel.SetDock(reset, Dock.Right);
        row.Children.Add(new TextBlock { Text = caption, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 2) });
        line.Children.Add(reset);
        line.Children.Add(selector);
        row.Children.Add(line);
        host.Children.Add(row);
        pipelineSelectors.Add(key, selector);
    }

    private void RefreshPipelineChoices(Dictionary<string, double> values)
    {
        foreach (var (key, selector) in pipelineSelectors)
        {
            if (selector.Items.Count > 0 && selector.Items[selector.Items.Count - 1] is ComboBoxItem { IsEnabled: false })
                selector.Items.RemoveAt(selector.Items.Count - 1);
            if (!values.TryGetValue(key, out double value)) continue;
            if (!selector.Items.OfType<ComboBoxItem>().Any(item => item.Tag is double id && id == value))
                selector.Items.Add(new ComboBoxItem { Tag = value, IsEnabled = false,
                    Content = T("Aangepast · ", "Custom · ") + Format(value) });
            selector.SelectedValue = value;
        }
    }

    private void EditPipeline(Action<JsonObject> change)
    {
        if (shaderSync || !ShaderEditing || !HasPipeline(project)) return;
        var pipeline = GuestShaderPipeline.Parse(project!.ReadText(GuestShaders.Pipeline));
        change(pipeline);
        ChangeShader((GuestShaders.Pipeline, GuestShaderPipeline.Encode(pipeline)));
    }

    private void PipelineSelection(object sender, SelectionChangedEventArgs e)
    {
        if (shaderSync || sender is not ComboBox { SelectedValue: string id }) return;
        Try(() => EditPipeline(pipe => pipe[sender == PipelineMode ? "technique" : "debug"] = id));
    }

    private void ChangePipelinePass(string id, int shift)
    {
        EditPipeline(pipe =>
        {
            var order = PassIds(pipe).ToList();
            int index = order.IndexOf(id);
            if (shift == 0)
            {
                if (index < 0) order.Insert(id == "look" ? 0 : order.Count, id);
                else if (order.Count > 1) order.RemoveAt(index);
            }
            else
            {
                if (index < 0 || id is "material" or "look") return;
                int next = NeighbourScreenPass(order, index, shift);
                if (next < 0) return;
                (order[index], order[next]) = (order[next], order[index]);
            }
            var result = new JsonArray();
            foreach (var pass in order) result.Add(pass);
            pipe["passes"] = result;
        });
    }

    // Material shading precedes screen passes even in legacy files with a
    // different serialized order. Keep the original file order until an edit.
    private static int NeighbourScreenPass(IReadOnlyList<string> passes, int index, int delta)
    {
        if (delta is not (-1 or 1) || index < 0 || index >= passes.Count || passes[index] is "material" or "look") return -1;
        for (int i = index + delta; i >= 0 && i < passes.Count; i += delta)
            if (passes[i] != "material") return passes[i] == "look" ? -1 : i;
        return -1;
    }

    private static readonly IReadOnlyDictionary<string, JsonObject> PipelineChoices =
        PipelineSchema["passes"]!.AsArray().OfType<JsonObject>()
            .ToDictionary(item => item["id"]!.GetValue<string>(), StringComparer.Ordinal);

    private static bool ColourReference(string id) =>
        PipelineChoices[id]["preview"]?.GetValue<string>() is { } preview
            ? preview == "colour" : id is "look" or "bloom";

    private static bool DormantPass(string id, string technique)
    {
        var requires = PipelineChoices[id]["requires"]!.AsArray();
        bool Has(string capability) => requires.Any(node => node!.GetValue<string>() == capability);
        return technique == "raster" && Has("depth") ||
               technique is not ("hybrid" or "software") && Has("world.bvh");
    }

    private string PassKind(string id) => ColourReference(id)
        ? T("Lokale kleurreferentie", "Local colour reference")
        : T("Spelgegevens nodig", "Game data required");

    private string PassHelp(string id)
    {
        JsonObject item = PipelineChoices[id];
        string requirements = string.Join(" · ", item["requires"]!.AsArray().Select(x => x!.GetValue<string>()));
        return PassKind(id) + "\n" + PipelineLabel(item["help"]!) +
            (requirements.Length == 0 ? "" : "\n" + requirements);
    }

    private void AddPipelinePass(object sender, RoutedEventArgs e)
    {
        if (!ShaderEditing || !HasPipeline(project) || sender is not Button button) return;
        Try(() =>
        {
            var selected = PassIds(GuestShaderPipeline.Parse(project!.ReadText(GuestShaders.Pipeline)));
            var menu = new ContextMenu { PlacementTarget = button, Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom };
            foreach (var group in PipelineChoices.Keys.Except(selected).GroupBy(ColourReference).OrderByDescending(g => g.Key))
            {
                if (menu.Items.Count > 0) menu.Items.Add(new Separator());
                var label = new TextBlock { Text = PassKind(group.First()), Margin = new Thickness(11, 6, 8, 4),
                    FontWeight = FontWeights.SemiBold, Foreground = ShaderBrush(group.Key ? "AccentHover" : "Warning") };
                menu.Items.Add(label);
                foreach (string id in group)
                {
                    var item = new MenuItem { Header = new TextBlock { Text = PipelineLabel(PipelineChoices[id]),
                        TextWrapping = TextWrapping.Wrap, MaxWidth = 252 }, ToolTip = PassHelp(id) };
                    AutomationProperties.SetAutomationId(item, "ShaderAdd_" + id);
                    item.Click += (_, _) => Try(() =>
                    {
                        if (HasPipeline(project) && !PassIds(GuestShaderPipeline.Parse(
                            project!.ReadText(GuestShaders.Pipeline))).Contains(id))
                            ChangePipelinePass(id, 0);
                    });
                    menu.Items.Add(item);
                }
            }
            if (menu.Items.Count > 0)
            {
                button.ContextMenu = menu;
                menu.IsOpen = true;
            }
        });
    }

    private static string? BufferPass(string debug) =>
        PipelineSchema["debugPasses"]?[debug]?.GetValue<string>();

    private void UpdatePipelineBuffers(string[] passes, string debug)
    {
        // Never substitute a different debug view in a saved project. A
        // dormant choice remains visible until its owner is active again.
        foreach (ComboBoxItem item in PipelineView.Items)
        {
            var id = (string)item.Tag;
            var owner = BufferPass(id);
            bool active = owner == null || passes.Contains(owner);
            item.IsEnabled = active || id == debug;
            item.Visibility = item.IsEnabled ? Visibility.Visible : Visibility.Collapsed;
        }
        PipelineView.SelectedValue = debug;
    }

    private void ShowPipelinePasses(string[] passes)
    {
        string order = string.Join('/', passes);
        if (pipelineOrder == order) return;
        pipelineOrder = order;
        PipelinePasses.Children.Clear();
        bool compact = PipelineChoices.Count > 3;
        IEnumerable<string> rows = compact ? passes : passes.Concat(PipelineChoices.Keys.Except(passes));
        var post = passes.Where(pass => pass != "material").ToArray();
        foreach (var id in rows.OrderByDescending(x => x == "material"))
        {
            var pass = PipelineChoices[id];
            int i = Array.IndexOf(passes, id);
            int stepIndex = Array.IndexOf(post, id) + 1;
            var row = new DockPanel { Margin = new Thickness(0, 3, 0, 1) };
            string label = PipelineLabel(pass);
            string info = PassHelp(id);
            var check = new CheckBox
            {
                Content = new TextBlock { Text = i < 0 ? label : id == "material" ? "3D · " + label :
                    $"{stepIndex}  {label}", TextWrapping = TextWrapping.Wrap },
                IsChecked = i >= 0, IsEnabled = i < 0 || passes.Length > 1, VerticalAlignment = VerticalAlignment.Center,
                ToolTip = info, HorizontalContentAlignment = HorizontalAlignment.Stretch, MinHeight = 24
            };
            AutomationProperties.SetName(check, label + " · " + PassKind(id));
            if (compact)
                row.Children.Add(new Border { Background = ShaderBrush(ColourReference(id) ? "AccentHover" : "Warning"),
                    Width = 3, Margin = new Thickness(0, 3, 5, 3), CornerRadius = new CornerRadius(1.5), ToolTip = info });
            AutomationProperties.SetAutomationId(check, "ShaderPass_" + id);
            check.SizeChanged += (_, args) =>
            {
                if (args.WidthChanged && check.Content is TextBlock text)
                    text.MaxWidth = Math.Max(20, args.NewSize.Width - 22);
            };
            check.Click += (_, _) => Try(() => ChangePipelinePass(id, 0));
            if (i >= 0 && id is not ("look" or "material") && post.Count(passId => passId != "look") > 1)
            {
                var controls = new DockPanel { LastChildFill = false };
                var step = new TextBlock { Text = T($"Stap {stepIndex}", $"Pass {stepIndex}"), Visibility = Visibility.Collapsed,
                    VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(22, 0, 0, 0),
                    TextWrapping = TextWrapping.Wrap, Foreground = ShaderBrush("Muted") };
                controls.Children.Add(Move("↓", 1, T("Later", "Later")));
                controls.Children.Add(Move("↑", -1, T("Eerder", "Earlier")));
                controls.Children.Add(step);
                DockPanel.SetDock(controls, Dock.Right);
                row.Children.Add(controls);
                var caption = (TextBlock)check.Content;
                string numbered = caption.Text;
                // Adapt to translated labels, display scale and the user's font.
                // Use the full row for a long name instead of splitting it to
                // leave room for the arrows. No changes to the saved pass ID.
                void Fit()
                {
                    if (row.ActualWidth <= 0) return;
                    var type = new System.Windows.Media.Typeface(caption.FontFamily, caption.FontStyle, caption.FontWeight, caption.FontStretch);
                    var measured = new System.Windows.Media.FormattedText(numbered,
                        System.Globalization.CultureInfo.CurrentUICulture, caption.FlowDirection, type, caption.FontSize,
                        caption.Foreground, System.Windows.Media.VisualTreeHelper.GetDpi(caption).PixelsPerDip);
                    double room = row.ActualWidth - (compact ? 8 : 0) - 32 - 52;
                    bool below = measured.Width > room;
                    DockPanel.SetDock(controls, below ? Dock.Bottom : Dock.Right);
                    caption.Text = below ? label : numbered;
                    step.Visibility = below ? Visibility.Visible : Visibility.Collapsed;
                    check.Margin = below ? new Thickness(1, 0, 1, 0) : new Thickness(5, 0, 5, 0);
                }
                row.Loaded += (_, _) => Fit();
                row.SizeChanged += (_, args) => { if (args.WidthChanged) Fit(); };
                caption.SizeChanged += (_, args) => { if (args.HeightChanged) Fit(); };
            }
            row.Children.Add(check);
            PipelinePasses.Children.Add(row);

            Button Move(string caption, int shift, string action)
            {
                int next = NeighbourScreenPass(passes, i, shift);
                var button = new Button { Content = caption, Padding = new Thickness(2, 0, 2, 0), MinWidth = 24,
                    MinHeight = 23, ToolTip = action + " · " + label, Margin = new Thickness(2, 0, 0, 0),
                    IsEnabled = next >= 0 };
                AutomationProperties.SetName(button, (string)button.ToolTip);
                button.Click += (_, _) => Try(() => ChangePipelinePass(id, shift));
                DockPanel.SetDock(button, Dock.Right);
                return button;
            }
        }
        if (compact && passes.Length < PipelineChoices.Count)
        {
            var add = new Button { Content = T("Stap toevoegen ▾", "Add pass ▾"),
                Margin = new Thickness(0, 5, 0, 0), Padding = new Thickness(4) };
            AutomationProperties.SetAutomationId(add, "ShaderAddPass");
            add.Click += AddPipelinePass;
            PipelinePasses.Children.Add(add);
        }
    }

    private Dictionary<string, double> RefreshPipelineControls(ProjectArchive p)
    {
        bool v2 = HasPipeline(p);
        ShaderCopy.Content = v2 ? T("v1-kopie…", "v1 copy…") : T("v2-kopie…", "v2 copy…");
        ShaderCopy.IsEnabled = GuestShaders.Stages.All(p.Entries.ContainsKey);
        ShaderCopy.ToolTip = v2 ? T("Maak een draagbare kopie met alleen de GLSL-stijl.", "Make a portable copy with the GLSL look only.")
            : T("Probeer meerdere stappen in een apart project.", "Try multiple passes in a separate project.");
        PipelinePanel.Visibility = v2 ? Visibility.Visible : Visibility.Collapsed;
        ShaderAssets.Visibility = v2 ? Visibility.Visible : Visibility.Collapsed;
        if (!v2) return [];
        try
        {
            var data = GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline));
            PipelineLibraries.IsEnabled = true;
            PipelineEditor.Visibility = Visibility.Visible;
            string technique = data["technique"]!.GetValue<string>();
            string debug = data["debug"]?.GetValue<string>() ?? "final";
            PipelineMode.SelectedValue = technique;
            var passes = PassIds(data);
            UpdatePipelineBuffers(passes, debug);
            ShowPipelinePasses(passes);
            foreach (var (group, panel) in pipelineGroups)
                panel.Visibility = passes.Contains(group) ? Visibility.Visible : Visibility.Collapsed;
            RefreshPointAction(data, passes);
            var notices = new List<string> { T("Pakket vereist een v2-host.", "Package requires a v2 host.") };
            var native = passes.Where(pass => !ColourReference(pass) && !DormantPass(pass, technique))
                .Select(pass => PipelineLabel(PipelineChoices[pass])).ToArray();
            PipelineScopeHeader.Text = native.Length == 1
                ? T("F5 · 1 spelstap", "F5 · 1 game pass")
                : T($"F5 · {native.Length} spelstappen", $"F5 · {native.Length} game passes");
            PipelineScopePasses.Text = T("Spelgegevens nodig", "Game data required") +
                Environment.NewLine + string.Join(Environment.NewLine, native);
            PipelineScope.Visibility = native.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
            var dormant = passes.Where(pass => DormantPass(pass, technique))
                .Select(pass => PipelineLabel(PipelineChoices[pass])).ToArray();
            if (dormant.Length > 0)
            {
                string mode = PipelineLabel(PipelineSchema["techniques"]!.AsArray().OfType<JsonObject>()
                    .Single(item => item["id"]!.GetValue<string>() == technique));
                notices.Add(T("Inactief bij ", "Dormant with ") + mode + " · " + string.Join(", ", dormant) + ".");
            }
            if (BufferPass(debug) is { } owner && !passes.Contains(owner) && PipelineChoices.TryGetValue(owner, out var outputPass))
            {
                var label = PipelineLabel(outputPass);
                notices.Add(T($"Activeer {label} of kies Eindbeeld.", $"Enable {label} or select Final image."));
            }
            if (technique is "hybrid" or "software" && passes.Contains("world") && passes.Contains("reflection"))
                notices.Add(T("Met geladen wereldgeometrie gelden de schermreflecties voor de SSR-buffers en terugval.",
                    "With world geometry loaded, screen reflections are used for SSR buffers and fallback."));
            if (!passes.Contains("look"))
                notices.Add(T("De GLSL-stijl is uitgeschakeld.", "The GLSL look is disabled."));
            if (debug != "final") notices.Add(T("Het pakket vraagt een debugbeeld.", "This package requests a debug view."));
            var values = GuestShaderPipeline.Values(data);
            RefreshStudioProfiles(data, passes, values);
            RefreshLutPanel(data, passes, values, notices);
            RefreshShaderAssets(p, data);
            PipelineWarning.Text = string.Join(" ", notices);
            RefreshPipelineChoices(values);
            return values;
        }
        catch (InvalidDataException error)
        {
            PipelineLibraries.IsEnabled = false;
            ShaderAssets.Visibility = Visibility.Collapsed;
            ShaderCopy.IsEnabled = false;
            PipelineEditor.Visibility = Visibility.Collapsed;
            PipelineScope.Visibility = Visibility.Collapsed;
            PipelineWarning.Text = error.Message;
            return [];
        }
    }

    private Button? pipelineExamples;

    private void ChoosePipelineExample(JsonArray examples)
    {
        if (pipelineExamples == null || !HasPipeline(project)) return;
        var menu = new ContextMenu { PlacementTarget = pipelineExamples,
            Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom };
        foreach (var example in examples.OfType<JsonObject>())
        {
            var item = new MenuItem { Header = new TextBlock { Text = PipelineLabel(example),
                TextWrapping = TextWrapping.Wrap, MaxWidth = 252 }, Tag = example };
            item.ToolTip = string.Join(" → ", PassIds(example).Select(id => PipelineLabel(PipelineChoices[id])));
            item.Click += CopyShaderVersion;
            menu.Items.Add(item);
        }
        menu.IsOpen = true;
    }

    private static string CreateShaderVersionCopy(ProjectArchive source, string destination, JsonObject? example = null)
    {
        // CreateRecovered gives the new checkout an independent project GUID
        // and refuses to replace an existing destination, including hidden files.
        var copy = source.Snapshot();
        _ = GuestShaders.Read(source);
        if (example != null)
        {
            var pipe = GuestShaderPipeline.Parse(source.ReadText(GuestShaders.Pipeline));
            pipe["passes"] = example["passes"]!.DeepClone();
            var settings = pipe["params"]!.AsObject();
            foreach (var pair in example["params"]!.AsObject())
                settings[pair.Key] = pair.Value!.DeepClone();
            var text = GuestShaderPipeline.Encode(pipe);
            if (source.Entries[GuestShaders.Pipeline].AsSpan().StartsWith(System.Text.Encoding.UTF8.Preamble))
                text = "\uFEFF" + text;
            copy.SetText(GuestShaders.Pipeline, text);
        }
        else if (HasPipeline(source))
        {
            var pipe = GuestShaderPipeline.Parse(source.ReadText(GuestShaders.Pipeline));
            if (GuestShaderImages.Present(source) || pipe.ContainsKey("libraries"))
                throw new InvalidDataException("A v1 copy would discard shader images or libraries.");
            if (pipe.ContainsKey("lut"))
                throw new InvalidDataException("A v1 copy would discard the 3D LUT.");
            if (AuthoredPointCount(pipe) > 0)
                throw new InvalidDataException("A v1 copy would discard authored point lights.");
            copy.Entries.Remove(GuestShaders.Pipeline);
        }
        else copy.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        _ = GuestShaders.Read(copy);
        if (GuestShaders.DraftSectionBytes(copy) > GuestShaders.MaxSectionBytes)
            throw new InvalidDataException("64 KiB maximum for the encoded shader section.");
        return GuestWorkspace.CreateRecovered(copy, destination);
    }

    private async void CopyShaderVersion(object sender, RoutedEventArgs e)
    {
        if (!ShaderEditing || project is not { } currentProject) return;
        if (playtestRunning || guestCancellation != null || shaderCheck != null)
        {
            Status.Text = T("Beëindig eerst de test, build of controle.", "Finish the test, build or check first.");
            return;
        }
        JsonObject? example = sender is MenuItem { Tag: JsonObject metadata } ? metadata : null;
        if (example != null && !HasPipeline(currentProject)) return;
        bool toV1 = HasPipeline(currentProject) && example == null;
        if (toV1 && !ShaderCopy.IsEnabled) return;
        string info = example != null
            ? T($"Een kopie maken voor {PipelineLabel(example)}? Deze krijgt de stappen en instellingen van dit voorbeeld. De techniek en je GLSL blijven behouden.",
                $"Create a copy for {PipelineLabel(example)}? The copy gets the example's passes and settings. It keeps your technique and GLSL.")
            : toV1
            ? T("De kopie houdt de drie GLSL-bestanden en intensiteit. De uitvoer is alleen de GLSL-stijl, ook als die uit stond. De stappen, extra belichting, meerlagige gloed en debugkeuze vervallen. Controleer de bronnen en maak een v1-kopie?",
                "The copy keeps the three GLSL files and intensity. It runs only the GLSL look, even if disabled here. The pass order, additional lights, multiscale glow and debug choice are omitted. Check the sources and create a v1 copy?")
            : T("De kopie krijgt een bewerkbare pipeline.json. De mod vereist daarna een host die v2 ondersteunt. Het v1-project blijft apart. Een v2-kopie maken?",
                "The copy gains an editable pipeline.json. Its mod requires a v2-capable host. The original v1 project stays separate. Make a v2 copy?");
        if (MessageBox.Show(this, info, "Shader Studio", MessageBoxButton.OKCancel, MessageBoxImage.Question,
            MessageBoxResult.Cancel) != MessageBoxResult.OK) return;
        if (toV1 && !await CheckShaderSources(portableCopy: true)) return;
        Try(() =>
        {
            if (currentProject != project || !ShaderEditing || playtestRunning || guestCancellation != null) return;
            string name = example == null ? SafeName(currentProject.Name) + (toV1 ? "-v1" : "-v2") :
                SafeName(currentProject.Name + "-" + example["id"]!.GetValue<string>());
            var picker = new OpenFolderDialog { Title = T($"Waar mag SlyForge de map {name} maken?",
                $"Where should SlyForge create the {name} folder?") };
            PortableProjects.Configure(picker);
            if (picker.ShowDialog(this) != true) return;
            string workspace = Path.GetFullPath(Path.Combine(picker.FolderName, name));
            if (guestWorkspace != null && workspace.StartsWith(Path.TrimEndingDirectorySeparator(guestWorkspace.Root)
                    + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                throw new IOException(T("Kies een map buiten het bronproject.", "Choose a folder outside the source project."));
            if (project != currentProject || !ShaderEditing) return;
            var snapshot = CaptureProject();
            string path = CreateShaderVersionCopy(snapshot, Path.Combine(workspace, name + ".slyn"), example);
            Log(T("Projectkopie gemaakt · ", "Project copy created · ") + path);
            if (!ConfirmClose()) return;
            Open(path);
            if (HasPipeline(project)) PipelinePanel.IsExpanded = true;
        });
    }
}
