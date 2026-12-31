using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private readonly DispatcherTimer surfaceDelay = new() { Interval = TimeSpan.FromMilliseconds(90) };
    private bool syncingColor;
    private Button ActiveInspectorTab => InspectorTabs.Children.Cast<Button>().First(button => button.IsTabStop);

    private void InitializeInspector()
    {
        TransformHeading.Text = T("Transformatie", "Transform");
        PositionLabel.Text = T("Positie (m)", "Position (m)");
        RotationLabel.Text = T("Rotatie (°)", "Rotation (°)");
        ScaleLabel.Text = T("Schaalfactor", "Scale");
        DimensionsLabel.Text = T("Afmetingen (m)", "Dimensions (m)");
        PivotLabel.Text = T("Lokaal draaipunt (m)", "Local pivot (m)");
        PointLabel.Text = T("Actief punt · lokaal (m)", "Active vertex · local (m)");
        FaceSelectionHeading.Text = T("Gekozen zijde", "Selected face");
        FacePartHeading.Text = T("Volledig onderdeel", "Entire part");
        MountHeading.Text = T("Koppelpunt", "Mount point");
        AttachmentPositionLabel.Text = T("Lokale positie (m)", "Local position (m)");
        AttachmentRotationLabel.Text = T("Lokale rotatie (°)", "Local rotation (°)");
        MotionHeading.Text = T("Animatieclip", "Animation clip");
        GoToMounts.Content = T("Naar koppelpunten", "Go to mount points");
        BrowseModelParts.Content = T("Modelbibliotheek…", "Model library…");
        SurfaceTitle.Text = T("Basiskleur", "Base color");
        TextureHeading.Text = T("Textuur", "Texture");
        UvHeading.Text = T("UV-indeling", "UV mapping");
        UvScaleLabel.Text = T("Schaal", "Scale");
        UvOffsetLabel.Text = T("Verschuiving", "Offset");
        ResetUv.Content = T("Herstel UV", "Reset UV");
        ResetUv.ToolTip = T("Zet de schaal op 1 en de verschuiving op 0.", "Set scale to 1 and offset to 0.");
        ColorHex.ToolTip = T("Basiskleur · #RRGGBB", "Base color · #RRGGBB");
        ColorError.Text = T("Gebruik #RRGGBB, bijvoorbeeld #AD90EB.", "Use #RRGGBB, for example #AD90EB.");
        PickColor.ToolTip = T("Kleur mengen met RGB-schuifregelaars", "Mix color with RGB sliders");
        AutomationProperties.SetName(ColorHex, (string)ColorHex.ToolTip);
        AutomationProperties.SetName(PickColor, (string)PickColor.ToolTip);
        AutomationProperties.SetName(RedChannel, T("Rood", "Red"));
        AutomationProperties.SetName(GreenChannel, T("Groen", "Green"));
        AutomationProperties.SetName(BlueChannel, T("Blauw", "Blue"));
        AutomationProperties.SetName(UvMaterialPreview, T("Voorbeeld van kleur, textuur en UV", "Color, texture and UV preview"));
        foreach (Button button in InspectorTabs.Children)
        {
            string shortcut = $"Alt+{InspectorTabs.Children.IndexOf(button) + 1}";
            AutomationProperties.SetName(button, (string)button.Content);
            AutomationProperties.SetAcceleratorKey(button, shortcut);
            button.ToolTip = $"{button.Content}  ·  {shortcut}";
        }
        PreviewKeyDown += InspectorKeyDown;
        SetupAxes(PosX, PosY, PosZ);
        SetupAxes(RotX, RotY, RotZ);
        SetupAxes(ScaleX, ScaleY, ScaleZ);
        SetupAxes(DimensionX, DimensionY, DimensionZ);
        SetupAxes(PartPivotX, PartPivotY, PartPivotZ);
        SetupAxes(VertexX, VertexY, VertexZ);
        SetupAxes(AttachmentPosX, AttachmentPosY, AttachmentPosZ);
        SetupAxes(AttachmentRotX, AttachmentRotY, AttachmentRotZ);
        SetupAxes(UvScaleU, UvScaleV);
        SetupAxes(UvOffsetU, UvOffsetV);
        ColorHex.TextChanged += (_, _) => SyncColor();
        foreach (var channel in new[] { RedChannel, GreenChannel, BlueChannel })
            channel.ValueChanged += (_, _) =>
            {
                if (!syncingColor) ColorHex.Text = $"#{(byte)RedChannel.Value:X2}{(byte)GreenChannel.Value:X2}{(byte)BlueChannel.Value:X2}";
            };
        foreach (var field in new[] { ColorHex, UvScaleU, UvScaleV, UvOffsetU, UvOffsetV })
            field.TextChanged += (_, _) =>
            {
                if (refreshing || !MaterialFields.IsVisible) return;
                surfaceDelay.Stop();
                surfaceDelay.Start();
            };
        surfaceDelay.Tick += (_, _) => UpdateSurfacePreview();
        Closed += (_, _) => surfaceDelay.Stop();

        void SetupAxes(params TextBox[] fields)
        {
            var grid = (UniformGrid)fields[0].Parent;
            string axes = fields.Length == 3 ? "XYZ" : "UV";
            for (int i = 0; i < fields.Length; i++)
            {
                fields[i].Tag = axes[i].ToString();
                fields[i].Style = (Style)FindResource("ModelInput");
                fields[i].TextChanged += (_, _) => { if (refreshing && meshDrag is null) FitAxes(); };
                fields[i].LostKeyboardFocus += (_, _) => FitAxes();
            }
            grid.SizeChanged += (_, _) => FitAxes();
            // Stack long values in a narrow dock without shifting fields under the cursor while typing.
            void FitAxes()
            {
                if (grid.ActualWidth <= 0) return;
                double chars = Math.Max(5, fields.Max(field => field.Text.Length));
                double needed = fields[0].FontSize * (1.9 + .59 * chars);
                grid.Columns = grid.ActualWidth < fields.Length * needed ? 1 : fields.Length;
            }
        }
    }

    private void RefreshInspector()
    {
        InspectorMode.Text = (string)ActiveInspectorTab.Content;
        var part = SelectedPart;
        SelectionBar.Visibility = PartFields.Visibility = part is null ? Visibility.Collapsed : Visibility.Visible;
        SelectionName.Text = part?.Name ?? "";
        SelectionIndex.Text = $"{PartList.SelectedIndex + 1} / {parts.Length}";
        SelectionColor.Background = part is null ? null : new SolidColorBrush(ModelBuilderDocument.ReadColor(part.Hex));
        ApplySurface.Visibility = part != null && MaterialFields.Visibility == Visibility.Visible
            ? Visibility.Visible : Visibility.Collapsed;
        bool empty = parts.Length == 0;
        bool mounts = AttachmentFields.Visibility == Visibility.Visible;
        InspectorEmpty.Visibility = part is null && !mounts && (!IsDoorPreview || empty) ? Visibility.Visible : Visibility.Collapsed;
        EmptyPartTitle.Text = empty ? T("Kies je eerste vorm", "Choose your first shape") : T("Geen onderdeel gekozen", "No part selected");
        EmptyPartHelp.Text = empty
            ? T("De vorm verschijnt in het midden van het werkvlak.", "The shape appears at the center of the grid.")
            : T("Kies een onderdeel links of klik erop in de 3D-weergave.", "Choose a part in the list or click it in the 3D view.");
        StarterShapes.Columns = empty ? 2 : 1;
        FirstWedge.Visibility = FirstCylinder.Visibility = FirstPlane.Visibility = empty ? Visibility.Visible : Visibility.Collapsed;
        var selectFirst = T("Kies eerste onderdeel", "Select first part");
        AutomationProperties.SetName(SelectOrCreatePart, empty ? T("Blok", "Box") : selectFirst);
        SelectOrCreatePart.ToolTip = empty ? AddBox.ToolTip : selectFirst;
        BrowseModelParts.Visibility = empty && ReadLibrary != null ? Visibility.Visible : Visibility.Collapsed;
        CreateJetpack.Visibility = empty && !localPreview ? Visibility.Visible : Visibility.Collapsed;
        AttachmentList.Visibility = RemoveAttachment.Visibility = attachmentPoints.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        MotionControls.Visibility = empty ? Visibility.Collapsed : Visibility.Visible;
        DoorMotionList.Visibility = RemoveDoorMotion.Visibility = doorMotions.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        bool needsHinge = doorMotions.Length == 0 && !attachmentPoints.Any(p => p.Kind == ModelBuilderAttachmentKind.Hinge);
        AddDoorMotion.Visibility = needsHinge ? Visibility.Collapsed : Visibility.Visible;
        GoToMounts.Visibility = needsHinge ? Visibility.Visible : Visibility.Collapsed;
        RemoveTexture.Visibility = part?.Png == null ? Visibility.Collapsed : Visibility.Visible;
        if (part?.Png is { } png)
        {
            var image = ReadTexture(png).Source;
            TextureSize.Text = $"{image.PixelWidth} × {image.PixelHeight} px";
        }
        else TextureSize.Text = "";
    }

    private void SelectOrCreatePartClick(object sender, RoutedEventArgs e)
    {
        var current = ActiveInspectorTab;
        if (parts.Length == 0)
        {
            AddPrimitive(sender, e);
            if (SelectedPart is not null) SelectInspectorTab(current, e);
        }
        else PartList.SelectedIndex = 0;
        current.Focus();
    }

    private void InspectorKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Handled || meshDrag != null || boxStart.HasValue || uvDrag != null) return;
        var key = e.Key == Key.System ? e.SystemKey : e.Key;
        if (key == Key.Enter && Keyboard.Modifiers == ModifierKeys.None && MaterialFields.IsKeyboardFocusWithin &&
            e.OriginalSource is TextBox && ApplySurface.IsEnabled)
        {
            ApplySurfaceClick(ApplySurface, e);
            e.Handled = true;
            return;
        }
        int index;
        if (Keyboard.Modifiers == ModifierKeys.Alt && key is >= Key.D1 and <= Key.D6)
            index = (int)key - (int)Key.D1;
        else if (Keyboard.Modifiers == ModifierKeys.None && e.OriginalSource is Button button &&
                 button.Parent == InspectorTabs && key is Key.Left or Key.Right)
        {
            var visible = InspectorTabs.Children.OfType<Button>().Where(b => b.Visibility == Visibility.Visible).ToArray();
            int current = Array.IndexOf(visible, button);
            index = InspectorTabs.Children.IndexOf(visible[(current + visible.Length + (key == Key.Left ? -1 : 1)) % visible.Length]);
        }
        else return;
        var tab = (Button)InspectorTabs.Children[index];
        if (tab.Visibility != Visibility.Visible) return;
        SelectInspectorTab(tab, e);
        tab.Focus();
        e.Handled = true;
    }

    private void PickColorClick(object sender, RoutedEventArgs e)
    {
        bool expand = ColorMixer.Visibility != Visibility.Visible;
        ColorMixer.Visibility = expand ? Visibility.Visible : Visibility.Collapsed;
        PickerArrow.RenderTransform = new RotateTransform(expand ? 180 : 0);
        AutomationProperties.SetItemStatus(PickColor, expand ? T("Uitgeklapt", "Expanded") : T("Ingeklapt", "Collapsed"));
    }

    private void SyncColor()
    {
        if (SelectedPart is null) return;
        var hex = ColorHex.Text.Trim();
        bool valid = hex.Length == 7 && hex[0] == '#' && hex.Skip(1).All(Uri.IsHexDigit);
        ColorError.Visibility = valid ? Visibility.Collapsed : Visibility.Visible;
        ApplySurface.IsEnabled = valid;
        if (!valid) return;
        var color = ModelBuilderDocument.ReadColor(hex);
        ColorSwatch.Background = new SolidColorBrush(color);
        RedChannel.Background = new LinearGradientBrush(Color.FromRgb(0, color.G, color.B), Color.FromRgb(255, color.G, color.B), 0);
        GreenChannel.Background = new LinearGradientBrush(Color.FromRgb(color.R, 0, color.B), Color.FromRgb(color.R, 255, color.B), 0);
        BlueChannel.Background = new LinearGradientBrush(Color.FromRgb(color.R, color.G, 0), Color.FromRgb(color.R, color.G, 255), 0);
        syncingColor = true;
        RedChannel.Value = color.R;
        GreenChannel.Value = color.G;
        BlueChannel.Value = color.B;
        syncingColor = false;
    }

    private void ResetUvClick(object sender, RoutedEventArgs e)
    {
        UvScaleU.Text = UvScaleV.Text = "1";
        UvOffsetU.Text = UvOffsetV.Text = "0";
    }

    private void UpdateSurfacePreview()
    {
        surfaceDelay.Stop();
        if (!ApplySurface.IsEnabled || MaterialFields.Visibility != Visibility.Visible || SelectedPart is not { } part ||
            MeshVisual.Content is not Model3DGroup mesh || PartList.SelectedIndex >= mesh.Children.Count) return;
        ModelBuilderPart draft;
        try { draft = WithSurface(part); }
        catch (InvalidDataException) { return; } // A coordinate may be incomplete while typing.
        if (!ValidUvSettings(draft)) return;
        RestoreSurfacePreview();
        var tint = ModelBuilderDocument.ReadColor(draft.Hex);
        var pixels = draft.Png is { } png ? ReadTexture(png).Surface(tint) :
            BitmapSource.Create(1, 1, 96, 96, PixelFormats.Bgra32, null, new byte[] { tint.B, tint.G, tint.R, 255 }, 4);
        // The viewport geometry already contains the last applied UV transform.
        var geometry = (MeshGeometry3D)((GeometryModel3D)mesh.Children[PartList.SelectedIndex]).Geometry;
        double u = draft.UvScale.U / part.UvScale.U, v = draft.UvScale.V / part.UvScale.V;
        var delta = new Matrix(u, 0, 0, v, draft.UvOffset.U - part.UvOffset.U * u, draft.UvOffset.V - part.UvOffset.V * v);
        UvMaterialPreview.Source = UvPreview.Create([new GltfModels.Part(geometry, tint, 0, null, null, null)], pixels, out _, delta);
        PreviewSurface(draft);
    }
}
