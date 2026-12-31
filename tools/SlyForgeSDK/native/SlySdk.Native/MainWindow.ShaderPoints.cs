using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Button? shaderPointButton;
    private StackPanel? lightParameterRows;

    private StackPanel AddShaderPointAction(StackPanel host)
    {
        shaderPointButton = new Button { Padding = new Thickness(4), Margin = new Thickness(0, 4, 0, 5) };
        AutomationProperties.SetAutomationId(shaderPointButton, "ShaderEditPoints");
        shaderPointButton.Click += (_, _) => Try(() => ShowPointEditor());
        host.Children.Add(shaderPointButton);
        host.Children.Add(lightParameterRows = new StackPanel());
        return lightParameterRows;
    }

    private static int AuthoredPointCount(JsonObject data) => data["points"]?.AsArray().Count ?? 0;

    private void RefreshPointAction(JsonObject data, string[] passes)
    {
        int count = AuthoredPointCount(data);
        if (count != 0)
        {
            ShaderCopy.IsEnabled = false;
            ShaderCopy.ToolTip = T("Behoud de v2-versie met puntlichten. Verwijder eerst alle puntlichten om naar v1 te kopiëren.",
                "Keep the v2 version with point lights. Remove all point lights before copying to v1.");
            if (!passes.Contains("lights") && pipelineGroups.TryGetValue("lights", out var lights))
                lights.Visibility = Visibility.Visible;
        }
        if (lightParameterRows != null)
            lightParameterRows.Visibility = passes.Contains("lights") ? Visibility.Visible : Visibility.Collapsed;
        if (shaderPointButton != null)
        {
            shaderPointButton.Content = new TextBlock { Text = T($"Puntlichten · {count}…", $"Point lights · {count}…"),
                TextWrapping = TextWrapping.Wrap };
            AutomationProperties.SetName(shaderPointButton, T("Puntlichten bewerken", "Edit point lights"));
            shaderPointButton.ToolTip = T("Plaats en bewerk lichtpunten per spelwereld. Test met F5.",
                "Place and edit lights by game world. Test them with F5.");
        }
    }

    private bool ShowPointEditor(Action<ShaderPointEditor>? proof = null)
    {
        if (!ShaderEditing || !HasPipeline(project) || project is not { } target ||
            shaderCheck != null || guestCancellation != null || proof != null && !IsSmokeTest()) return false;
        var before = CaptureProject();
        var dialog = new ShaderPointEditor(target, activeInstallation?.Worlds ?? [], activeWorld?.Record,
            settings.Language != "en")
        {
            Owner = this, FontSize = FontSize, SmokeProbe = proof != null,
            ApplyEdits = text =>
            {
                if (project != target || !ShaderEditing || !SameWorkingCopy(before, CaptureProject()))
                    throw new InvalidOperationException(T("Het project is gewijzigd. Open de lichtpunten opnieuw.",
                        "The project changed. Reopen the point lights."));
                ChangeShader((GuestShaders.Pipeline, text));
                return target.ReadText(GuestShaders.Pipeline) == text;
            }
        };
        Exception? problem = null;
        if (proof != null)
        {
            if (settings.Language != "en") { dialog.Width = dialog.MinWidth; dialog.Height = dialog.MinHeight; }
            dialog.Loaded += (_, _) => Dispatcher.InvokeAsync(() =>
            {
                try { proof(dialog); }
                catch (Exception issue) { problem = issue; }
                finally { if (dialog.IsVisible) dialog.Close(); }
            }, DispatcherPriority.ApplicationIdle);
        }
        bool saved = dialog.ShowDialog() == true;
        if (problem != null) throw new InvalidOperationException("Point light editor smoke failed.", problem);
        return saved;
    }

    private void SmokePointLights(string output)
    {
        if (!IsSmokeTest() || project == null || !HasPipeline(project)) throw new InvalidOperationException();
        string ReadSource() => project!.ReadText(GuestShaders.Pipeline);
        string previous = ReadSource();
        if (PassIds(GuestShaderPipeline.Parse(previous)).Contains("lights"))
            throw new InvalidDataException("Expected a look and bloom fixture.");
        ChangePipelinePass("lights", 0);
        string withLights = ReadSource();
        static void Click(Button button)
        {
            if (!button.IsEnabled) throw new InvalidOperationException(button.Name + " is disabled.");
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        static void Need(bool condition, string conditionName)
        {
            if (!condition) throw new InvalidDataException("Point editor · " + conditionName);
        }
        static void Populate(ShaderPointEditor p, bool second)
        {
            Click(p.AddPoint);
            Need(!p.Apply.IsEnabled && !p.CommitPoint.IsEnabled, "no automatic position");
            p.Identifier.Text = second ? "31" : "12";
            p.World.SelectedIndex = 4;
            p.XValue.Text = second ? "610" : "661";
            p.YValue.Text = second ? "-2600" : "-2400";
            p.ZValue.Text = second ? "100" : "185";
            p.Radius.Text = second ? "250" : "225";
            p.Red.Text = second ? "70" : "255";
            p.Green.Text = second ? "145" : "140";
            p.Blue.Text = second ? "250" : "75";
            p.Power.Text = second ? "45" : "60";
            Click(p.CommitPoint);
        }
        const string expected = "[[12,4,661,-2400,185,225,255,140,75,60],[31,4,610,-2600,100,250,70,145,250,45]]";
        foreach (string value in new[] { "1e2", "0.0", " -1", "-0", "005", "１００", "+12", "1000001" })
            Need(!ShaderPointEditor.Number(value, 2, out _), "numeric grammar " + value);

        foreach (string language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            FontSize = language == "nl" ? 16 : 13;
            Need(shaderPointButton != null && pipelineGroups["lights"].Visibility == Visibility.Visible, "inspector entry");
            bool saved = ShowPointEditor(p =>
            {
                Need(!p.Apply.IsEnabled && p.PointList.Items.Count == 0, "empty draft");
                Populate(p, false);
                Populate(p, true);
                p.Identifier.Text = "12";
                Need(!p.Apply.IsEnabled && !p.CommitPoint.IsEnabled, "duplicate ID");
                Click(p.RevertPoint);
                p.Red.Text = p.Green.Text = p.Blue.Text = "0";
                Need(!p.Apply.IsEnabled, "black light");
                Click(p.RevertPoint);
                p.Radius.Text = "1201";
                Need(!p.Apply.IsEnabled, "radius bound");
                p.Radius.Text = "1200";
                Click(p.CommitPoint);
                Click(p.DeletePoint);
                Need(p.PointList.Items.Count == 1, "remove");
                Populate(p, true);
                p.UpdateLayout();
                Need(p.PointList.ActualHeight > 90 && p.XValue.ActualWidth >= 74 && p.World.ActualWidth >= 120 &&
                    p.Apply.IsVisible && p.Apply.ActualWidth > 50 && p.PreviewTint.ToolTip?.ToString() == "#4691FA",
                    "field sizing and colour");
                CaptureValueForm(p, output, $"point-lights-{language}.png");
                Click(p.Apply);
            });
            var data = GuestShaderPipeline.Parse(ReadSource());
            Need(saved && data["points"]?.ToJsonString() == expected && !ShaderCopy.IsEnabled, "accepted point data");
            data.Remove("points");
            Need(JsonNode.DeepEquals(data, GuestShaderPipeline.Parse(withLights)), "unrelated graph values");
            string edited = ReadSource();
            Need(!ShowPointEditor(p =>
            {
                p.Power.Text = "1";
                Click(p.CommitPoint);
                p.Close();
            }) && edited == ReadSource(), "discarded partial edits");
            ChangePipelinePass("lights", 0);
            Need(GuestShaderPipeline.Parse(ReadSource())["points"]?.ToJsonString() == expected &&
                pipelineGroups["lights"].Visibility == Visibility.Visible &&
                lightParameterRows?.Visibility == Visibility.Collapsed, "dormant values");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            Need(ReadSource() == edited, "undo disabled pass");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            Need(ReadSource() == withLights && ShaderCopy.IsEnabled, "single undo");
            UndoShader(ShaderRedo, new RoutedEventArgs());
            Need(ReadSource() == edited, "redo");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            File.AppendAllText(Path.Combine(output, "pipeline-checks.txt"), $"PASS {language} · point lights, scope and undo\n");
        }
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Need(previous == ReadSource(), "exact fixture restoration");
    }

    // The F5 smoke uses only the built-in Luna fixture. The second marker
    // belongs to v_canal and must be absent in the v_ext camera.
    private void PreparePointSmoke(string output)
    {
        if (!IsSmokeTest() || project == null || !HasPipeline(project)) throw new InvalidOperationException();
        static void Set(ShaderPointEditor p, string id, int world, string x, string y, string z, string radius)
        {
            p.AddPoint.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            p.Identifier.Text = id;
            p.World.SelectedIndex = world;
            p.XValue.Text = x;
            p.YValue.Text = y;
            p.ZValue.Text = z;
            p.Radius.Text = radius;
            if (!p.CommitPoint.IsEnabled) throw new InvalidOperationException(p.Hint.Text);
            p.CommitPoint.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        if (!ShowPointEditor(p =>
        {
            Set(p, "12", 3, "6880", "4796", "340", "450");
            Set(p, "31", 4, "610", "-2600", "100", "250");
            p.UpdateLayout();
            CaptureValueForm(p, output, "point-lights-f5.png");
            p.Apply.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        })) throw new InvalidOperationException("Point authoring failed.");
        Save(false);
        var data = GuestShaderPipeline.Parse(project.ReadText(GuestShaders.Pipeline));
        if (AuthoredPointCount(data) != 2 || !PassIds(data).Contains("lights") ||
            data["technique"]!.GetValue<string>() == "raster") throw new InvalidDataException("Inactive point fixture.");
    }

    private static void CheckPointCapture(string file, string output)
    {
        using var stream = File.OpenRead(file);
        using var reader = new BinaryReader(stream);
        stream.Position = 20;
        if (reader.ReadInt32() != 3) throw new InvalidDataException("Expected a Venice exterior capture.");
        stream.Position = 34;
        int n = reader.ReadUInt16();
        if (n is < 1 or > 128) throw new InvalidDataException("Invalid capture light count.");
        int matches = 0;
        for (int i = 0; i < n; ++i)
        {
            stream.Position = 192 + i * 36 + 4;
            float x = reader.ReadSingle(), y = reader.ReadSingle(), z = reader.ReadSingle(), r = reader.ReadSingle();
            if (x == 6880 && y == 4796 && z == 340 && r == 450) ++matches;
            if (x == 610 && y == -2600 && z == 100 && r == 250)
                throw new InvalidDataException("A point for another world reached this view.");
        }
        if (matches != 1) throw new InvalidDataException("Expected one authored point in the submitted light records.");
        File.WriteAllText(Path.Combine(output, "point-lights-pass.txt"),
            $"v_ext · {n} submitted lights · matching world marker once · other world absent · pixel contribution unmeasured");
    }
}
