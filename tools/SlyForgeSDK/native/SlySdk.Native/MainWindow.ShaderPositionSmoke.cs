using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using static SlySdk.Native.ShaderCaptureFile;

namespace SlySdk.Native;

public partial class MainWindow
{
    // One chosen pixel from a real capture. No game launch, guest code,
    // settings reuse, automatic search over scene geometry or raw-plane export.
    private async Task SmokeShaderPosition(string output, string[] options)
    {
        if (!IsSmokeTest() || options.Length is not (1 or 3)) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        string file = Path.GetFullPath(options[0]);
        var view = await Task.Run(() => SurfaceView.Open(file));
        int x = options.Length == 1 ? view.Width / 2 : int.Parse(options[1], CultureInfo.InvariantCulture);
        int y = options.Length == 1 ? view.Height * 2 / 3 : int.Parse(options[2], CultureInfo.InvariantCulture);
        if (x < 0 || y < 0 || x >= view.Width || y >= view.Height) throw new InvalidDataException("Pixel outside capture.");
        var digest = ProjectArchive.FileHash(file);
        bool reference = digest.ToLowerInvariant() is
            "4aa6ac8a40580848191a60d9f2df5e576ff6010af1222e6bd6fc78fa2da1bd49" or
            "256dc18a1053e2c9866ed550183137cb92b9c45994485d57451d3c5b5a64b43e";
        string? diffuse = reference ? await Task.Run(() => view.VerifyDiffuseFixture(CancellationToken.None)) : null;
        int? lampPixels = null;
        await Task.Run(() => RejectInvalidViews(file));
        var sample = GuestShaders.Starter("Luna Notte", "SlyForge");
        sample.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        string path = GuestWorkspace.CreateRecovered(sample, Path.Combine(output, "project", "Luna.slyn"));
        Open(path);
        OpenText(GuestShaders.Pipeline);
        string original = project!.ReadText(GuestShaders.Pipeline);
        static void Need(bool condition, string detail)
        {
            if (!condition) throw new InvalidDataException("Position · " + detail);
        }
        static void Click(Button button)
        {
            Need(button.IsEnabled, button.Name);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        static void KeyPress(ShaderSurfacePicker picker, Key key)
        {
            picker.PickFrame.Focus();
            var e = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(picker.PickFrame)!,
                Environment.TickCount, key) { RoutedEvent = Keyboard.PreviewKeyDownEvent };
            picker.PickFrame.RaiseEvent(e);
            Need(e.Handled, "keyboard " + key);
        }
        SurfacePosition? observed = null;
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            bool nl = language == "nl";
            FontSize = nl ? 16 : 13;
            SurfacePosition? chosen = null;
            bool applied = ShowPointEditor(editor =>
            {
                Need(editor.PickSurfaceButton.IsEnabled && editor.PickSurfaceButton.IsVisible, "surface action");
                Need(!editor.PickPosition(view, picker => { picker.Close(); return Task.CompletedTask; }) && !editor.Apply.IsEnabled &&
                    editor.PointList.Items.Count == 0, "cancel left an empty draft");
                Need(editor.PickPosition(view, async picker =>
                {
                    picker.UpdateLayout();
                    Rect rect = picker.ImageBounds;
                    Need(picker.LightInfo.Text.Contains(ShaderLampShadows.CaptureNote(nl)), "capture omits shadow mask");
                    Need(rect.Width >= 200 && rect.Height >= 120 && picker.SelectSurface.IsVisible &&
                        picker.SelectLamp.IsVisible && !picker.SelectLamp.IsEnabled, "laptop layout");
                    picker.ClickAt(new System.Windows.Point(rect.Left - .1, rect.Top));
                    Need(picker.Measured == null && !picker.SelectSurface.IsEnabled, "letterbox rejected");
                    picker.ClickAt(new System.Windows.Point(rect.Left + (x + .5) * rect.Width / view.Width,
                        rect.Top + (y + .5) * rect.Height / view.Height));
                    var hit = picker.Measured ?? throw new InvalidDataException("Choose a pixel with valid scene depth.");
                    Need(picker.CursorPixel == (x, y) && hit.World == view.World, "top-down source pixel");
                    if (observed != null) Need(hit == observed, "same point at both sizes");
                    observed = hit;
                    KeyPress(picker, x > 0 ? Key.Left : Key.Right);
                    Need(picker.Measured == null && !picker.SelectLamp.IsEnabled, "discard stale pick");
                    KeyPress(picker, x > 0 ? Key.Right : Key.Left);
                    KeyPress(picker, nl ? Key.Enter : Key.Space);
                    Need(picker.Measured == hit && picker.SelectSurface.IsEnabled, "keyboard and click agree");
                    picker.Lift.Text = "-1";
                    Need(!picker.SelectLamp.IsEnabled && picker.SelectSurface.IsEnabled, "invalid lift");
                    picker.Lift.Text = "50";
                    Need(picker.SelectLamp.IsEnabled && picker.Measured == hit, "independent height proposal");
                    picker.UpdateLayout();
                    CaptureValueForm(picker, output, $"surface-{language}.png");
                    int changed = await picker.VerifyLampAsync();
                    if (reference && x == 640 && y == 480)
                    {
                        Need(hit == new SurfacePosition(4, 635, -2138, 70), "reference coordinates");
                        Need(changed > 0 && changed < view.Width * view.Height, "local diffuse response");
                    }
                    Need(lampPixels == null || lampPixels == changed, "both window sizes render the same pixels");
                    lampPixels = changed;
                    CaptureValueForm(picker, output, $"surface-light-{language}.png");
                    Need(rect == picker.ImageBounds, $"stable picking area {rect} / {picker.ImageBounds}");
                    Click(nl ? picker.SelectLamp : picker.SelectSurface);
                    chosen = picker.Chosen;
                    Need(chosen == (nl ? hit with { Z = hit.Z + 50 } : hit), "selected destination");
                }), "capture accepted");
                var point = chosen!;
                Need(point.World == editor.World.SelectedIndex && editor.XValue.Text == point.X.ToString(CultureInfo.InvariantCulture) &&
                    editor.YValue.Text == point.Y.ToString(CultureInfo.InvariantCulture) &&
                    editor.ZValue.Text == point.Z.ToString(CultureInfo.InvariantCulture) &&
                    editor.SurfaceHint.Visibility == Visibility.Visible, "editable coordinates");
                editor.ZValue.Text = (point.Z + 1).ToString(CultureInfo.InvariantCulture);
                Need(editor.Apply.IsEnabled, "manual refinement");
                editor.ZValue.Text = point.Z.ToString(CultureInfo.InvariantCulture);
                editor.UpdateLayout();
                Need(editor.EmptyList.IsVisible && !editor.PointList.IsVisible &&
                    editor.EmptyList.ActualHeight + editor.EmptyList.Margin.Top + editor.EmptyList.Margin.Bottom + 1 >=
                    editor.EmptyList.DesiredSize.Height,
                    "draft help unobstructed");
                CaptureValueForm(editor, output, $"surface-draft-{language}.png");
                Click(editor.Apply);
            });
            Need(applied && chosen != null, "applied");
            var graph = GuestShaderPipeline.Parse(project.ReadText(GuestShaders.Pipeline));
            int[] row = graph["points"]!.AsArray().Single()!.AsArray().Select(v => v!.GetValue<int>()).ToArray();
            Need(row[1] == chosen!.World && row[2] == chosen.X && row[3] == chosen.Y && row[4] == chosen.Z,
                "saved integer world and point");
            Need(row.Skip(5).SequenceEqual(nl ? new[] { 278, 245, 90, 52, 75 } : new[] { 225, 255, 140, 75, 60 }),
                "using the surface keeps original light settings, using the lamp applies the proposal");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            Need(project.ReadText(GuestShaders.Pipeline) == original, "single undo restored original");
        }
        Need(observed != null && digest == ProjectArchive.FileHash(file), "original unchanged");
        File.WriteAllText(Path.Combine(output, "position-pass.json"), JsonSerializer.Serialize(new
        {
            digest, view.World, view.Index, view.Width, view.Height, view.Backend, x, y, measured = observed,
            lampZ = observed!.Z + 50, lampPixels, diffuse, cursor = "mouse arrows enter space", languages = new[] { "nl", "en" }
        }));
    }

    private static void RejectInvalidViews(string path)
    {
        static void Reject(byte[] bytes)
        {
            try { _ = SurfaceView.Decode(bytes); }
            catch (InvalidDataException) { return; }
            throw new InvalidOperationException("An invalid or synthetic surface was accepted.");
        }
        Reject([137,80,78,71,13,10,26,10]);
        using var stream = File.OpenRead(path);
        if (stream.Length is < 2535 or > 67108864) throw new InvalidDataException("Capture size");
        var raw = new byte[(int)stream.Length];
        stream.ReadExactly(raw);
        raw[^1] ^= 1;
        Reject(raw);
        raw[^1] ^= 1;
        void Corrupt(int offset, byte value)
        {
            var old = raw[offset];
            raw[offset] = value;
            SHA256.HashData(raw.AsSpan(0, raw.Length - 32), raw.AsSpan(raw.Length - 32));
            Reject(raw);
            raw[offset] = old;
        }
        Corrupt(20, 40);
        Corrupt(36, 0);
        Corrupt(72, 1);
        int submitted = System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(raw.AsSpan(34));
        int start = 192 + 36 * submitted;
        Corrupt(start, (byte)(raw[start] ^ 1));
        Corrupt(start + 2304 + 3, 0);
        raw[10] = 3;
        Corrupt(11, 2);
    }
}
