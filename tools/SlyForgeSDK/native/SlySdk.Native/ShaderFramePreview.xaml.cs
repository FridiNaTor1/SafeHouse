using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

// Only known colour kernels run here. Shader validation, rendering and F5 stay out of process.
public partial class ShaderFramePreview : UserControl
{
    private sealed record SourceText(string Vertex, string Common, string Fragment, double Intensity, string? Pipeline = null);
    private SourceText? sources;
    private Frame? input;
    private Result? output;
    private CancellationTokenSource? rendering;
    private int probeX, probeY;
    private bool dutch;

    internal Task Pending { get; private set; } = Task.CompletedTask;
    internal bool IsCurrent { get; private set; }
    internal string? CurrentLook => IsCurrent ? output?.Id : null;

    public ShaderFramePreview()
    {
        InitializeComponent();
        Localize();
        Loaded += (_, _) => Activate();
        Unloaded += (_, _) => Suspend();
        IsVisibleChanged += (_, _) => { if (IsVisible) Activate(); else Suspend(); };
        SizeChanged += (_, _) => LayoutPreview();
        Divider.ValueChanged += (_, _) => Cut();
        Half.Click += (_, _) => { Divider.Value = 50; Divider.Focus(); };
        ActualSize.Checked += (_, _) => { LayoutPicture(); ShowProbe(); };
        ActualSize.Unchecked += (_, _) => { Probe.Visibility = Visibility.Collapsed; LayoutPicture(); };
        Difference.Checked += (_, _) => Cut();
        Difference.Unchecked += (_, _) => Cut();
        PinnedTime.ValueChanged += (_, _) => Schedule();
        BufferPicker.SelectionChanged += (_, _) => { if (!settingBuffers) Schedule(); };
    }

    private void LayoutPreview()
    {
        // A low editor strip has room for the image beside the tools. Never force
        // the creator to scroll past the entire toolbar to see the first scanline.
        bool compact = ActualHeight < 282;
        bool side = compact && ActualWidth >= 540;
        Grid.SetColumn(Heading, side ? 1 : 0);
        Grid.SetColumn(Details, side ? 1 : 0);
        Grid.SetRow(Heading, compact && !side ? 1 : 0);
        Grid.SetRow(Details, side ? 1 : 2);
        Grid.SetRow(ImageArea, compact ? 0 : 1);
        Grid.SetRowSpan(ImageArea, side ? 3 : 1);
        ControlColumn.Width = new GridLength(side ? 330 : 0);
        PhotoRow.MinHeight = compact ? 0 : 145;
        ImageArea.VerticalAlignment = compact ? VerticalAlignment.Top : VerticalAlignment.Stretch;
        ImageArea.Height = compact ? Math.Max(64, ActualHeight - (side ? 0 : 36)) : double.NaN;
    }

    private string T(string nl, string en) => dutch ? nl : en;

