using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class TextureAdjustmentWindow : Window
{
    // One immutable RGBA8 source. History stores six settings, never pixel buffers.
    private const int Red = 0, Green = 1, Blue = 2, Alpha = 3, Light = 4, Contrast = 5;
    private static readonly int[] Neutral = [0, 0, 0, 100, 0, 100];
    private readonly Stack<int[]> undo = new(), redo = new();
    private readonly TextBlock[] values = new TextBlock[6];
    private readonly Grid[] controlRows = new Grid[6];
    internal readonly Slider[] Controls = new Slider[6];
    private readonly Func<string, string, string> T;
    private readonly Func<string, string?> nameError;
    private readonly BitmapSource source, sample;
    private readonly byte[] previewPixels;
    private int[] settings = Neutral;
    private int[]? dragging;
    private bool syncing, saving;

    internal byte[]? Result { get; private set; }

    internal TextureAdjustmentWindow(Window owner, Func<string, string, string> translate, string label,
        string initialName, byte[] png, Func<string, string?> validate)
    {
        T = translate;
        nameError = validate;
        source = Decode(png);
        double scale = Math.Min(1, 512d / Math.Max(source.PixelWidth, source.PixelHeight));
        sample = scale == 1 ? source : new TransformedBitmap(source, new ScaleTransform(
            Math.Max(1d / source.PixelWidth, scale), Math.Max(1d / source.PixelHeight, scale)));
        previewPixels = Pixels(sample);
        InitializeComponent();
        Owner = owner;
        FontSize = owner.FontSize;
        Width = Math.Min(Width, SystemParameters.WorkArea.Width - 16);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height - 16);
        Title = T("Kleuren en alfa", "Colors and alpha");
        AssetName.Text = label;
        AssetName.ToolTip = label;
        Properties.Text = $"{source.PixelWidth} × {source.PixelHeight}  ·  PNG  ·  RGBA 8-bit";
        Channel.ItemsSource = new[] { "RGBA", T("Rood", "Red"), T("Groen", "Green"), T("Blauw", "Blue"), T("Alfa", "Alpha") };
        Channel.SelectedIndex = 0;
        Channel.SelectionChanged += (_, _) => RenderPreview();
        Original.Content = T("Toon origineel", "Show original");
        Original.Checked += (_, _) => RenderPreview();
        Original.Unchecked += (_, _) => RenderPreview();
        AutomationProperties.SetName(Channel, T("Voorbeeldkanaal", "Preview channel"));
        AutomationProperties.SetName(Picture, T("Textuurvoorbeeld", "Texture preview"));
        AutomationProperties.SetName(NewName, T("Naam van nieuwe PNG", "New PNG name"));
        Undo.ToolTip = T("Ongedaan maken", "Undo") + " (Ctrl+Z)";
        Redo.ToolTip = T("Opnieuw", "Redo") + " (Ctrl+Y)";
        AutomationProperties.SetName(Undo, (string)Undo.ToolTip);
        AutomationProperties.SetName(Redo, (string)Redo.ToolTip);
        Reset.Content = T("Alles herstellen", "Reset all");
        Cancel.Content = T("Annuleren", "Cancel");
        SaveCopy.Content = T("Kopie opslaan", "Save copy");
        AddSlider(Light, T("Helderheid", "Brightness"), -100, 100);
        AddSlider(Contrast, "Contrast", 0, 200);
        Rows.Children.Add(new Border { Background = (Brush)FindResource("Line"), Height = 1, Margin = new Thickness(0,6,0,5) });
        AddSlider(Red, T("Rood", "Red"), -255, 255, "#FF909D");
        AddSlider(Green, T("Groen", "Green"), -255, 255, "#85DDA1");
        AddSlider(Blue, T("Blauw", "Blue"), -255, 255, "#8ABEFF");
        AddSlider(Alpha, T("Dekking", "Opacity"), 0, 100);
        Grid.SetIsSharedSizeScope(Rows, true);
        SettingsPane.SizeChanged += (_, e) => ArrangeRows(e.NewSize.Height < 325);
        NewName.Text = initialName;
        NewName.TextChanged += (_, _) => UpdateActions();
        Present();
    }

    private BitmapSource Decode(byte[] png)
    {
        var error = T("Kies een PNG van maximaal 32 MB en 16 megapixels.", "Choose a PNG up to 32 MB and 16 megapixels.");
        if (png.Length > 32 * 1024 * 1024) throw new InvalidDataException(error);
        using var buffer = new MemoryStream(png, false);
        var decoder = new PngBitmapDecoder(buffer, BitmapCreateOptions.PreservePixelFormat | BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.None);
        var frame = decoder.Frames[0];
        if ((long)frame.PixelWidth * frame.PixelHeight > 16_777_216) throw new InvalidDataException(error);
        var converted = new FormatConvertedBitmap(frame, PixelFormats.Bgra32, null, 0);
        var bitmap = new CachedBitmap(converted, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        bitmap.Freeze();
        return bitmap;
    }

    private void AddSlider(int index, string caption, int min, int max, string? color = null)
    {
        var row = controlRows[index] = new Grid();
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto, SharedSizeGroup = "Names" });
        row.ColumnDefinitions.Add(new ColumnDefinition());
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(46) });
        row.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        row.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        var label = new TextBlock { Text = caption, Margin = new Thickness(0,0,6,0), VerticalAlignment = VerticalAlignment.Center };
        if (color != null) label.Foreground = new SolidColorBrush((Color)ColorConverter.ConvertFromString(color));
        var readout = values[index] = new TextBlock { HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(readout, 2);
        row.Children.Add(label);
        row.Children.Add(readout);
        var slider = Controls[index] = new Slider { Minimum = min, Maximum = max, TickFrequency = 1,
            IsSnapToTickEnabled = true, SmallChange = 1, LargeChange = 10, Height = 23, Value = Neutral[index] };
        AutomationProperties.SetName(slider, caption);
        slider.AddHandler(Thumb.DragStartedEvent, new DragStartedEventHandler((_, _) => dragging = settings));
        slider.AddHandler(Thumb.DragCompletedEvent, new DragCompletedEventHandler((_, e) =>
        {
            if (dragging is not { } before) return;
            dragging = null;
            if (e.Canceled) settings = before;
            else if (!before.SequenceEqual(settings)) { undo.Push(before); redo.Clear(); }
            Present();
        }));
        slider.ValueChanged += (_, _) =>
        {
            if (syncing) return;
            var next = Controls.Select(c => (int)c.Value).ToArray();
            if (next.SequenceEqual(settings)) return;
            if (dragging == null) { undo.Push(settings); redo.Clear(); }
            settings = next;
            Present();
        };
        row.Children.Add(slider);
        Rows.Children.Add(row);
    }

    private void ArrangeRows(bool compact)
    {
        for (int i = 0; i < Controls.Length; i++)
        {
            controlRows[i].Margin = new Thickness(1,compact ? 2 : 6,1,1);
            Grid.SetRow(Controls[i], compact ? 0 : 1);
            Grid.SetColumn(Controls[i], compact ? 1 : 0);
            Grid.SetColumnSpan(Controls[i], compact ? 1 : 3);
        }
    }

    private void Present()
    {
        syncing = true;
        for (int i = 0; i < Controls.Length; i++)
        {
            Controls[i].Value = settings[i];
            values[i].Text = i is Alpha or Contrast ? $"{settings[i]}%" : settings[i].ToString("+0;-0;0");
        }
        syncing = false;
        Original.IsChecked = false;
        RenderPreview();
        UpdateActions();
    }

    private void UpdateActions()
    {
        bool changed = !settings.SequenceEqual(Neutral);
        var error = nameError(NewName.Text);
        Undo.IsEnabled = undo.Count > 0;
        Redo.IsEnabled = redo.Count > 0;
        Reset.IsEnabled = changed;
        SaveCopy.IsEnabled = changed && error == null && !saving;
        Hint.Foreground = (Brush)FindResource(error != null ? "Warning" : "Muted");
        Hint.Text = error ?? T("Nieuwe PNG in Mod. Je origineel en koppelingen blijven behouden.",
            "New PNG in Mod. The original and its assignments stay unchanged.");
    }

    private void HistoryClick(object sender, RoutedEventArgs e) => MoveHistory(sender == Redo);

    private void MoveHistory(bool forward)
    {
        if (dragging != null || saving || !(forward ? redo : undo).TryPop(out var previous)) return;
        (forward ? undo : redo).Push(settings);
        settings = previous;
        Present();
    }

    private void ResetClick(object sender, RoutedEventArgs e)
    {
        undo.Push(settings);
        redo.Clear();
        settings = Neutral;
        Present();
    }

    private void KeyPressed(object sender, KeyEventArgs e)
    {
        if (NewName.IsKeyboardFocusWithin || Keyboard.Modifiers != ModifierKeys.Control || e.Key is not (Key.Z or Key.Y)) return;
        MoveHistory(e.Key == Key.Y);
        e.Handled = true;
    }

    private static byte[] Pixels(BitmapSource image)
    {
        var data = new byte[checked(4 * image.PixelWidth * image.PixelHeight)];
        image.CopyPixels(data, 4 * image.PixelWidth, 0);
        return data;
    }

    private static void Adjust(byte[] pixels, int[] state, int channel)
    {
        Span<byte> lut = stackalloc byte[4 * 256];
        for (int i = 0; i < 256; i++)
        {
            double value = (i - 127.5) * state[Contrast] / 100 + 127.5 + state[Light];
            for (int c = 0; c < 3; c++)
                lut[c * 256 + i] = (byte)Math.Clamp(Math.Round(value + state[Blue - c]), 0, 255);
            lut[768 + i] = (byte)((i * state[Alpha] + 50) / 100);
        }
        var component = channel switch { 1 => 2, 2 => 1, 3 => 0, _ => 3 };
        for (int i = 0; i < pixels.Length; i += 4)
        {
            if (channel != 0)
            {
                pixels[i] = pixels[i + 1] = pixels[i + 2] = lut[component * 256 + pixels[i + component]];
                pixels[i + 3] = 255;
                continue;
            }
            pixels[i] = lut[pixels[i]];
            pixels[i + 1] = lut[256 + pixels[i + 1]];
            pixels[i + 2] = lut[512 + pixels[i + 2]];
            pixels[i + 3] = lut[768 + pixels[i + 3]];
        }
    }

    private void RenderPreview()
    {
        var pixels = (byte[])previewPixels.Clone();
        Adjust(pixels, Original.IsChecked == true ? Neutral : settings, Channel.SelectedIndex);
        Picture.Source = BitmapSource.Create(sample.PixelWidth, sample.PixelHeight, 96, 96,
            PixelFormats.Bgra32, null, pixels, sample.PixelWidth * 4);
    }

    private static byte[] Encode(BitmapSource image, int[] edits)
    {
        var pixels = Pixels(image);
        Adjust(pixels, edits, 0);
        var bitmap = BitmapSource.Create(image.PixelWidth, image.PixelHeight, image.DpiX, image.DpiY,
            PixelFormats.Bgra32, null, pixels, image.PixelWidth * 4);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var stream = new MemoryStream();
        encoder.Save(stream);
        return stream.ToArray();
    }

    private async void SaveClick(object sender, RoutedEventArgs e)
    {
        if (!SaveCopy.IsEnabled || saving) return;
        saving = true;
        IsEnabled = false;
        Hint.Text = T("PNG opslaan…", "Saving PNG…");
        try
        {
            var bytes = await Task.Run(() => Encode(source, settings));
            if (!IsLoaded) return;
            if (bytes.Length > 32 * 1024 * 1024)
                throw new InvalidDataException(T("De nieuwe PNG is groter dan 32 MB.", "The new PNG exceeds 32 MB."));
            Result = bytes;
            DialogResult = true;
        }
        catch (Exception issue)
        {
            if (!IsLoaded) return;
            saving = false;
            IsEnabled = true;
            Hint.Text = issue.Message;
            Hint.Foreground = (Brush)FindResource("Failure");
        }
    }
}
