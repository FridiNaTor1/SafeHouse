using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class BlenderStudioWindow
{
    private readonly List<TextBox> mount = [];
    private static Color ParseColor(string text)
    {
        if (text.Length != 7 || text[0] != '#' || !text.AsSpan(1).ToString().All(char.IsAsciiHexDigit))
            throw new InvalidDataException("RGB   ·   #00BCFF");
        return (Color)ColorConverter.ConvertFromString(text);
    }
    private static string Hex(Color c) => $"#{c.R:X2}{c.G:X2}{c.B:X2}";

    private void CreateInspector()
    {
        var colors = new[] { "#F1F5F9","#C0D4DF","#4C6286","#132441","#2566E4","#21CCFF","#38E3AC","#FFCE52","#F47728","#EE435A","#985AFE","#E57ACA" };
        foreach (var panel in new[] { PaintSwatches,FxSwatches })
        foreach (var color in colors)
        {
            var sample = new Border
            {
                Background = new SolidColorBrush(ParseColor(color)), CornerRadius = new(3),
                Width = 25, Height = 18, IsHitTestVisible = false
            };
            var button = new Button { Content = sample, ToolTip = color, Margin = new(2), Padding = new(3),
                MinWidth = 0, MinHeight = 0, HorizontalContentAlignment = HorizontalAlignment.Center };
            System.Windows.Automation.AutomationProperties.SetName(button,color);
            button.Click += (_,e) =>
            {
                if (panel == PaintSwatches) { ColorValue.Text = color; Paint(button,e); }
                else { FxColor.Text = color; FlameColor(button,e); }
            };
            panel.Children.Add(button);
        }
        foreach (var (name,color,power) in new[] {
            (T("IJsblauw","Ice blue"),"#33D7FF",.95),
            (T("Vlam","Flame"),"#FF8D32",1.20),
            (T("Plasma","Plasma"),"#B278FF",1.45),
            (T("Poollicht","Aurora"),"#32F6AD",.80) })
        {
            var group = new StackPanel { Orientation = Orientation.Horizontal };
            group.Children.Add(new Border { Background = new SolidColorBrush(ParseColor(color)), Width = 8, Height = 8,
                CornerRadius = new(4), Margin = new(0,0,6,0) });
            group.Children.Add(new TextBlock { Text = name, VerticalAlignment = VerticalAlignment.Center });
            var button = new Button { Content = group, Margin = new(2), Padding = new(2,5,2,5) };
            System.Windows.Automation.AutomationProperties.SetName(button,name);
            button.Click += (_,_) => Preset(current.Recipe with { Color = color, Strength = power, Flames = true });
            Presets.Children.Add(button);
        }

        string[] labels = [T("Gewricht","Joint"), T("Schaal","Scale"), "X (cm)", "Y (cm)", "Z (cm)", "X (°)", "Y (°)", "Z (°)"];
        foreach (var (start,count) in new[] { (0,2),(2,3),(5,3) })
        {
            var columns = new UniformGrid { Columns = count, Margin = new(-2,4,-2,2) };
            for (int i = start; i < start+count; i++)
            {
                var cell = new StackPanel { Margin = new(2,0,2,0) };
                cell.Children.Add(new TextBlock { Text = labels[i], FontSize = 11, Foreground = (Brush)FindResource("Muted") });
                var field = new TextBox { Padding = new(4), FontSize = 12, MinWidth = 0,
                    ToolTip = i == 0 ? "0 – 255" : i == 1 ? "0.05 – 4" : i < 5 ? "±300 cm" : "±360°" };
                System.Windows.Automation.AutomationProperties.SetName(field,labels[i]);
                field.LostKeyboardFocus += (_,_) => { if (!updating && ready && job == null) StoreMount(); };
                field.PreviewKeyDown += (_,e) =>
                {
                    if (e.Key == Key.Enter) { e.Handled = true; StoreMount(); }
                    else if (e.Key == Key.Escape) { e.Handled = true; SyncMount(); }
                };
                mount.Add(field);
                cell.Children.Add(field);
                columns.Children.Add(cell);
            }
            MountControls.Children.Add(columns);
        }
    }

    private void InspectorMode(object sender,RoutedEventArgs e)
    {
        if (!ready || updating) return;
        Sections();
        if (TabUV.IsChecked == true) ViewUV.IsChecked = true;
        else if (ViewUV.IsChecked == true) ViewModel.IsChecked = true;
    }
    private void Sections()
    {
        foreach (var (key,pane) in new[] { (TabModel,ModelOptions),(TabUV,UvOptions),(TabMotion,MotionOptions),(TabFx,FxOptions) })
            pane.Visibility = key.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
        Inspector.ScrollToTop();
    }
    private void SyncSettings()
    {
        var r = current.Recipe;
        if (ModelName.Text != r.Name) ModelName.Text = r.Name;
        FxColor.Text = r.Color;
        Thrust.Value = r.Strength;
        Span.Value = r.HalfSpanCm;
        Rear.Value = r.BackCm;
        Rate.Value = r.Speed;
        ShowJet.IsChecked = r.Flames;
        Labels();
        SyncMount();
    }
    private void SyncMount()
    {
        var a = current.Recipe.Attachment;
        double[] values = [a.Joint, a.Scale, ..a.Offset.Select(v => v*100), ..a.Rotation];
        for (int i = 0; i < values.Length; i++)
            mount[i].Text = values[i].ToString("0.#####",CultureInfo.InvariantCulture);
    }
    private void StoreMount()
    {
        if (job != null || updating || !ready || !IsJetpack) return;
        var original = current.Recipe.Attachment;
        try
        {
            var values = mount.Select(b => double.Parse(b.Text.Trim().Replace(',','.'),NumberStyles.Float,CultureInfo.InvariantCulture)).ToArray();
            if (values[0] != Math.Truncate(values[0])) throw new FormatException();
            var a = original with { Joint = checked((int)values[0]), Scale = values[1],
                Offset = values[2..5].Select(v => v/100).ToArray(), Rotation = values[5..8] };
            SafeHouseGadgetModels.Validate(a);
            if (a.Joint == original.Joint && a.Scale == original.Scale &&
                a.Offset.SequenceEqual(original.Offset) && a.Rotation.SequenceEqual(original.Rotation)) return;
            Configure(current.Recipe with { Attachment = a });
            SyncMount();
            ApplyPlacement();
            DisplayExhaust();
            ShowMessage(T("Bevestiging bijgewerkt.","Mount updated."));
        }
        catch (Exception issue)
        {
            SyncMount();
            ShowMessage(T("Controleer het gewricht, de schaal en de afstanden. De vorige waarden zijn hersteld.",
                "Check the joint, scale and offsets. The previous values were restored."),true);
            Message.ToolTip = Message.Text + Environment.NewLine + issue.Message;
        }
    }
    private void ResetMount(object sender,RoutedEventArgs e)
    {
        var mount = SafeHouseGadgetModels.Default("attachment") with { File = current.Recipe.Attachment.File };
        Preset(current.Recipe with { Attachment = mount });
        ApplyPlacement();
        Fit();
        ShowMessage(T("Standaardbevestiging hersteld.","Default mount restored."));
    }
    private void Labels()
    {
        BevelValue.Text = T($"Afronding   {Bevel.Value:0} mm",$"Bevel width   {Bevel.Value:0} mm");
        RatioValue.Text = T($"Driehoeken behouden   {Ratio.Value:0}%",$"Keep triangles   {Ratio.Value:0}%");
        PaddingLabel.Text = T($"Tussenruimte   {UvSpace.Value:0} px bij 1024",$"Island margin   {UvSpace.Value:0} px at 1024");
        RateLabel.Text = T($"Snelheid   {Rate.Value:0.0}×",$"Speed   {Rate.Value:0.0}×");
        ThrustLabel.Text = T($"Intensiteit   {Thrust.Value*100:0}%",$"Intensity   {Thrust.Value*100:0}%");
        SpanLabel.Text = T($"Afstand tot midden   {Span.Value:0.##} cm",$"Offset from center   {Span.Value:0.##} cm");
        BackLabel.Text = T($"Naar achter   {Rear.Value:0.##} cm",$"Behind character   {Rear.Value:0.##} cm");
    }
    private void SettingsChanged(object sender,RoutedPropertyChangedEventArgs<double> e)
    {
        if (!ready || updating || job != null) return;
        Labels();
        if (sender == Rate) Configure(current.Recipe with { Speed = Rate.Value },nameof(Rate));
        else if (sender == Span || sender == Rear || sender == Thrust)
        {
            Configure(current.Recipe with { Strength = Thrust.Value, HalfSpanCm = Span.Value, BackCm = Rear.Value },
                ((FrameworkElement)sender).Name);
            DisplayExhaust();
            RefreshTimer();
        }
    }
    private void NameChanged(object sender,TextChangedEventArgs e)
    {
        if (ready && !updating) Configure(current.Recipe with { Name = ModelName.Text },nameof(ModelName));
    }
    private void Preset(JetpackRecipe value)
    {
        if (!IsJetpack) return;
        Configure(value);
        updating = true;
        try { SyncSettings(); }
        finally { updating = false; }
        ResetExhaust();
        DisplayExhaust();
        RefreshTimer();
    }
    private void FlameColor(object sender,RoutedEventArgs e) => Protect(() =>
        Preset(current.Recipe with { Color = Hex(ParseColor(FxColor.Text)), Flames = true }));
    private void ToggleJet(object sender,RoutedEventArgs e)
    {
        Preset(current.Recipe with { Flames = ShowJet.IsChecked == true });
        Fit();
    }
    private void AlignFx(object sender,RoutedEventArgs e) => Protect(() =>
    {
        var (left,right) = Nozzles();
        var delta = Math.Abs(right.X-left.X)*current.Recipe.Attachment.Scale*50;
        if (delta > 150) throw new InvalidDataException(T("Verklein de bevestiging tot maximaal 150 cm per kant.",
            "Reduce the mount size to keep the separation under 150 cm per side."));
        Preset(current.Recipe with { HalfSpanCm = Math.Round(delta,2), Flames = true });
        ShowMessage(T("Breedte afgestemd op het model. Controleer de diepte in de testwereld.",
            "Width matched to the model. Check the depth in the test world."));
    });

    private void ApplyColor(Color color,byte[]? png)
    {
        if (!HasModel) return;
        var index = parts[selected].MaterialIndex ?? throw new InvalidDataException(T(
            "Wijs dit onderdeel eerst een materiaal toe.","Assign this part a material first."));
        var bytes = GltfMaterialEdit.Update(current.Glb,index,color,png);
        Replace(current with { Glb = bytes });
        ShowMessage(T("Materiaal bijgewerkt. Kies 3D voor het resultaat.","Material updated. Select 3D to see the result."));
    }
    private void Paint(object sender,RoutedEventArgs e) => Protect(() => ApplyColor(ParseColor(ColorValue.Text),null));
    private void AddTexture(object sender,RoutedEventArgs e) => Protect(() =>
    {
        var picker = new OpenFileDialog { Filter = "PNG|*.png", CheckFileExists = true };
        if (picker.ShowDialog(this) != true) return;
        var texture = ReadBounded(picker.FileName, ModelBuilderDocument.MaxPartPngBytes);
        if (!texture.AsSpan().StartsWith(new byte[]{137,80,78,71,13,10,26,10}))
            throw new InvalidDataException(T("Kies een PNG-afbeelding.","Select a PNG image."));
        ApplyColor(Colors.White,texture);
    });
    private void EditUv(object sender,RoutedEventArgs e) => Protect(() =>
    {
        if (!HasModel) return;
        var m = Matrix.Identity;
        switch ((string)((Button)sender).Tag)
        {
            case "Rotate": m.RotateAt(90,.5,.5); break;
            case "Flip": m.ScaleAt(-1,1,.5,.5); break;
            case "Grow": m.ScaleAt(2,2,.5,.5); break;
            case "Shrink": m.ScaleAt(.5,.5,.5,.5); break;
            default: return;
        }
        var result = GltfUvEdit.Transform(current.Glb,parts[selected].MaterialIndex,m);
        Replace(current with { Glb = result });
        ShowMessage(T("UV voor het gekozen materiaal aangepast.","Edited UVs for the selected material."));
    });
}