    private void Localize()
    {
        Quay.Content = T("Kade", "Quay");
        Quay.ToolTip = T("Kade in de schemering · synthetisch", "Quay at dusk · synthetic");
        LocalImage.Content = T("Afbeelding…", "Image…");
        LocalImage.ToolTip = T("Kies een lokaal beeld. Het blijft buiten je project.",
            "Choose a local image. It stays outside your project.");
        ClearFrames.Content = T("Wis opnamen", "Clear frames");
        ClearFrames.ToolTip = T("Vergeet de laatste drie levels uit deze sessie. Opgeslagen PNG’s blijven behouden.",
            "Forget the last three levels from this session. Saved PNG files are kept.");
        ExportResult.Content = T("Resultaat opslaan…", "Save result…");
        ExportResult.ToolTip = T("Na · volledige CPU-kleurweergave als PNG, zonder schuif of verschilbeeld. Kies de eindbuffer.",
            "After · full CPU colour preview as PNG, without the divider or difference overlay. Select Final image.");
        UpdateCaptureAction();
        BeforeLabel.Text = T("Voor", "Before");
        Half.Content = T("Midden", "Center");
        Half.ToolTip = T("Zet de scheiding terug op 50%.", "Reset the divider to 50%.");
        Difference.Content = T("Verschil ×4", "Difference ×4");
        Difference.ToolTip = T("Toon rechts het absolute RGB-verschil. De analyseresultaten blijven gelijk.",
            "Show absolute RGB differences on the right. Readouts still refer to the result.");
        ActualSize.ToolTip = T("Eén beeldpixel per schermpixel", "One image pixel per display pixel");
        AutomationProperties.SetName(ActualSize, (string)ActualSize.ToolTip);
        AutomationProperties.SetName(Divider, T("Scheiding voor en na", "Before and after divider"));
        AutomationProperties.SetHelpText(Divider, T(
            "Sleep of gebruik de pijlen. Met Shift en de pijlen onderzoek je één pixel tegelijk.",
            "Drag or use the arrow keys. Hold Shift with arrow keys to inspect individual pixels."));
        TimeLabel.Text = T("Vaste tijd", "Pinned time");
        AutomationProperties.SetLabeledBy(PinnedTime, TimeLabel);
        PixelCodes.ToolTip = Reading.ToolTip = AutomationProperties.GetHelpText(Divider);
        ResultLabel.ToolTip = T("CPU-benadering op opgeslagen RGB. Alleen kleur, inclusief eventueel zichtbare HUD. Test GLSL vóór de HUD met F5.",
            "CPU approximation on stored RGB. Colour only, including any visible HUD. Test pre-HUD GLSL with F5.");
        SourceDescription();
        Cut();
    }

    internal void UpdateSources(string vertex, string common, string fragment, double intensity, bool dutch,
        string? pipeline = null)
    {
        var next = new SourceText(vertex, common, fragment, intensity, pipeline);
        bool refreshBuffers = this.dutch != dutch || sources?.Pipeline != pipeline;
        if (this.dutch != dutch)
        {
            this.dutch = dutch;
            Localize();
        }
        else if (sources == next) return;
        sources = next;
        if (refreshBuffers) ConfigureBuffers(pipeline);
        Schedule();
    }

    private void Activate()
    {
        if (!IsLoaded || !IsVisible) return;
        RefreshGameSource();
        if (rendering != null) return;
        if (input is null) UseQuay();
        else if (!IsCurrent) Schedule();
    }

    private void Suspend()
    {
        rendering?.Cancel();
        rendering = null;
        capture?.Cancel();
    }

    private void Schedule()
    {
        rendering?.Cancel();
        rendering = null;
        IsCurrent = false;
        UpdateExports();
        TimeValue.Text = $"{PinnedTime.Value:0.00} s";
        if (!IsLoaded || !IsVisible || input == null || sources == null) return;
        Status(T("Voorbeeld bijwerken…", "Updating reference…"));
        rendering = new CancellationTokenSource();
        Pending = Render(sources, input, (float)PinnedTime.Value, SelectedBuffer(), rendering);
    }

    private async Task Render(SourceText text, Frame frame, float time, BufferView? view, CancellationTokenSource request)
    {
        var token = request.Token;
        try
        {
            await Task.Delay(75, token);
            if (request != rendering || token.IsCancellationRequested) return;
            if (text.Pipeline != null && !CanShow(view)) return;
            var result = await Task.Run(() => Process(text, frame, time, token, view), token);
            if (request != rendering || token.IsCancellationRequested) return;
            if (result == null)
            {
                TimeControls.Visibility = Visibility.Collapsed;
                Status(output == null
                    ? T("Eigen GLSL · alleen bronbeeld. Test met F5.", "Custom GLSL · input only. Test with F5.")
                    : T("Vorig resultaat · test je GLSL met F5.", "Previous result · test your GLSL with F5."), true);
                return;
            }
            output = result;
            IsCurrent = true;
            UpdateExports();
            TimeControls.Visibility = result.UsesTime ? Visibility.Visible : Visibility.Collapsed;
            if (view == null)
                Status(T($"CPU-voorbeeld · {result.Look!.Nl} · {text.Intensity:P0} · alleen kleur",
                    $"CPU reference · {result.Look!.En} · {text.Intensity:P0} · colour only"));
            else ReportBuffer(view, text.Intensity);
            Cut();
            DrawHistogram(result.Histogram);
            Inspect();
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception)
        {
            if (request == rendering)
                Status(T("Voorbeeld niet bijgewerkt. Test met F5.", "Reference out of date. Test with F5."), true);
        }
        finally
        {
            if (request == rendering) rendering = null;
            request.Dispose();
        }
    }

