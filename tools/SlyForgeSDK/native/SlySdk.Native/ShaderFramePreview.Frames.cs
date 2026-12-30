using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
using Installation = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    private enum Origin { Quay, Picture, Screenshot, World }
    private sealed record LevelKey(string Manifest, string Region, World World)
    {
        internal string Edition => Region == "Europe" ? "PAL" : "USA";
    }

    private sealed record Frame(Origin Origin, BitmapSource Image, byte[] Pixels, LevelKey? Level)
    {
        internal int Width => Image.PixelWidth;
        internal int Height => Image.PixelHeight;
    }

    private CancellationTokenSource? capture;
    private int[] inputHistogram = [];
    // Per-window only. Never persist a private frame, its path or its pixels in project state.
    private readonly List<Frame> recentFrames = [];
    private LevelKey? target;
    private bool opening, saving, restored, followLevel;
    internal bool IsCapturing => capture != null;
    internal Func<(SafeHouseInstallations.Installation? Game, SafeHouseInstallations.World? World, bool Busy)>?
        GameSource { get; set; }

    private static BitmapSource Bitmap(int width, int height, byte[] pixels)
    {
        var bitmap = BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, pixels, width * 4);
        bitmap.Freeze();
        return bitmap;
    }

    private static Frame ReadPixels(BitmapSource image, Origin origin, LevelKey? level = null)
    {
        int w = image.PixelWidth, h = image.PixelHeight;
        if (w is <= 0 or > 8192 || h is <= 0 or > 8192 || (long)w * h > 9_000_000)
            throw new InvalidDataException();
        byte[] pixels = new byte[w * h * 4];
        if (image.Format != PixelFormats.Bgra32)
            image = new FormatConvertedBitmap(image, PixelFormats.Bgra32, null, 0);
        image.CopyPixels(pixels, w * 4, 0);
        // Detach the decoder, file handle, colour profile and any camera metadata.
        return new Frame(origin, Bitmap(w, h, pixels), pixels, level);
    }

    private static Frame Decode(Stream stream, Origin origin)
    {
        if (!stream.CanSeek || stream.Length is < 8 or > 32 * 1024 * 1024) throw new InvalidDataException();
        Span<byte> signature = stackalloc byte[8];
        stream.ReadExactly(signature);
        stream.Position = 0;
        const BitmapCreateOptions options = BitmapCreateOptions.PreservePixelFormat | BitmapCreateOptions.IgnoreColorProfile;
        // Don't probe arbitrary registered codecs, and inspect dimensions before copying pixels.
        BitmapDecoder decoder;
        if (signature.SequenceEqual(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }))
            decoder = new PngBitmapDecoder(stream, options, BitmapCacheOption.None);
        else if (signature[0] == 255 && signature[1] == 216 && signature[2] == 255)
            decoder = new JpegBitmapDecoder(stream, options, BitmapCacheOption.None);
        else throw new InvalidDataException();
        return ReadPixels(decoder.Frames[0], origin);
    }

    private static Frame FromFile(string absolutePath, bool gameCapture)
    {
        if (!Path.IsPathFullyQualified(absolutePath) || absolutePath.StartsWith(@"\\", StringComparison.Ordinal)
            || absolutePath.StartsWith("//", StringComparison.Ordinal)) throw new InvalidDataException();
        using var stream = File.OpenRead(absolutePath);
        return Decode(stream, gameCapture ? Origin.Screenshot : Origin.Picture);
    }

    private void QuayClick(object sender, RoutedEventArgs e) => UseQuay();

    private void UseQuay(bool keepFollowing = false)
    {
        try
        {
            using var stream = Application.GetResourceStream(new Uri("Assets/Studio/quay.png", UriKind.Relative)).Stream;
            AcceptFrame(Decode(stream, Origin.Quay));
            followLevel = keepFollowing;
        }
        catch (Exception)
        {
            Message(T("De kade is niet beschikbaar. Kies een eigen afbeelding.",
                "The quay is unavailable. Choose a local image."));
        }
    }

    private void AcceptFrame(Frame frame, bool fromMemory = false)
    {
        if (frame.Level != null)
        {
            recentFrames.RemoveAll(f => f.Level == frame.Level);
            recentFrames.Insert(0, frame);
            if (recentFrames.Count > 3) recentFrames.RemoveAt(3);
        }
        restored = fromMemory;
        followLevel = frame.Level != null;
        input = frame;
        output = null;
        IsCurrent = false;
        probeX = frame.Width / 2;
        probeY = frame.Height / 2;
        Probe.Visibility = Visibility.Collapsed;
        Before.Source = frame.Image;
        ActualSize.IsChecked = false;
        UpdateCaptureAction();
        Message("");
        SourceDescription();
        LayoutPicture();
        Cut();
        Inspect();
        inputHistogram = CountLuma(frame.Pixels);
        DrawHistogram(inputHistogram);
        Schedule();
    }

    private void SourceDescription()
    {
        if (input == null) return;
        var origin = input.Origin switch
        {
            Origin.Quay => T("Kade · synthetisch", "Quay · synthetic"),
            Origin.Picture => T("Lokale afbeelding", "Local image"),
            Origin.Screenshot => T("Lokaal spelbeeld", "Local game image"),
            _ => $"{LevelCaption(input.Level!)} · OpenGL · " +
                (restored ? T("uit sessie", "from session") : T("spelopname", "game capture"))
        };
        SourceLabel.Text = $"{origin} · {input.Width} × {input.Height}";
        SourceLabel.ToolTip = input.Level == null ? null : T(
            "Origineel level in SafeHouse · beeld 120 · tijdelijk profiel zonder mods. Deze opname blijft in het geheugen.",
            "Original SafeHouse level · frame 120 · temporary profile without mods. This capture stays in memory.");
    }

    private string LevelCaption(LevelKey key) => $"{LevelName(key.World.Code)} · {key.World.Code} · {key.Edition}";

    private string LevelName(string code)
    {
        var parts = code.Split('_', 2);
        var area = parts[0] switch
        {
            "v" => T("Venetië", "Venice"), "o" => T("De Outback", "Outback"), "h" => T("Nederland", "Holland"),
            "c" => "China", "p" => T("Piratenhaven", "Pirate Harbour"), "m" => T("Kaine-eiland", "Kaine Island"),
            _ => ""
        };
        if (code == "p_at_sea") return T("Open zee", "Open sea");
        if (code == "i_trainer") return T("Trainingsruimte", "Training room");
        if (code == "v_canal") return T("Venetië · Kanaal", "Venice · Canal");
        if (area.Length > 0 && parts.Length == 2 && parts[1] == "ext") return area;
        var title = CultureInfo.InvariantCulture.TextInfo.ToTitleCase(parts[^1].Replace('_',' '));
        return area.Length == 0 ? title : $"{area} · {title}";
    }

    private static LevelKey? TargetFor(Installation? game, World? chosen)
    {
        if (game == null) return null;
        var world = chosen == null
            ? game.Worlds.FirstOrDefault(w => w.Code == "v_ext")
            : game.Worlds.FirstOrDefault(w => w == chosen && OriginalLevelPicker.Playable(w));
        if (world == null || world.Code.Length > 48 || !world.Code.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-'))
            return null;
        return new LevelKey(game.ManifestPath, game.Region, world);
    }

    // Selection and visibility events never launch a renderer. A user-selected local
    // image remains pinned, while a game source follows only this installation and level.
    internal void RefreshGameSource()
    {
        var selected = GameSource?.Invoke() ?? default;
        var next = TargetFor(selected.Game, selected.World);
        if (next != target)
        {
            capture?.Cancel();
            target = next;
            if (followLevel)
            {
                if (CachedFrame() is { } cached) AcceptFrame(cached, true);
                else if (input?.Level != null) UseQuay(true);
            }
        }
        UpdateCaptureAction();
    }

    private Frame? CachedFrame() => target == null ? null : recentFrames.FirstOrDefault(f => f.Level == target);

    private void ForgetFrames(object sender, RoutedEventArgs e)
    {
        if (IsCapturing || opening || saving) return;
        recentFrames.Clear();
        followLevel = false;
        if (input?.Level != null) UseQuay();
        UpdateCaptureAction();
        Message(T("De spelopnamen zijn uit deze sessie verwijderd.", "Game captures cleared from this session."));
    }

    private void Message(string text)
    {
        Notice.Text = text;
        Notice.Visibility = text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    private void ReadFailed() => Message(T(
        "Kies een lokale PNG of JPEG van maximaal 32 MiB en 9 megapixels, met zijden tot 8192 px.",
        "Choose a local PNG or JPEG up to 32 MiB and 9 megapixels, with sides up to 8192 px."));

    internal bool LoadFrame(string absolutePath, bool gameCapture = true)
    {
        if (IsCapturing || opening) return false;
        try { AcceptFrame(FromFile(absolutePath, gameCapture)); return true; }
        catch (Exception) { ReadFailed(); return false; }
    }

    private async void OpenImage(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFileDialog
        {
            Title = T("Kies een lokaal referentiebeeld", "Choose a local reference image"),
            Filter = "PNG, JPEG|*.png;*.jpg;*.jpeg",
            AddToRecent = false
        };
        if (picker.ShowDialog(Window.GetWindow(this)) != true) return;
        opening = true;
        UpdateCaptureAction();
        try
        {
            string path = picker.FileName;
            var frame = await Task.Run(() => FromFile(path, false));
            if (IsVisible && IsLoaded) AcceptFrame(frame);
        }
        catch (Exception) { ReadFailed(); }
        finally { opening = false; UpdateCaptureAction(); }
    }

    private bool IsGameImage => input?.Origin is Origin.World or Origin.Screenshot;

    private BitmapSource? ExportImage(bool after)
    {
        if (saving || opening || IsCapturing || input == null) return null;
        if (!after) return input.Image;
        if (!IsCurrent || SelectedBuffer() is { Buffer: not "final" }) return null;
        return output?.Image;
    }

    private void UpdateExports()
    {
        ExportFrame.IsEnabled = ExportImage(false) != null;
        ExportResult.IsEnabled = ExportImage(true) != null;
        ExportFrame.Content = IsGameImage
            ? T("Spelopname opslaan…", "Save game frame…") : T("Bron opslaan…", "Save input…");
        ExportFrame.ToolTip = IsGameImage
            ? T("Voor · kies een PNG-bestand. Kies daarna ‘Gebruik spelopname’ in de webeditor.",
                "Before · save a PNG, then choose ‘Use game capture’ in the web editor.")
            : T("Voor · volledige bronafbeelding als PNG.", "Before · the entire input image as PNG.");
    }

    private static byte[] EncodePng(BitmapSource image)
    {
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(image));
        using var buffer = new MemoryStream();
        encoder.Save(buffer);
        return buffer.ToArray();
    }

    private async void SaveFrame(object sender, RoutedEventArgs e)
    {
        bool after = sender == ExportResult;
        var image = ExportImage(after);
        if (image == null || input == null) return;
        bool forWeb = !after && IsGameImage;
        string prefix = input.Level is { } level ? $"SafeHouse-{level.Edition}-{level.World.Code}" : "Studio";
        var picker = new SaveFileDialog
        {
            Title = after ? T("Na · volledig kleurresultaat opslaan", "After · save full colour result")
                : forWeb ? T("Voor · spelopname voor de webeditor", "Before · game frame for the web editor")
                : T("Voor · bronbeeld opslaan", "Before · save input frame"),
            Filter = "PNG|*.png", FileName = prefix + (after ? "-after.png" : "-before.png"),
            DefaultExt = ".png", AddExtension = true, AddToRecent = false, OverwritePrompt = true, CreateTestFile = false
        };
        if (picker.ShowDialog(Window.GetWindow(this)) != true) return;
        string path = picker.FileName;
        if (!Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
            path.StartsWith("//", StringComparison.Ordinal) ||
            !Path.GetExtension(path).Equals(".png", StringComparison.OrdinalIgnoreCase))
        {
            Message(T("Kies een lokaal PNG-bestand.", "Choose a local PNG file."));
            return;
        }
        saving = true;
        UpdateCaptureAction();
        try
        {
            var hint = T("Kies een nieuw .png-bestand.", "Choose a new .png file.");
            await Task.Run(() => AssetFileExport.Write(path, ".png", stream => stream.Write(EncodePng(image)), hint));
            Message(forWeb ? T("PNG opgeslagen. Kies ‘Gebruik spelopname’ in de webeditor.",
                "PNG saved. Choose ‘Use game capture’ in the web editor.") : T("PNG opgeslagen.", "PNG saved."));
        }
        catch (Exception) { Message(T("Opslaan mislukt.", "Could not save this image.")); }
        finally { saving = false; UpdateCaptureAction(); }
    }

    private void UpdateCaptureAction()
    {
        LocalImage.IsEnabled = Quay.IsEnabled = ClearFrames.IsEnabled = !IsCapturing && !opening && !saving;
        ClearFrames.Visibility = recentFrames.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
        UpdateExports();
        GameFrame.IsEnabled = !opening && !saving && capture?.IsCancellationRequested != true;
        GameFrame.Visibility = target != null || IsCapturing ? Visibility.Visible : Visibility.Collapsed;
        if (IsCapturing)
        {
            GameAction.Text = T("Annuleer", "Cancel");
            GameFrame.ToolTip = T("Stop de opname", "Cancel capture");
        }
        else if (target != null)
        {
            string level = LevelName(target.World.Code);
            bool reuse = input?.Level != target && CachedFrame() != null;
            GameAction.Text = reuse ? T($"Herstel · {level}", $"Restore · {level}")
                : input?.Level == target ? T($"Opnieuw · {level}", $"Recapture · {level}")
                : T($"Spelbeeld · {level}", $"Capture · {level}");
            GameFrame.ToolTip = LevelCaption(target) + "\n" + (reuse
                ? T("Toon de vorige opname uit deze sessie. De speler blijft gesloten.",
                    "Show the last capture in this session without starting the player.")
                : T("Start SafeHouse voor één beeld in OpenGL. Tijdelijk profiel zonder mods, beeld 120.",
                    "Start SafeHouse to capture one OpenGL frame. Temporary profile without mods, frame 120."));
        }
        AutomationProperties.SetName(GameFrame, GameAction.Text);
    }

    private async void CaptureWorld(object sender, RoutedEventArgs e)
    {
        if (capture != null)
        {
            capture.Cancel();
            UpdateCaptureAction();
            return;
        }
        var selected = GameSource?.Invoke() ?? default;
        if (selected.Game is not { } game || TargetFor(game, selected.World) is not { } level)
        {
            RefreshGameSource();
            Message(T("Kies een speelbaar level in je PAL- of USA-installatie.",
                "Choose a playable level in your PAL or USA installation."));
            return;
        }
        if (level != target)
        {
            RefreshGameSource();
            Message(T("De levelkeuze is gewijzigd. Controleer de naam en klik opnieuw.",
                "Level selection changed. Check its name and click again."));
            return;
        }
        if (input?.Level != level && CachedFrame() is { } cached)
        {
            AcceptFrame(cached, true);
            return;
        }
        if (selected.Busy)
        {
            Message(T("Stop eerst de lopende speltest.", "Stop the current playtest first."));
            return;
        }
        var world = level.World;
        var runtime = File.Exists(SafeHouseInstallations.BundledRuntimePath)
            ? SafeHouseInstallations.BundledRuntimePath : SafeHouseInstallations.GuestRuntimePath;
        if (!File.Exists(runtime))
        {
            Message(T("Kies een speelbaar level en gebruik de volledige Studio-kit.",
                "Choose a playable level and use the full Studio kit."));
            return;
        }

        // Use the trusted player only. No project, package, edited world or approved user profile is supplied.
        var trusted = game with { RuntimePath = runtime, RuntimeDependencyDirectories = null };
        using var request = new CancellationTokenSource();
        capture = request;
        UpdateCaptureAction();
        string source = LevelCaption(level);
        Message(T($"Opname van {source}…", $"Capturing {source}…"));
        try
        {
            string kind = runtime == SafeHouseInstallations.BundledRuntimePath ? "WorldEditor" : "GuestRuntime";
            await Task.Run(() => SafeHousePlaytest.RequireBundledRuntime(runtime, kind), request.Token);
            request.Token.ThrowIfCancellationRequested();
            var bitmap = await SafeHouseWorldPreview.Render(trusted, world, request.Token);
            if (!request.IsCancellationRequested && IsLoaded && IsVisible)
            {
                RefreshGameSource();
                if (!request.IsCancellationRequested && target == level)
                    AcceptFrame(ReadPixels(bitmap, Origin.World, level));
            }
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { }
        catch (Exception)
        {
            Message(T("Opname mislukt. Controleer het level of kies een lokale afbeelding.",
                "Capture failed. Check the level or choose a local image."));
        }
        finally
        {
            if (request.IsCancellationRequested) Message("");
            capture = null;
            UpdateCaptureAction();
        }
    }
}
