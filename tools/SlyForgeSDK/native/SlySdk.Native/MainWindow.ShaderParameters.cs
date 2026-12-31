using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using ICSharpCode.AvalonEdit.Document;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ShaderField(FrameworkElement Row, Slider Slider, TextBox Number, Button Reset, string Name);
    private readonly Dictionary<string, ShaderField> shaderFields = new();
    private readonly List<Expander> shaderGroups = new();
    private UndoStack? shaderHistory;
    private object? shaderDrag;
    private bool shaderSync;

    private void ConnectShaderDocument(string path, TextDocument source)
    {
        if (project == null || !IsGuestProject || !GuestShaders.Present(project) ||
            !GuestShaders.Source(path) && path != GuestWorkspace.Manifest) return;
        // A look changes three source documents and one manifest. AvalonEdit can
        // group changes across all four without a second, divergent undo buffer.
        if (shaderHistory == null)
        {
            shaderHistory = new UndoStack();
            shaderHistory.PropertyChanged += (_, _) => UpdateShaderHistory();
        }
        source.UndoStack = shaderHistory;
        source.TextChanged += (_, _) =>
        {
            // The foreground editor syncs via CodeChanged. Undo and redo can
            // also modify a source that is currently in a background tab.
            if (CodeEditor.Document != source && !sourceWindows.ContainsKey(path)) ApplySourceEdit(path, source);
        };
    }

    private void UpdateShaderHistory()
    {
        ShaderUndo.IsEnabled = shaderHistory?.CanUndo == true;
        ShaderRedo.IsEnabled = shaderHistory?.CanRedo == true;
    }

    private void UndoShader(object sender, RoutedEventArgs e)
    {
        if (!ShaderEditing || shaderHistory == null) return;
        if (sender == ShaderUndo && shaderHistory.CanUndo) shaderHistory.Undo();
        if (sender == ShaderRedo && shaderHistory.CanRedo) shaderHistory.Redo();
        RefreshShaderEditor();
    }

    private void ShaderSourceChanged(string path)
    {
        if (GuestShaders.Source(path))
        {
            CancelShaderCheck();
            shaderPassed = false;
            shaderError = null;
            QueueStageUpdate();
        }
        if (!shaderSync) RefreshShaderEditor();
    }

    private void ChangeShader(params (string Path, string Text)[] changes)
    {
        if (!ShaderEditing || shaderHistory == null || project is not { } p || shaderSync) return;
        var edits = changes.Where(change => p.Entries.ContainsKey(change.Path))
            .Select(change => (Source: GetScriptDocument(change.Path).Source, change.Text))
            .Where(item => item.Source.Text != item.Text).ToArray();
        if (edits.Length == 0) return;
        var history = shaderHistory;
        if (shaderDrag != null && history.LastGroupDescriptor == shaderDrag) history.StartContinuedUndoGroup(shaderDrag);
        else history.StartUndoGroup(shaderDrag);
        shaderSync = true;
        try
        {
            foreach (var (source, text) in edits)
            {
                string before = source.Text;
                int start = 0, end = 0, length = Math.Min(before.Length, text.Length);
                while (start < length && before[start] == text[start]) ++start;
                while (end < length - start && before[^(end + 1)] == text[^(end + 1)]) ++end;
                source.Replace(start, before.Length - start - end, text.Substring(start, text.Length - start - end));
            }
        }
        finally
        {
            history.EndUndoGroup();
            shaderSync = false;
            RefreshShaderEditor();
        }
    }

    private void LoadShaderExample(string id)
    {
        if (!ShaderEditing || project is not { } p || !GuestShaders.Stages.All(p.Entries.ContainsKey)) return;
        var look = ShaderCatalog.Presets.Single(x => x.Id == id);
        var manifest = p.ReadText(GuestWorkspace.Manifest);
        var strength = ShaderStrength.Read(manifest);
        ChangeShader((GuestShaders.Vertex, look.Vertex), (GuestShaders.Common, look.Common),
            (GuestShaders.Fragment, look.Fragment),
            (GuestWorkspace.Manifest, strength?.Set(manifest, look.Intensity) ?? manifest));
        OpenText(GuestShaders.Fragment);
        if (CodeEditor.IsVisible) EditorJump(1);
    }

    private void SetShaderNumber(string id, double value)
    {
        if (shaderSync || !ShaderEditing || project is not { } p) return;
        if (id == PipelineFieldPrefix + GuestShaderLut.MixKey) MixLut(value);
        else if (id.StartsWith(PipelineFieldPrefix, StringComparison.Ordinal))
            EditPipeline(pipe => pipe["params"]![id[PipelineFieldPrefix.Length..]] = value);
        else if (id == "intensity")
        {
            var manifest = p.ReadText(GuestWorkspace.Manifest);
            if (ShaderStrength.Read(manifest) is { } strength)
                ChangeShader((GuestWorkspace.Manifest, strength.Set(manifest, value / 100)));
        }
        else ChangeShader((GuestShaders.Fragment, ShaderCatalog.Set(p.ReadText(GuestShaders.Fragment), id, value)));
    }

    private void ResetShaderValues(object sender, RoutedEventArgs e)
    {
        if (!ShaderEditing || project is not { } p) return;
        if (sender is Button { Tag: string field } && field.StartsWith(PipelineFieldPrefix, StringComparison.Ordinal))
        {
            if (field == PipelineFieldPrefix + GuestShaderLut.MixKey) Try(() => MixLut(null));
            else Try(() => EditPipeline(pipe => pipe["params"]!.AsObject().Remove(field[PipelineFieldPrefix.Length..])));
            return;
        }
        var fragment = p.ReadText(GuestShaders.Fragment);
        string id = ShaderCatalog.Identify(fragment);
        var defaults = ShaderCatalog.Presets.FirstOrDefault(x => x.Id == id);
        if (defaults == null) return;
        string? only = (sender as Button)?.Tag as string;
        var manifest = p.ReadText(GuestWorkspace.Manifest);
        var values = ShaderCatalog.Read(fragment);
        foreach (var (key, value) in defaults.Defaults)
            if ((only == null || only == key) && values.ContainsKey(key))
                fragment = ShaderCatalog.Set(fragment, key, value);
        if ((only == null || only == "intensity") && ShaderStrength.Read(manifest) is { } strength)
            manifest = strength.Set(manifest, defaults.Intensity);
        ChangeShader((GuestShaders.Fragment, fragment), (GuestWorkspace.Manifest, manifest));
    }

    private void BuildShaderControls()
    {
        shaderFields.Clear();
        shaderGroups.Clear();
        ShaderControls.Children.Clear();
        Add(ShaderControls, "intensity", T("Intensiteit", "Intensity"), "%",
            T("Mengt het resultaat met de oorspronkelijke kleur. De scheiding blijft apart.",
              "Mixes the effect with the source colour. The split stays independent."), 0, 100, 5);
        foreach (var group in ShaderCatalog.Params.GroupBy(x => x.Group))
        {
            string label = group.Key.ToLowerInvariant() switch {
                "bloom" or "glow" => T("Gloed", "Bloom"),
                "tone" or "colour" or "color" => T("Kleur en toon", "Colour and tone"),
                "detail" or "details" => T("Detail", "Detail"),
                _ => T("Instellingen", "Parameters") };
            var fields = new StackPanel();
            var expander = new Expander { IsExpanded = true, Content = fields,
                Foreground = ShaderBrush("Text"), Margin = new Thickness(0, 5, 0, 3),
                Header = new TextBlock { Text = label, FontWeight = FontWeights.SemiBold,
                    TextWrapping = TextWrapping.Wrap, Foreground = ShaderBrush("AccentHover") } };
            shaderGroups.Add(expander);
            ShaderControls.Children.Add(expander);
            foreach (var item in group)
                Add(fields, item.Id, T(item.Nl, item.En), item.Unit, T(item.HelpNl, item.HelpEn), item.Min, item.Max, item.Step);
        }

        BuildPipelineControls(Add);

        void Add(Panel host, string id, string name, string unit, string help, double min, double max, double step)
        {
            string caption = name + (string.IsNullOrEmpty(unit) ? "" : " · " + unit);
            var row = new StackPanel { Margin = new Thickness(0, 4, 0, 1), ToolTip = help };
            var heading = new DockPanel();
            var reset = new Button { Content = "↺", Tag = id, Padding = new Thickness(4, 0, 4, 0),
                MinWidth = 24, MinHeight = 23, ToolTip = T("Herstel ", "Reset ") + name };
            DockPanel.SetDock(reset, Dock.Right);
            AutomationProperties.SetName(reset, (string)reset.ToolTip);
            reset.Click += ResetShaderValues;
            var input = new TextBox { Width = 56, TextAlignment = TextAlignment.Right, Margin = new Thickness(3, 0, 2, 0),
                Padding = new Thickness(2, 1, 3, 1), MinHeight = 23, VerticalContentAlignment = VerticalAlignment.Center,
                MaxLength = 12, ToolTip = $"{help}\n{Format(min)} – {Format(max)} · {T("stap", "step")} {Format(step)}" };
            DockPanel.SetDock(input, Dock.Right);
            AutomationProperties.SetName(input, caption);
            AutomationProperties.SetAutomationId(input, "ShaderInput_" + id);
            heading.Children.Add(reset);
            heading.Children.Add(input);
            heading.Children.Add(new TextBlock { Text = caption, VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap });
            row.Children.Add(heading);
            var slider = new Slider { Minimum = min, Maximum = max, SmallChange = step, LargeChange = step * 2,
                IsSnapToTickEnabled = true, IsMoveToPointEnabled = true, TickFrequency = step,
                Margin = new Thickness(0, 1, 0, 1), MinHeight = 22, Foreground = ShaderBrush("Accent") };
            AutomationProperties.SetName(slider, caption);
            AutomationProperties.SetHelpText(slider, help);
            AutomationProperties.SetAutomationId(slider, "Shader_" + id);
            row.Children.Add(slider);
            host.Children.Add(row);
            shaderFields.Add(id, new(row, slider, input, reset, name));
            slider.AddHandler(Thumb.DragStartedEvent, new DragStartedEventHandler((_, _) => shaderDrag = new object()));
            slider.AddHandler(Thumb.DragCompletedEvent, new DragCompletedEventHandler((_, _) => shaderDrag = null));
            slider.ValueChanged += (_, _) =>
            {
                if (!shaderSync && slider.IsEnabled) Try(() => SetShaderNumber(id, Math.Round(slider.Value, 8)));
            };
            input.LostKeyboardFocus += (_, _) => Commit();
            input.PreviewKeyDown += (_, e) =>
            {
                if (e.Key == Key.Escape) input.Text = Format(slider.Value);
                else if (e.Key == Key.Enter) Commit();
                else return;
                e.Handled = true;
                slider.Focus();
            };

            void Commit()
            {
                if (shaderSync || !input.IsEnabled || !ShaderEditing || input.Text == Format(slider.Value)) return;
                if (double.TryParse(input.Text.Trim().Replace(',', '.'), NumberStyles.Float, CultureInfo.InvariantCulture, out var value)
                    && double.IsFinite(value) && value >= min && value <= max)
                {
                    value = Math.Round(Math.Clamp(min + Math.Round((value - min) / step, MidpointRounding.AwayFromZero) * step, min, max), 8);
                    Try(() => SetShaderNumber(id, value));
                }
                else Status.Text = $"{name} · {Format(min)} – {Format(max)}";
                input.Text = Format(slider.Value);
            }
        }
    }

    private void RefreshShaderControls(ProjectArchive p)
    {
        var fragment = p.ReadText(GuestShaders.Fragment);
        var id = ShaderCatalog.Identify(fragment);
        var look = ShaderCatalog.Presets.FirstOrDefault(item => item.Id == id);
        var values = ShaderCatalog.Read(fragment);
        var intensity = ShaderStrength.Read(p.ReadText(GuestWorkspace.Manifest));
        var warnings = new List<string>();
        bool hasParams = look?.Defaults.Count > 0 || values.Count > 0;
        if (intensity is { } strength) values["intensity"] = strength.Value * 100;
        else warnings.Add(T("Herstel settings.sf_shader_strength.default in manifest.json. Voorbeeld op 100%.",
                            "Repair settings.sf_shader_strength.default in manifest.json. Preview uses 100%."));
        ShaderLookName.Text = look == null ? T("Eigen shader", "Custom shader") : T(look.Nl, look.En);
        ShaderLookDescription.Text = look == null ?
            T("Pas de bron aan of kies een voorbeeld.", "Edit the source or choose an example.") : T(look.DescriptionNl, look.DescriptionEn);
        shaderSync = true;
        try
        {
            var pipelineValues = RefreshPipelineControls(p);
            foreach (var group in shaderGroups) group.Visibility = hasParams ? Visibility.Visible : Visibility.Collapsed;
            var missing = new List<string>();
            foreach (var (key, field) in shaderFields)
            {
                bool pipeline = key.StartsWith(PipelineFieldPrefix, StringComparison.Ordinal);
                bool bound = pipeline ? pipelineValues.TryGetValue(key[PipelineFieldPrefix.Length..], out double value)
                    : values.TryGetValue(key, out value);
                bool hasDefault = pipeline || (key == "intensity" ? look != null : look?.Defaults.ContainsKey(key) == true);
                field.Slider.IsEnabled = field.Number.IsEnabled = bound;
                field.Reset.IsEnabled = bound && hasDefault;
                if (bound) field.Slider.Value = value;
                if (!field.Number.IsKeyboardFocusWithin || !bound)
                    field.Number.Text = bound ? Format(value) : "—";
                if (!pipeline && key != "intensity" && hasParams && !bound && hasDefault) missing.Add(field.Name);
            }
            if (missing.Count > 0) warnings.Add(T("Controleer de @sf-regels in post.frag voor ", "Check the @sf lines in post.frag for ") +
                string.Join(", ", missing) + ".");
            ShaderBindingWarning.Visibility = warnings.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            ShaderBindingWarning.Text = string.Join("\n", warnings);
            ShaderReset.IsEnabled = look != null && shaderFields.Any(pair =>
                !pair.Key.StartsWith(PipelineFieldPrefix, StringComparison.Ordinal) && pair.Value.Reset.IsEnabled);
            UpdateShaderHistory();
        }
        finally { shaderSync = false; }
        ShaderPreview.UpdateSources(p.ReadText(GuestShaders.Vertex), p.ReadText(GuestShaders.Common), fragment,
            intensity?.Value ?? 1, settings.Language != "en",
            HasPipeline(p) ? p.ReadText(GuestShaders.Pipeline) : null);
    }
}
