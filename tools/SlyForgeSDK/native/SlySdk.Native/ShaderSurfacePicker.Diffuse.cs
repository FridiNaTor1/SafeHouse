using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using static SlySdk.Native.ShaderCaptureFile;

namespace SlySdk.Native;

public partial class ShaderSurfacePicker
{
    internal sealed record Optics(int Radius, int Red, int Green, int Blue, int Power)
    {
        internal static Optics Default { get; } = new(225, 255, 140, 75, 60);
        internal bool HasColour => Red + Green + Blue > 0;
    }

    private readonly Dictionary<string,Slider> lightKnobs = new();
    private double diffuseGain;
    private double? sceneStrength;
    private bool lightInactive;
    private CancellationTokenSource? rendering;
    private bool closed;
    internal Optics? ChosenLight { get; private set; }
    internal Task DiffusePending { get; private set; } = Task.CompletedTask;
    internal bool ShowingLight { get; private set; }

    private Optics Proposal => new((int)lightKnobs["radius"].Value, (int)lightKnobs["red"].Value,
        (int)lightKnobs["green"].Value, (int)lightKnobs["blue"].Value, (int)lightKnobs["power"].Value);

    internal void ConfigureDiffuse(Optics? initial, double gain, double? strength, bool dormant)
    {
        diffuseGain = gain;
        sceneStrength = strength;
        lightInactive = dormant;
        var style = initial ?? Optics.Default;
        ViewLight.Content = T("Toon lamp", "Preview lamp");
        LightStatusSpace.Text = T("Eén diffuse lamp · geen schaduwen · F5 voor alle stappen",
            "One diffuse lamp · no shadows · F5 for all passes");
        ViewLight.ToolTip = T("Vergelijk de bron met dit lampvoorstel. Alleen het diffuse licht op het opgenomen oppervlak.",
            "Compare the source with this lamp proposal. Only diffuse lighting on the captured surface.");
        SelectLamp.ToolTip = T("Neem de voorgestelde positie, straal, kleur en het vermogen over.",
            "Use the proposed position, radius, colour and power.");
        SelectSurface.ToolTip = T("Neem alleen de gemeten positie en wereld over.", "Use only the measured position and world.");
        LightTitle.Text = T("Lichtinstellingen", "Light settings");
        AddLightSlider("radius", T("Straal", "Radius"), 5, style.Radius, " cm");
        AddLightSlider("power", T("Sterkte", "Power"), 9, style.Power, "%");
        AddLightSlider("red", T("Rood", "Red"), 6, style.Red, "");
        AddLightSlider("green", T("Groen", "Green"), 7, style.Green, "");
        AddLightSlider("blue", T("Blauw", "Blue"), 8, style.Blue, "");
        LightInfo.Text = (initial == null ? T("Ongeldige invoer. Dit voorstel begint met de standaardwaarden. ",
            "Invalid input. This proposal starts at the defaults. ") : "") +
            T("Punt gebruiken neemt alleen de positie over. Lamp gebruiken neemt ook deze instellingen mee. Test de hele keten met F5.",
              "Use surface only copies the position. Use lamp also keeps these settings. Test the full pipeline with F5.") +
              "\n" + ShaderLampShadows.CaptureNote(dutch);
        ViewLight.Checked += (_, _) => UpdateDiffuse();
        ViewLight.Unchecked += (_, _) => UpdateDiffuse();
        Closed += (_, _) =>
        {
            closed = true;
            rendering?.Cancel();
        };
    }