    private void Status(string text, bool warn = false)
    {
        ResultLabel.Text = text;
        ResultLabel.SetResourceReference(TextBlock.ForegroundProperty, warn ? "Warning" : "Muted");
    }

    private void ViewportResized(object sender, SizeChangedEventArgs args) => LayoutPicture();

    protected override void OnDpiChanged(DpiScale oldDpi, DpiScale newDpi)
    {
        base.OnDpiChanged(oldDpi, newDpi);
        LayoutPicture();
    }

    private void LayoutPicture()
    {
        if (input == null || Viewport.ActualWidth <= 0 || Viewport.ActualHeight <= 0) return;
        bool zoom = ActualSize.IsChecked == true;
        var dpi = VisualTreeHelper.GetDpi(this);
        var fit = Math.Min(Viewport.ActualWidth / input.Width, Viewport.ActualHeight / input.Height);
        Picture.Width = input.Width * (zoom ? 1 / dpi.DpiScaleX : fit);
        Picture.Height = input.Height * (zoom ? 1 / dpi.DpiScaleY : fit);
        var bars = zoom ? ScrollBarVisibility.Auto : ScrollBarVisibility.Disabled;
        Viewport.MaxHeight = zoom ? Math.Max(145, ActualHeight - 165) : double.PositiveInfinity;
        Viewport.VerticalScrollBarVisibility = Viewport.HorizontalScrollBarVisibility = bars;
        Stage.Width = zoom ? Picture.Width : double.NaN;
        Stage.Height = zoom ? Picture.Height : double.NaN;
        Canvas.SetLeft(Picture, zoom ? 0 : (Viewport.ActualWidth - Picture.Width) / 2);
        Canvas.SetTop(Picture, zoom ? 0 : (Viewport.ActualHeight - Picture.Height) / 2);
        RenderOptions.SetBitmapScalingMode(Picture, zoom ? BitmapScalingMode.NearestNeighbor : BitmapScalingMode.Fant);
        Cut();
    }

