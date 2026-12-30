using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    // Keep the sample out of the blank editor. The assembly smoke checks the actual count.
    private const int jetpackPartCount = 8 + 3 + 2 * 16;
    private sealed record Finish(string Hex, byte[]? Png, ModelBuilderUv Scale, ModelBuilderUv Offset, bool KeepTexture);
    private Finish? copiedFinish;

    private void InitializeWorkshop()
    {
        CreateJetpack.Content = T("Voorbeeld · Astra Jetpack", "Sample · Astra Jetpack");
        CreateJetpack.ToolTip = AddJetpack.ToolTip = T("Voeg het Astra-voorbeeld toe als losse onderdelen. Ctrl+Z maakt dit ongedaan.",
            "Add the Astra sample as editable parts. Press Ctrl+Z to undo.");
        ToolTipService.SetShowOnDisabled(AddJetpack, true);
        ViewFront.Content = T("Voor", "Front");
        ViewTop.Content = T("Boven", "Top");
        ViewSide.Content = T("Rechts", "Right");
        ViewFront.ToolTip = T("Vooraanzicht · Num 1", "Front · Num 1");
        ViewSide.ToolTip = T("Rechterzijde · Num 3", "Right · Num 3");
        ViewTop.ToolTip = T("Bovenaanzicht · Num 7", "Top · Num 7");
        ViewThreeQuarter.ToolTip = T("Schuin aanzicht · Num 0", "Three-quarter view · Num 0");
        foreach (var b in new[] { ViewFront, ViewSide, ViewTop, ViewThreeQuarter })
            AutomationProperties.SetName(b, (string)b.ToolTip);
        PartList.SizeChanged += (_, _) => ScrollToPart();
        FindPart.PreviewKeyDown += (_, e) =>
        {
            if (e.Key != Key.Enter || string.IsNullOrWhiteSpace(FindPart.Text)) return;
            int direction = Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? -1 : 1;
            for (int step = 1; step <= parts.Length; step++)
            {
                int i = (PartList.SelectedIndex + direction * step + parts.Length) % parts.Length;
                if (!parts[i].Name.Contains(FindPart.Text.Trim(), StringComparison.OrdinalIgnoreCase)) continue;
                PartList.SelectedIndex = i;
                ScrollToPart();
                break;
            }
            e.Handled = true;
        };
        FindPart.ToolTip = T("Enter voor het volgende resultaat, Shift+Enter voor het vorige.",
            "Enter for the next match, Shift+Enter for the previous one.");
        MatchFinish.ToolTip = T("Pas alleen de kleur en eigen PNG van overeenkomende onderdelen samen aan. Elk onderdeel behoudt zijn UV-indeling.",
            "Change the color and custom PNG together on matching parts. Each part keeps its own UV mapping.");
        CopyFinish.Content = T("Kopieer materiaal", "Copy material");
        CopyFinish.ToolTip = T("Kopieer kleur, eigen PNG, UV-schaal en verschuiving.", "Copy color, custom PNG, UV scale and offset.");
        PasteFinish.Content = T("Plak materiaal", "Paste material");
        foreach (var hex in new[] { "#F2F1DF", "#A6BCD4", "#162342", "#2959AC", "#51E0F5", "#FEB749", "#F16861", "#AD90EB" })
        {
            var swatch = new Button
            {
                Padding = new Thickness(0), Margin = new Thickness(1), ToolTip = hex,
                Background = new SolidColorBrush(ModelBuilderDocument.ReadColor(hex)), MinHeight = 19,
                BorderBrush = (Brush)FindResource("Line")
            };
            AutomationProperties.SetName(swatch, T($"Basiskleur {hex}", $"Base color {hex}"));
            swatch.Click += (_, _) => { ColorHex.Text = hex; if (ApplySurface.IsEnabled) ApplySurfaceClick(swatch, new()); };
            ColorPalette.Children.Add(swatch);
        }
        InitializeUv();
    }

    private void AddJetpackClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var starter = ModelBuilderDocument.Jetpack();
        bool empty = parts.Length == 0;
        string original = ModelName.Text;
        if (!empty && MeshVisual.Content?.Bounds is { IsEmpty: false } bounds)
        {
            // Keep a second copy clear of the existing geometry.
            var shift = bounds.X + bounds.SizeX + .38;
            starter = starter with { Parts = starter.Parts.Select(p => p with
                { Translation = p.Translation with { X = p.Translation.X + shift } }).ToArray() };
        }
        ImportLibraryDocument(starter);
        if (empty && (string.IsNullOrWhiteSpace(original) || original == T("Nieuw model", "New model")))
        {
            undo[^1] = undo[^1] with { StarterName = original };
            ModelName.Text = starter.Name;
        }
        SetMeshTool(MeshEditTool.Select);
        ViewPreset(ViewThreeQuarter, new());
    });

    private void PartListDoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject source && ItemsControl.ContainerFromElement(PartList, source) is ListBoxItem)
            FrameSelection();
    }

    private void ViewPreset(object sender, RoutedEventArgs e)
    {
        if (ModelViewport.Camera is not PerspectiveCamera camera) return;
        var target = camera.Position + camera.LookDirection;
        var eye = sender == ViewFront ? new Vector3D(0, 0, 1)
            : sender == ViewSide ? new Vector3D(1, 0, 0)
            : sender == ViewTop ? new Vector3D(0, 1, .00001)
            : new Vector3D(.48, .29, 1);
        eye.Normalize();
        var offset = eye * Math.Max(.05, camera.LookDirection.Length);
        camera.Position = target + offset;
        camera.LookDirection = -offset;
        camera.UpDirection = sender == ViewTop ? new Vector3D(0, 0, -1) : new Vector3D(0, 1, 0);
        if (IsolatePart.IsChecked == true) FrameSelection();
        else FrameModel();
    }

    private static bool SameFinish(ModelBuilderPart a, ModelBuilderPart b) =>
        string.Equals(a.Hex, b.Hex, StringComparison.OrdinalIgnoreCase) && SamePng(a.Png, b.Png);

    private void RefreshFinishGroup()
    {
        int count = SelectedPart is { } part ? parts.Count(other => SameFinish(part, other)) : 0;
        MatchFinish.Visibility = count > 1 ? Visibility.Visible : Visibility.Collapsed;
        MatchFinish.IsChecked = false;
        MatchFinishLabel.Text = T($"Ook op {count - 1} met dit materiaal", $"Also on {count - 1} with this material");
    }

    private void EditFinish(Func<ModelBuilderPart, ModelBuilderPart> change)
    {
        if (SelectedPart is not { } original) return;
        var edited = change(original);
        if (MatchFinish.IsChecked != true || SameFinish(original, edited))
        {
            EditPart(_ => edited);
            return;
        }
        // Keep UVs per part and never move original game pixels to a different
        // surface. A tint edit should only change the colors of the group.
        bool changeTexture = !SamePng(original.Png, edited.Png);
        var next = parts.Select((p, index) => index == PartList.SelectedIndex ? edited :
            !SameFinish(original, p) ? p : p with { Hex = edited.Hex, Png = changeTexture ? edited.Png : p.Png }).ToArray();
        Commit(next, PartList.SelectedIndex, VertexList.SelectedIndex);
    }

    private void CopyFinishClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SelectedPart is not { } part) return;
        var finish = WithSurface(part);
        ModelBuilderDocument.ReadColor(finish.Hex);
        bool original = SurfaceBase is { Png: { } source } && SamePng(source, finish.Png);
        copiedFinish = new(finish.Hex, original ? null : finish.Png, finish.UvScale, finish.UvOffset, original);
        PasteFinish.IsEnabled = true;
        PasteFinish.ToolTip = part.Name;
        BuilderStatus.Text = original
            ? T("Kleur en UV gekopieerd. De speltextuur blijft lokaal.", "Color and UV copied. The game texture stays local.")
            : T($"Materiaal van {part.Name} gekopieerd.", $"Copied material from {part.Name}.");
    });

    private void PasteFinishClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (copiedFinish is not { } finish) return;
        EditFinish(part => part with { Hex = finish.Hex, Png = finish.KeepTexture ? part.Png : finish.Png,
            UvScale = finish.Scale, UvOffset = finish.Offset });
        RefreshTexturePalette();
    });
}
