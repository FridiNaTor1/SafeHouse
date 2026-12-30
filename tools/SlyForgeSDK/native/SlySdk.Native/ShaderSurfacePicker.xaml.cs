using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using static SlySdk.Native.ShaderCaptureFile;

namespace SlySdk.Native;

public partial class ShaderSurfacePicker : Window
{
    private readonly SurfaceView source;
    private readonly bool dutch;
    private int x, y;
    private bool sampled;
    private SurfacePosition? candidate;
    internal SurfacePosition? Measured { get; private set; }
    internal SurfacePosition? Chosen { get; private set; }
    internal (int X, int Y) CursorPixel => (x, y);

    internal ShaderSurfacePicker(SurfaceView image, string target, bool nl)
    {
        source = image;
        dutch = nl;
        x = image.Width / 2;
        y = image.Height / 2;
        InitializeComponent();
        Title = T("Positie uit spelopname", "Pick a position from a game capture") + " · Shader Studio";
        ViewTitle.Text = T($"Wereld {image.World} · opname vóór de HUD", $"World {image.World} · pre-HUD capture") +
            $" · {image.Backend} · {image.Width} × {image.Height} · #{image.Index}";
        Destination.Text = target;
        Instruction.Text = T(
            "Klik op een oppervlak of gebruik de pijltjes. Shift verplaatst tien pixels. Enter of spatie meet het voorste oppervlak.",
            "Click a surface or use the arrow keys. Shift moves ten pixels. Enter or Space measures the nearest surface.");
        SurfaceTitle.Text = T("Gemeten oppervlak · cm", "Measured surface · cm");
        LampTitle.Text = T("Lampvoorstel · cm", "Suggested lamp · cm");
        LiftTitle.Text = T("Extra hoogte · Z", "Extra height · Z");
        Lift.ToolTip = T("0–1200 cm boven het gemeten punt. Pas de coördinaten achteraf verder aan.",
            "0–1200 cm above the measured point. Fine-tune the coordinates afterwards.");
        MeasurePixel.Content = T("Meten", "Measure");
        SelectSurface.Content = T("Punt gebruiken", "Use surface");
        SelectLamp.Content = T("Lamp gebruiken", "Use lamp");
        Cancel.Content = T("Annuleren", "Cancel");
        AutomationProperties.SetName(PickFrame, ViewTitle.Text);
        AutomationProperties.SetHelpText(PickFrame, Instruction.Text);
        PickFrame.Cursor = Cursors.Cross;
        View.Source = source.Image;
        Lift.TextChanged += (_, _) => RenderSelection();
        Loaded += (_, _) => { Move(x, y); PickFrame.Focus(); };
    }

    private string T(string nl, string en) => dutch ? nl : en;

    private bool compact;
    private void FitTools(object sender, SizeChangedEventArgs e)
    {
        if (!e.HeightChanged || e.NewSize.Height <= 0) return;
        compact = e.NewSize.Height < (FontSize <= 14 ? 420 : 510);
        ZoomBox.Width = ZoomBox.Height = compact ? 56 : 90;
        Pixel.Text = compact ? $"Pixel {x} × {y}" : $"Pixel\n{x} × {y}";
        Pixel.Margin = new Thickness(0, 0, 0, compact ? 2 : 5);
        SurfaceTitle.Margin = compact ? new Thickness(0, 3, 0, 1) : new Thickness(0, 12, 0, 2);
        Suggestion.Margin = compact ? new Thickness(0, 3, 0, 0) : new Thickness(0, 12, 0, 0);
        OffsetRow.Margin = compact ? new Thickness(0, 1, 0, 2) : new Thickness(0, 5, 0, 6);
        StyleRow.Margin = compact ? new Thickness(0, 4, 0, 0) : new Thickness(0, 11, 0, 2);
        foreach (FrameworkElement row in LightFields.Children)
            row.Margin = compact ? new Thickness(0, .5, 0, .5) : new Thickness(0, 3, 0, 3);
        LightInfo.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        LightTitle.ToolTip = LightInfo.Text;
        AutomationProperties.SetHelpText(LightTitle, LightInfo.Text);
    }

    internal Rect ImageBounds
    {
        get
        {
            double scale = Math.Min(Stage.ActualWidth / source.Width, Stage.ActualHeight / source.Height);
            double width = source.Width * scale, height = source.Height * scale;
            return new Rect((Stage.ActualWidth - width) / 2, (Stage.ActualHeight - height) / 2, width, height);
        }
    }

    private void ResizeStage(object sender, SizeChangedEventArgs e)
    {
        if (Cross != null) DrawCrosshair();
    }

    private void DrawCrosshair()
    {
        Rect rect = ImageBounds;
        Canvas.SetLeft(Cross, rect.Left + (x + .5) * rect.Width / source.Width - Cross.Width / 2);
        Canvas.SetTop(Cross, rect.Top + (y + .5) * rect.Height / source.Height - Cross.Height / 2);
    }

