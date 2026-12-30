using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using UvMatrix = System.Windows.Media.Matrix;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void EditMaterialUv(BrowserItem model, MaterialSwatch material)
    {
        var editor = new Window
        {
            Owner = this, Title = T("UV bewerken", "Edit UVs") + " · " + material.Label,
            Width = 542, SizeToContent = SizeToContent.Height, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Background = (Brush)FindResource("Panel"), Foreground = Foreground, FontSize = FontSize
        };
        var layout = new Grid { Margin = new Thickness(12) };
        layout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(278) });
        layout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var previewColumn = new StackPanel { Margin = new Thickness(0, 0, 12, 0) };
        var preview = new Image { Width = 262, Height = 262, Stretch = Stretch.Fill };
        var surface = new Border
        {
            Child = preview, Style = (Style)FindResource("Dock"), Padding = new Thickness(1),
            HorizontalAlignment = HorizontalAlignment.Left, Cursor = Cursors.SizeAll
        };
        previewColumn.Children.Add(surface);
        previewColumn.Children.Add(new TextBlock
        {
            Text = T("Sleep om de UV’s te verschuiven. U loopt naar rechts, V naar beneden.",
                "Drag to move the UVs. U runs right, V runs down."),
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"), Margin = new Thickness(0, 5, 0, 0)
        });
        layout.Children.Add(previewColumn);

        var settings = new StackPanel();
        Grid.SetColumn(settings, 1);
        layout.Children.Add(settings);
        var values = new UniformGrid { Columns = 2 };
        settings.Children.Add(values);
        var offsetU = Field(T("Verschuiving U", "U offset"), "0");
        var offsetV = Field(T("Verschuiving V", "V offset"), "0");
        var scaleU = Field(T("Schaal U", "U scale"), "1");
        var scaleV = Field(T("Schaal V", "V scale"), "1");
        var angle = Field(T("Rotatie (graden)", "Rotation (degrees)"), "0");
        var overlay = new CheckBox { Content = T("Albedo", "Albedo"), IsChecked = material.Texture is not null,
            IsEnabled = material.Texture is not null, Margin = new Thickness(4, 9, 0, 0) };
        values.Children.Add(overlay);
        var mirrors = new UniformGrid { Columns = 2, Margin = new Thickness(0, 0, 0, 5) };
        var mirrorU = new Button { Content = T("Spiegel U", "Flip U"), Margin = new Thickness(0, 0, 4, 0) };
        var mirrorV = new Button { Content = T("Spiegel V", "Flip V") };
        mirrors.Children.Add(mirrorU);
        mirrors.Children.Add(mirrorV);
        settings.Children.Add(mirrors);
        var reset = new Button { Content = T("Herstel invoer", "Reset values"), Margin = new Thickness(0, 2, 0, 4) };
        var apply = new Button { Content = T("Pas UV's toe", "Apply UVs"), Style = (Style)FindResource("Primary"),
            Margin = new Thickness(0, 4, 0, 4), IsDefault = true, IsEnabled = false };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true };
        settings.Children.Add(reset);
        settings.Children.Add(apply);
        settings.Children.Add(cancel);
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            Margin = new Thickness(0, 7, 0, 0) };
        settings.Children.Add(status);
        editor.Content = layout;

        var transform = UvMatrix.Identity;
        var validTransform = true;
        var updateInProgress = false;
        Point? dragStart = null;
        var originalOffset = new Point();
        foreach (var input in new[] { offsetU, offsetV, scaleU, scaleV, angle })
            input.TextChanged += (_, _) => Refresh();
        mirrorU.Click += (_, _) => Mirror(scaleU);
        mirrorV.Click += (_, _) => Mirror(scaleV);
        overlay.Click += (_, _) => Refresh();
        reset.Click += (_, _) =>
        {
            updateInProgress = true;
            offsetU.Text = offsetV.Text = angle.Text = "0";
            scaleU.Text = scaleV.Text = "1";
            updateInProgress = false;
            Refresh();
        };
        surface.MouseLeftButtonDown += (_, args) =>
        {
            if (!validTransform) return;
            dragStart = args.GetPosition(preview);
            originalOffset = new Point(Number(offsetU.Text), Number(offsetV.Text));
            surface.CaptureMouse();
            args.Handled = true;
        };
        surface.MouseMove += (_, args) =>
        {
            if (dragStart is not Point start || args.LeftButton != MouseButtonState.Pressed) return;
            var delta = args.GetPosition(preview) - start;
            updateInProgress = true;
            offsetU.Text = (originalOffset.X + delta.X / preview.Width).ToString("0.####", CultureInfo.InvariantCulture);
            offsetV.Text = (originalOffset.Y + delta.Y / preview.Height).ToString("0.####", CultureInfo.InvariantCulture);
            updateInProgress = false;
            Refresh();
        };
        surface.MouseLeftButtonUp += (_, _) => surface.ReleaseMouseCapture();
        surface.LostMouseCapture += (_, _) => dragStart = null;
        apply.Click += (_, _) => editor.DialogResult = true;
        Refresh();
        if (editor.ShowDialog() != true) return;

        var data = GltfUvEdit.Transform(ReadPortableModel(model), material.Index, transform, allMaterials: IsPalObj(model));
        var destination = StoreModelEdit(model, data);
        ShowMaterials(shapes[destination], material.Index);
        Log(T($"UV’s bijgewerkt · {model.Label} · {material.Label}", $"UVs updated · {model.Label} · {material.Label}"));

        TextBox Field(string caption, string initial)
        {
            var cell = new StackPanel { Margin = new Thickness(0, 0, 5, 5) };
            cell.Children.Add(new TextBlock { Text = caption });
            var field = new TextBox { Text = initial, MaxLength = 14 };
            System.Windows.Automation.AutomationProperties.SetName(field, caption);
            cell.Children.Add(field);
            values.Children.Add(cell);
            return field;
        }

        void Mirror(TextBox field)
        {
            if (validTransform) field.Text = (-Number(field.Text)).ToString(CultureInfo.InvariantCulture);
        }

        void Refresh()
        {
            if (updateInProgress) return;
            try
            {
                var u = Number(scaleU.Text);
                var v = Number(scaleV.Text);
                if (Math.Abs(u) is < .0001 or > 100 || Math.Abs(v) is < .0001 or > 100)
                    throw new System.IO.InvalidDataException(T("Schaal moet tussen 0,0001 en 100 liggen. Gebruik een negatieve schaal om te spiegelen.",
                        "Scale magnitude must be between 0.0001 and 100. Use a negative scale to mirror."));
                var next = UvMatrix.Identity;
                next.ScaleAt(u, v, .5, .5);
                next.RotateAt(Number(angle.Text) % 360, .5, .5);
                next.Translate(Number(offsetU.Text), Number(offsetV.Text));
                transform = next;
                validTransform = true;
                mirrorU.IsEnabled = mirrorV.IsEnabled = true;
                apply.IsEnabled = !transform.IsIdentity;
                preview.Source = UvPreview.Create(material.Parts, overlay.IsChecked == true ? material.Texture : null, out var truncated, transform);
                status.Text = truncated ? T("Preview toont maximaal 20.000 driehoeken.", "Preview shows up to 20,000 triangles.") : "";
            }
            catch (System.IO.InvalidDataException issue)
            {
                validTransform = false;
                mirrorU.IsEnabled = mirrorV.IsEnabled = false;
                apply.IsEnabled = false;
                status.Text = issue.Message;
            }
        }
    }
}