    private void AddLightSlider(string id, string label, int column, int value, string suffix)
    {
        var limits = GuestShaderPipeline.PointBounds(column);
        var row = new DockPanel { Margin = new Thickness(0, 3, 0, 3) };
        var caption = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, MinWidth = 62, VerticalAlignment = VerticalAlignment.Center };
        var readout = new TextBlock
        {
            MinWidth = 68, TextAlignment = TextAlignment.Right, VerticalAlignment = VerticalAlignment.Center,
            Text = value.ToString(CultureInfo.InvariantCulture) + suffix
        };
        var slider = new Slider
        {
            Minimum = limits.Min, Maximum = limits.Max, Value = value,
            TickFrequency = 1, IsSnapToTickEnabled = true, SmallChange = 1, LargeChange = 10,
            IsMoveToPointEnabled = true, VerticalAlignment = VerticalAlignment.Center
        };
        AutomationProperties.SetLabeledBy(slider, caption);
        AutomationProperties.SetName(slider, (label + " " + suffix).TrimEnd());
        DockPanel.SetDock(readout, Dock.Right);
        row.Children.Add(caption);
        row.Children.Add(readout);
        row.Children.Add(slider);
        LightFields.Children.Add(row);
        lightKnobs.Add(id, slider);
        slider.ValueChanged += (_, _) =>
        {
            readout.Text = ((int)slider.Value).ToString(CultureInfo.InvariantCulture) + suffix;
            UpdateDiffuse();
        };
    }

    private void SetLampImage(BitmapSource image, bool preview)
    {
        ShowingLight = preview;
        if (ReferenceEquals(View.Source, image)) return;
        View.Source = image;
        UpdateMagnifier(image);
    }

    private void UpdateDiffuse()
    {
        if (closed || lightKnobs.Count != 5) return;
        rendering?.Cancel();
        rendering = null;
        var style = Proposal;
        Swatch.Background = new SolidColorBrush(Color.FromRgb((byte)style.Red, (byte)style.Green, (byte)style.Blue));
        Swatch.ToolTip = $"sRGB · #{style.Red:X2}{style.Green:X2}{style.Blue:X2}";
        SelectLamp.IsEnabled = candidate != null && style.HasColour;
        ViewLight.IsEnabled = SelectLamp.IsEnabled && !lightInactive && diffuseGain > 0 && sceneStrength is > 0;
        string? reason = !style.HasColour ? T("Kies een kleur boven zwart.", "Choose a non-black colour.")
            : lightInactive ? T("Lokale lichten zijn uitgeschakeld.", "Local lights are inactive.")
            : sceneStrength == null ? T("Controleer de shaderintensiteit.", "Check shader intensity.")
            : diffuseGain <= 0 || sceneStrength == 0 ? T("Lichtsterkte of intensiteit staat op nul.", "Light gain or intensity is zero.")
            : null;
        if (!ViewLight.IsEnabled || ViewLight.IsChecked != true || candidate == null)
        {
            SetLampImage(source.Image, false);
            LightStatus.Text = reason ?? T("Bronbeeld · lampschaduw onbekend", "Source · lamp shadows unknown");
            return;
        }
        var pending = rendering = new CancellationTokenSource();
        LightStatus.Text = T("Licht berekenen…", "Calculating light…");
        DiffusePending = DrawLamp(DiffusePending, pending, candidate, style);
    }

    private async Task DrawLamp(Task previous, CancellationTokenSource work, SurfacePosition hit, Optics style)
    {
        // Coalesce edits. Only one full-resolution pass for this window can
        // run at a time. Never feed an earlier result back into the shader.
        var token = work.Token;
        try
        {
            await previous;
            await Task.Delay(50, token);
            double strength = sceneStrength!.Value;
            var image = await Task.Run(() => source.RenderDiffuse(hit, style.Radius, style.Red, style.Green,
                style.Blue, style.Power, token, diffuseGain, strength), token);
            if (closed || work != rendering || token.IsCancellationRequested) return;
            SetLampImage(image, true);
            LightStatus.Text = LightStatusSpace.Text;
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) when (issue is InvalidDataException or InvalidOperationException or
            ArgumentException or OverflowException or NotSupportedException or OutOfMemoryException)
        {
            if (closed || rendering != work) return;
            SetLampImage(source.Image, false);
            LightStatus.Text = T("Voorbeeld niet beschikbaar. Test met F5.", "Preview unavailable. Test with F5.");
        }
        finally
        {
            if (rendering == work) rendering = null;
            work.Dispose();
        }
    }
}
