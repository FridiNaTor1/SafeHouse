using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the buttons, selector events and document undo stack. The original
    // browser fixture is never opened for writing or launched in the game.
    private async Task SmokeDynamicShaderPasses(string output)
    {
        if (!IsSmokeTest() || !HasPipeline(project)) throw new InvalidOperationException();
        if (PipelineChoices.Count <= 3) return;
        string ReadText() => project!.ReadText(GuestShaders.Pipeline);
        string[] Order() => PassIds(GuestShaderPipeline.Parse(ReadText()));
        var initial = ReadText();
        var original = Order();
        var inactive = PipelineChoices.Keys.Except(original).ToArray();
        if (PipelineSchema["examples"] is System.Text.Json.Nodes.JsonArray { Count: > 0 } examples)
        {
            var before = GuestShaderPipeline.Parse(initial);
            int sampleNumber = 0;
            foreach (var recipe in examples.OfType<System.Text.Json.Nodes.JsonObject>())
            {
                string sample = CreateShaderVersionCopy(project!, Path.Combine(output, $"example-{++sampleNumber}", "Studio.slyn"), recipe);
                var reopened = ProjectArchive.Load(sample);
                var after = GuestShaderPipeline.Parse(reopened.ReadText(GuestShaders.Pipeline));
                if (!PassIds(after).SequenceEqual(PassIds(recipe)) ||
                    after["technique"]!.GetValue<string>() != before["technique"]!.GetValue<string>() ||
                    after["debug"]?.GetValue<string>() != before["debug"]?.GetValue<string>() ||
                    !GuestShaders.Stages.Append(GuestWorkspace.Manifest)
                        .All(k => reopened.Entries[k].SequenceEqual(project!.Entries[k])) ||
                    reopened.Manifest["projectGuid"]?.ToString() == project!.Manifest["projectGuid"]?.ToString() ||
                    initial != ReadText())
                    throw new InvalidDataException("A graph copy changed the wrong data.");
                var expected = GuestShaderPipeline.Values(before);
                foreach (var entry in recipe["params"]!.AsObject())
                    expected[entry.Key] = entry.Value!.GetValue<double>();
                if (!GuestShaderPipeline.Values(after).All(entry => entry.Value == expected[entry.Key]))
                    throw new InvalidDataException("A graph copy lost an unrelated parameter.");
            }
        }
        OpenPipelineSource(PipelineFile, new RoutedEventArgs());
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            FontSize = language == "nl" ? 16 : 13;
            Width = language == "nl" ? MinWidth : 1510;
            Height = language == "nl" ? MinHeight : 940;
            shaderView = ShaderView.Code;
            LayoutShaderView(true);
            PipelinePanel.IsExpanded = true;
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);

            foreach (var pass in inactive)
            {
                var before = Order();
                var add = PipelinePasses.Children.OfType<Button>().Single(b => AutomationProperties.GetAutomationId(b) == "ShaderAddPass");
                add.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                var menu = add.ContextMenu ?? throw new InvalidOperationException("No pass menu");
                try
                {
                    var items = menu.Items.OfType<MenuItem>().ToArray();
                    var actual = items.Select(item => AutomationProperties.GetAutomationId(item)).ToHashSet();
                    var expected = PipelineChoices.Keys.Except(before).Select(id => "ShaderAdd_" + id);
                    if (actual.Count != items.Length || !actual.SetEquals(expected))
                        throw new InvalidDataException("The available steps do not match the catalog.");
                    items.Single(item => AutomationProperties.GetAutomationId(item) == "ShaderAdd_" + pass)
                        .RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
                }
                finally { menu.IsOpen = false; }
                if (!Order().SequenceEqual(before.Append(pass))) throw new InvalidDataException("Failed to append " + pass);
            }

            PipelinePasses.BringIntoView();
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            var rows = PipelinePasses.Children.OfType<DockPanel>().ToArray();
            if (rows.Length != PipelineChoices.Count) throw new InvalidDataException("Unexpected active pass count.");
            foreach (var row in rows)
            {
                var check = row.Children.OfType<CheckBox>().Single();
                var label = (TextBlock)check.Content;
                if (row.Children.OfType<DockPanel>().SingleOrDefault() is { } controls)
                {
                    bool below = DockPanel.GetDock(controls) == Dock.Bottom;
                    var ordinal = controls.Children.OfType<TextBlock>().Single();
                    if (ordinal.IsVisible != below || controls.Children.OfType<Button>().Count() != 2 ||
                        (below && controls.TranslatePoint(new Point(), row).Y + 1 < check.ActualHeight))
                        throw new InvalidDataException($"Clipped {language} ordering controls for {label.Text}");
                }
                if (check.ActualWidth < 35 || label.ActualWidth + 18 > check.ActualWidth + 1 ||
                    row.ActualWidth > PipelinePasses.ActualWidth + 1 || label.ActualHeight + .5 < label.DesiredSize.Height)
                    throw new InvalidDataException($"Clipped {language} step {label.Text} · {check.ActualWidth}, {label.ActualWidth}, {row.ActualWidth}");
            }
            CaptureValueForm(this, output, $"shader-passes-{language}.png");
            foreach (var (key, selector) in pipelineSelectors)
            {
                if (selector.Items.Count < 2) throw new InvalidDataException("Missing choices · " + key);
                var before = ReadText();
                selector.SelectedIndex = selector.SelectedIndex == 0 ? 1 : 0;
                var after = GuestShaderPipeline.Values(GuestShaderPipeline.Parse(ReadText()));
                if (before == ReadText() || selector.SelectedValue is not double id ||
                    id != after[key] || id != Math.Truncate(id)) throw new InvalidDataException("Choice · " + key);
                UndoShader(ShaderUndo, new RoutedEventArgs());
                if (before != ReadText()) throw new InvalidDataException("Choice undo · " + key);
            }
            foreach (var _ in inactive) UndoShader(ShaderUndo, new RoutedEventArgs());
            if (initial != ReadText() || !original.SequenceEqual(Order()))
                throw new InvalidDataException("Pass menu undo changed unedited data.");
            File.AppendAllText(Path.Combine(output, "pipeline-checks.txt"),
                $"PASS {language} · {rows.Length} steps, {pipelineSelectors.Count} numeric choices, source restored\n");
        }
    }
}
