using System.IO;
using System.Windows;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class ShaderSurfacePicker
{
    internal async Task<int> VerifyLampAsync()
    {
        static void Need(bool condition, string detail)
        {
            if (!condition) throw new InvalidDataException("Lamp preview · " + detail);
        }
        Need(ViewLight.IsEnabled && ViewLight.IsChecked != true && !ShowingLight &&
            ReferenceEquals(View.Source, source.Image), "source initial state");
        ViewLight.IsChecked = true;
        Lift.Text = "80";
        lightKnobs["red"].Value = 0;
        lightKnobs["green"].Value = 0;
        lightKnobs["blue"].Value = 0;
        Need(!ViewLight.IsEnabled && !SelectLamp.IsEnabled && SelectSurface.IsEnabled, "black light blocked");
        lightKnobs["blue"].Value = 90;
        ViewLight.IsChecked = false;
        await DiffusePending.WaitAsync(TimeSpan.FromSeconds(30));
        Need(ReferenceEquals(View.Source, source.Image) && !ShowingLight, "cancel restored source");
        ViewLight.IsChecked = true;
        lightKnobs["radius"].Value = 278;
        lightKnobs["red"].Value = 245;
        lightKnobs["green"].Value = 90;
        lightKnobs["blue"].Value = 52;
        lightKnobs["power"].Value = 75;
        Lift.Text = "50";
        await DiffusePending.WaitAsync(TimeSpan.FromSeconds(30));
        Need(ShowingLight && View.Source is BitmapSource && Proposal == new Optics(278, 245, 90, 52, 75),
            "latest settings displayed");
        var shown = (BitmapSource)View.Source;
        Need(shown.IsFrozen && shown.PixelWidth == source.Width && shown.PixelHeight == source.Height,
            "preview dimensions");
        var a = new byte[source.Width * source.Height * 4];
        var b = new byte[a.Length];
        source.Image.CopyPixels(a, source.Width * 4, 0);
        shown.CopyPixels(b, source.Width * 4, 0);
        int changed = 0;
        for (int i = 0; i < a.Length; i += 4)
        {
            if (a[i+3] != b[i+3]) throw new InvalidDataException("Unexpected change to capture alpha.");
            if (a[i] != b[i] || a[i+1] != b[i+1] || a[i+2] != b[i+2]) ++changed;
        }
        UpdateLayout();
        double controlsEnd = LightFields.TranslatePoint(new Point(0, LightFields.ActualHeight), Inspector).Y;
        Need(controlsEnd <= Inspector.ActualHeight + .5, "all sliders visible before scrolling");
        return changed;
    }
}