    private void Move(int column, int row)
    {
        x = Math.Clamp(column, 0, source.Width - 1);
        y = Math.Clamp(row, 0, source.Height - 1);
        DrawCrosshair();
        UpdateMagnifier(source.Image);
        Pixel.Text = compact ? $"Pixel {x} × {y}" : $"Pixel\n{x} × {y}";
        AutomationProperties.SetName(PickFrame, ViewTitle.Text + $" · {x}, {y}");
        // Movement changes only the cursor. Discard any previous sample before
        // allowing a new one, even if the previous coordinates were valid.
        sampled = false;
        Measured = null;
        RenderSelection();
    }

    private void UpdateMagnifier(BitmapSource image)
    {
        int width = Math.Min(11, source.Width), height = Math.Min(11, source.Height);
        int sx = Math.Clamp(x - width / 2, 0, source.Width - width);
        int sy = Math.Clamp(y - height / 2, 0, source.Height - height);
        Magnifier.Source = new CroppedBitmap(image, new Int32Rect(sx, sy, width, height));
        MagnifiedPixel.Width = 88.0 / width;
        MagnifiedPixel.Height = 88.0 / height;
        Canvas.SetLeft(MagnifiedPixel, (x - sx) * MagnifiedPixel.Width);
        Canvas.SetTop(MagnifiedPixel, (y - sy) * MagnifiedPixel.Height);
    }

    private void PickKey(object sender, KeyEventArgs e)
    {
        if ((Keyboard.Modifiers & ~ModifierKeys.Shift) != 0) return;
        int n = Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? 10 : 1;
        switch (e.Key)
        {
            case Key.Left: Move(x - n, y); break;
            case Key.Right: Move(x + n, y); break;
            case Key.Up: Move(x, y - n); break;
            case Key.Down: Move(x, y + n); break;
            case Key.Home: Move(source.Width / 2, source.Height / 2); break;
            case Key.Enter:
            case Key.Space:
                if (!e.IsRepeat) Sample();
                break;
            default: return;
        }
        e.Handled = true;
    }

    private void PickClick(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton != MouseButton.Left) return;
        PickFrame.Focus();
        ClickAt(e.GetPosition(Stage));
        e.Handled = true;
    }

    internal void ClickAt(Point point)
    {
        Rect rect = ImageBounds;
        if (point.X < rect.Left || point.X >= rect.Right || point.Y < rect.Top || point.Y >= rect.Bottom ||
            !double.IsFinite(point.X) || !double.IsFinite(point.Y))
        {
            sampled = false;
            Measured = null;
            RenderSelection();
            return;
        }
        Move((int)((point.X - rect.Left) * source.Width / rect.Width),
            (int)((point.Y - rect.Top) * source.Height / rect.Height));
        Sample();
    }

    private void MeasureHere(object sender, RoutedEventArgs e) => Sample();

    private void Sample()
    {
        sampled = true;
        Measured = source.Measure(x, y);
        RenderSelection();
    }

    private static string Coordinates(SurfacePosition point) => $"X  {point.X}     Y  {point.Y}     Z  {point.Z}";

    private void RenderSelection()
    {
        candidate = null;
        SelectSurface.IsEnabled = Measured != null;
        Suggestion.IsEnabled = Measured != null;
        TargetRing.Stroke = (Brush)FindResource(!sampled ? "Text" : Measured == null ? "Warning" : "Good");
        if (Measured is { } hit)
        {
            SurfaceValues.Text = Coordinates(hit);
            if (int.TryParse(Lift.Text, NumberStyles.None, CultureInfo.InvariantCulture, out int cm) &&
                cm is >= 0 and <= 1200 && hit.Z + cm <= 1_000_000)
            {
                candidate = hit with { Z = hit.Z + cm };
                LampValues.Text = Coordinates(candidate);
            }
            else LampValues.Text = T("Kies 0–1200 cm binnen de wereldgrens.", "Choose 0–1200 cm within world limits.");
        }
        else
        {
            SurfaceValues.Text = sampled
                ? T("Geen bruikbare diepte. Kies een ander oppervlak.", "No usable depth. Choose another surface.")
                : T("Klik in het beeld of druk op Enter.", "Click the image or press Enter.");
            LampValues.Text = "—";
        }
        UpdateDiffuse();
    }

    private void UsePosition(object sender, RoutedEventArgs e)
    {
        if (sender == SelectLamp && !SelectLamp.IsEnabled) return;
        ChosenLight = sender == SelectLamp ? Proposal : null;
        Chosen = sender == SelectLamp ? candidate : Measured;
        if (Chosen != null) DialogResult = true;
    }
}
