using Microsoft.Win32;
using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Threading;
using static SlySdk.Native.ShaderCaptureFile;

namespace SlySdk.Native;

public partial class ShaderPointEditor
{
    private void DescribeSurfaceAction()
    {
        bool change = !creating && selected >= 0;
        PickSurfaceButton.Content = change ? T("Positie uit spelopname…", "Set position from capture…")
            : T("Uit spelopname…", "Pick from capture…");
        PickSurfaceButton.ToolTip = T(
            "Kies een lokaal .sfcapture-bestand van een F5-test met diepte. Een gewone PNG bevat geen diepte.",
            "Choose a local F5 .sfcapture file with depth. A regular PNG has no depth.");
        SurfaceHint.Visibility = Visibility.Collapsed;
    }

    private async void OpenPositionCapture(object sender, RoutedEventArgs e)
    {
        var file = new OpenFileDialog
        {
            Title = T("Kies een privéopname van F5 met diepte", "Choose a private F5 capture with depth"),
            Filter = T("Spelopname met diepte", "Game capture with depth") + " (*.sfcapture)|*.sfcapture",
            CheckFileExists = true, Multiselect = false, AddToRecent = false, RestoreDirectory = true
        };
        if (file.ShowDialog(this) != true) return;
        string path = file.FileName;
        try
        {
            Feedback.Text = T("Spelopname controleren…", "Checking the game capture…");
            EditorBody.IsEnabled = false;
            SurfaceView image;
            try { image = await Task.Run(() => SurfaceView.Open(path)); }
            finally { EditorBody.IsEnabled = true; }
            if (!IsVisible || accepted) return;
            ValidatePoint();
            PickPosition(image);
        }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException or
            InvalidOperationException or ArgumentException or FormatException or OverflowException or NotSupportedException)
        {
            Feedback.Foreground = (System.Windows.Media.Brush)FindResource("Warning");
            Feedback.Text = T("Kies een geldige lokale F5-opname met diepte en een spelwereld van 0 t/m 39. Gebruik ‘F5-opname bewaren…’ vóór de test.",
                "Choose a valid local F5 capture with depth in game world 0–39. Use ‘Save F5 capture…’ before the test.");
        }
    }

    internal bool PickPosition(SurfaceView image, Func<ShaderSurfacePicker, Task>? proof = null)
    {
        if (proof != null && !SmokeProbe) throw new InvalidOperationException();
        bool change = !creating && selected >= 0;
        string label = change ? T($"Wijzig positie van #{rows[selected].Id}", $"Move #{rows[selected].Id}")
            : T("Nieuw puntlicht", "New point light");
        var picker = new ShaderSurfacePicker(image, label, dutch) { Owner = this, FontSize = FontSize };
        ShaderSurfacePicker.Optics? initial = ShaderSurfacePicker.Optics.Default;
        if (creating || change)
        {
            initial = Number(Radius.Text, 5, out int radius) && Number(Red.Text, 6, out int red) &&
                Number(Green.Text, 7, out int green) && Number(Blue.Text, 8, out int blue) &&
                Number(Power.Text, 9, out int power) && red + green + blue > 0
                ? new(radius, red, green, blue, power) : null;
        }
        picker.ConfigureDiffuse(initial, GuestShaderPipeline.Values(pipeline)["power"], shaderStrength, dormant);
        Exception? problem = null;
        if (proof != null)
        {
            if (dutch) { picker.Width = picker.MinWidth; picker.Height = picker.MinHeight; }
            picker.Loaded += (_, _) => Dispatcher.InvokeAsync(async () =>
            {
                try { await proof(picker); }
                catch (Exception issue) { problem = issue; }
                finally { if (picker.IsVisible) picker.Close(); }
            }, DispatcherPriority.ApplicationIdle);
        }
        var result = picker.ShowDialog();
        if (problem != null) throw new InvalidOperationException("Surface selection failed.", problem);
        if (result != true || picker.Measured is not { } surface || picker.Chosen is not { } hit) return false;
        if (!creating && !change) Fill(true);
        loading = true;
        try
        {
            World.SelectedIndex = hit.World;
            XValue.Text = hit.X.ToString(CultureInfo.InvariantCulture);
            YValue.Text = hit.Y.ToString(CultureInfo.InvariantCulture);
            ZValue.Text = hit.Z.ToString(CultureInfo.InvariantCulture);
            if (picker.ChosenLight is { } settings)
            {
                Radius.Text = settings.Radius.ToString(CultureInfo.InvariantCulture);
                Red.Text = settings.Red.ToString(CultureInfo.InvariantCulture);
                Green.Text = settings.Green.ToString(CultureInfo.InvariantCulture);
                Blue.Text = settings.Blue.ToString(CultureInfo.InvariantCulture);
                Power.Text = settings.Power.ToString(CultureInfo.InvariantCulture);
            }
        }
        finally { loading = false; }
        SurfaceHint.Text = T($"Wereld {surface.World} · gemeten", $"World {surface.World} · measured") +
            $"\nX {surface.X}   Y {surface.Y}   Z {surface.Z} cm";
        SurfaceHint.Visibility = Visibility.Visible;
        ValidatePoint();
        ZValue.Focus();
        ZValue.SelectAll();
        ZValue.BringIntoView();
        return true;
    }
}