    private void Cut()
    {
        bool difference = Difference.IsChecked == true;
        AfterLabel.Text = difference ? "Δ ×4" : SelectedBuffer() is { Buffer: not "final" } ? "Buffer" : T("Na", "After");
        ActualSize.IsEnabled = Divider.IsEnabled = input != null;
        Half.IsEnabled = Difference.IsEnabled = output != null;
        var width = Picture.Width;
        var height = Picture.Height;
        var left = output == null ? width : width * Divider.Value / 100;
        // Clip both layers. An unclipped original would show through partially transparent results.
        Before.Clip = new RectangleGeometry(new Rect(0, 0, left, height));
        After.Clip = new RectangleGeometry(new Rect(left, 0, Math.Max(0, width - left), height));
        After.Source = difference ? output?.Difference : output?.Image;
        DividerLine.Height = height;
        Canvas.SetLeft(DividerLine, left - DividerLine.Width / 2);
        DividerLine.Visibility = left > 0 && left < width ? Visibility.Visible : Visibility.Collapsed;
        LeftBadge.Visibility = left > 85 ? Visibility.Visible : Visibility.Collapsed;
        RightBadge.Visibility = width - left > 85 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void StartDrag(object sender, MouseButtonEventArgs e)
    {
        Divider.Focus();
        Divider.CaptureMouse();
        MovePointer(sender, e);
        e.Handled = true;
    }

    private void EndDrag(object sender, MouseButtonEventArgs e)
    {
        if (!Divider.IsMouseCaptured) return;
        MovePointer(sender, e);
        Divider.ReleaseMouseCapture();
        e.Handled = true;
    }

    private void MovePointer(object sender, MouseEventArgs e)
    {
        if (input == null || Picture.ActualWidth <= 0 || Picture.ActualHeight <= 0) return;
        var point = e.GetPosition(Picture);
        double x = Math.Clamp(point.X / Picture.ActualWidth, 0, 1);
        double y = Math.Clamp(point.Y / Picture.ActualHeight, 0, 1);
        if (Divider.IsMouseCaptured) Divider.Value = x * 100;
        probeX = Math.Min((int)(input.Width * x), input.Width - 1);
        probeY = Math.Min((int)(input.Height * y), input.Height - 1);
        Probe.Visibility = Visibility.Collapsed;
        Inspect();
    }

    private void NavigateImage(object sender, KeyEventArgs e)
    {
        if (ApplyImageKey(e.Key, Keyboard.Modifiers)) e.Handled = true;
    }

    private bool ApplyImageKey(Key key, ModifierKeys modifiers)
    {
        if (input == null) return false;
        if (modifiers == ModifierKeys.Shift)
        {
            switch (key)
            {
                case Key.Left: probeX--; break;
                case Key.Right: probeX++; break;
                case Key.Up: probeY--; break;
                case Key.Down: probeY++; break;
                default: return false;
            }
            probeX = Math.Clamp(probeX, 0, input.Width - 1);
            probeY = Math.Clamp(probeY, 0, input.Height - 1);
            ShowProbe();
            Inspect();
        }
        else if (modifiers == ModifierKeys.None)
        {
            switch (key)
            {
                case Key.Left: case Key.Down: Divider.Value -= 1; break;
                case Key.Right: case Key.Up: Divider.Value += 1; break;
                case Key.PageUp: Divider.Value += 10; break;
                case Key.PageDown: Divider.Value -= 10; break;
                case Key.Home: Divider.Value = 0; break;
                case Key.End: Divider.Value = 100; break;
                case Key.Space: Divider.Value = 50; break;
                default: return false;
            }
        }
        else return false;
        return true;
    }

    private void ShowProbe()
    {
        if (input == null) return;
        var x = (probeX + 0.5) * Picture.Width / input.Width;
        var y = (probeY + 0.5) * Picture.Height / input.Height;
        Canvas.SetLeft(Probe, x - Probe.Width / 2);
        Canvas.SetTop(Probe, y - Probe.Height / 2);
        Probe.Visibility = Visibility.Visible;
        if (ActualSize.IsChecked == true)
        {
            Viewport.ScrollToHorizontalOffset(Math.Max(0, x - Viewport.ActualWidth / 2));
            Viewport.ScrollToVerticalOffset(Math.Max(0, y - Viewport.ActualHeight / 2));
        }
    }

    private void Inspect()
    {
        if (input == null) return;
        int offset = 4 * (probeY * input.Width + probeX);
        string Code(byte[] p) => $"#{p[offset + 2]:X2}{p[offset + 1]:X2}{p[offset]:X2}";
        var rgb = input.Pixels;
        var code = Code(rgb);
        var y = LumaByte(rgb, offset);
        PixelCodes.Text = output == null ? code : $"{code} → {Code(output.Pixels)}";
        var value = output == null ? y : LumaByte(output.Pixels, offset);
        Reading.Text = $"({probeX}, {probeY}) · Y′ {y}" + (output == null ? "" : $" → {value}");
        Canvas.SetLeft(HistogramTick, 2 * (value >> 2));
    }

    private void DrawHistogram(int[] bins)
    {
        var bars = new StreamGeometry();
        int max = bins.Max();
        using (var ctx = bars.Open())
        {
            for (int i = 0; i < bins.Length; i++)
            {
                if (bins[i] == 0) continue;
                double y = 32 - 32 * Math.Log(1 + bins[i]) / Math.Log(1 + max);
                ctx.BeginFigure(new Point(i * 2, 32), true, true);
                ctx.LineTo(new Point(i * 2, y), false, false);
                ctx.LineTo(new Point(i * 2 + 1.8, y), false, false);
                ctx.LineTo(new Point(i * 2 + 1.8, 32), false, false);
            }
        }
        bars.Freeze();
        Histogram.Data = bars;
        int peak = Array.IndexOf(bins, max) * 4;
        string label = T("Luma van het resultaat", "Output luma");
        if (output == null) label = T("Luma van het bronbeeld", "Input luma");
        label += $" · Y′ 0–255 · log · " + T($"piek {peak}–{peak + 3}", $"peak {peak}–{peak + 3}");
        HistogramBox.ToolTip = label;
        AutomationProperties.SetName(HistogramBox, label);
    }
}
