using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record GadgetAttachmentEdit(SafeHouseGadgetModels.Attachment? Attachment, byte[]? Bytes);

    private GadgetAttachmentEdit? ShowGadgetAttachment(Window owner, string id,
        SafeHouseGadgetModels.Attachment? current, byte[]? stored)
    {
        var defaults = SafeHouseGadgetModels.Default(id);
        var source = current ?? defaults;
        byte[]? bytes = null;
        Model3DGroup? gadgetModel = null;
        string? filename = null;
        var rig = LoadGadgetPreviewRig();
        double orbitAngle = 0;
        GadgetAttachmentEdit? result = null;
        var root = new DockPanel { Margin = new Thickness(14) };
        var dialog = new Window
        {
            Title = T("Jetpack-modelkoppeling", "Jetpack attachment"), Owner = owner, Icon = Icon,
            ShowInTaskbar = false, WindowStyle = WindowStyle.ToolWindow, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(560, SystemParameters.WorkArea.Width - 24), MinWidth = 350,
            MinHeight = 340, MaxHeight = SystemParameters.WorkArea.Height - 24, SizeToContent = SizeToContent.Height,
            Foreground = Foreground, Background = (Brush)FindResource("Panel"), FontFamily = FontFamily, FontSize = FontSize, Content = root
        };
        var actions = new WrapPanel { Margin = new Thickness(0, 10, 0, 0), HorizontalAlignment = HorizontalAlignment.Right };
        DockPanel.SetDock(actions, Dock.Bottom);
        root.Children.Add(actions);
        var remove = new Button { Content = T("Ontkoppel model", "Detach model"), Name = "DetachGadgetModel",
            Margin = new Thickness(0, 3, 6, 0),
            ToolTip = T("Verwijdert het model uit dit gadgetconcept.", "Remove the model from this gadget draft.") };
        actions.Children.Add(remove);
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 3, 6, 0) };
        actions.Children.Add(cancel);
        var apply = new Button { Content = T("Pas modelkoppeling toe", "Apply attachment"), Name = "ApplyGadgetAttachment",
            IsDefault = true, Margin = new Thickness(0, 3, 0, 0), Style = (Style)FindResource("Primary") };
        actions.Children.Add(apply);

        var panel = new StackPanel { Margin = new Thickness(0, 0, 5, 0) };
        root.Children.Add(new ScrollViewer { Content = panel, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        var assetBar = new WrapPanel { Margin = new Thickness(0, 0, 0, 5) };
        panel.Children.Add(assetBar);
        var pick = new Button { Content = T("Kies GLB…", "Choose GLB…"), Margin = new Thickness(0, 0, 6, 0) };
        var sample = new Button { Content = T("Gebruik voorbeeldmodel", "Use sample model"), Name = "UseGadgetSampleModel" };
        assetBar.Children.Add(pick);
        assetBar.Children.Add(sample);
        var previewTools = new WrapPanel { Margin = new Thickness(0, 0, 0, 5) };
        panel.Children.Add(previewTools);
        var onSly = new CheckBox
        {
            Name = "GadgetPreviewOnSly", Content = T("Toon op Sly", "Show on Sly"), IsEnabled = rig is not null,
            IsChecked = rig is not null, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0),
            ToolTip = rig is null ? T("Voor deze weergave is het lokale Sly PAL-model nodig.", "This view needs the local PAL Sly model.")
                : T("Sly’s referentiehouding uit de PAL-gamebestanden.", "Sly’s bind pose from the PAL game files.")
        };
        ToolTipService.SetShowOnDisabled(onSly, true);
        previewTools.Children.Add(onSly);
        var rotateView = new Button { Name = "RotateGadgetPreview", Content = T("Draai camera", "Rotate view") };
        previewTools.Children.Add(rotateView);
        var camera = new OrthographicCamera { UpDirection = new Vector3D(0, 1, 0) };
        var visual = new ModelVisual3D();
        var viewport = new Viewport3D { Camera = camera, IsHitTestVisible = false, ClipToBounds = true };
        viewport.Children.Add(visual);
        var caption = new TextBlock { TextTrimming = TextTrimming.CharacterEllipsis, Padding = new Thickness(8, 5, 8, 5),
            Foreground = (Brush)FindResource("Muted") };
        var preview = new DockPanel();
        DockPanel.SetDock(caption, Dock.Bottom);
        preview.Children.Add(caption);
        preview.Children.Add(viewport);
        var drop = new Border
        {
            Name = "GadgetModelDrop", Height = 248, Child = preview, AllowDrop = true, Style = (Style)FindResource("Dock"),
            Background = (Brush)FindResource("Viewport"), Margin = new Thickness(0, 0, 0, 7),
            ToolTip = T("Sleep een statische GLB hierheen. Vink ‘Toon op Sly’ uit om het GLB los te bekijken.",
                "Drop a static GLB here. Clear ‘Show on Sly’ to view the standalone model.")
        };
        AutomationProperties.SetName(drop, T("3D-modelvoorbeeld en GLB-neerzetveld", "3D model preview and GLB drop area"));
        panel.Children.Add(drop);
        var baseValues = new UniformGrid { Columns = 2 };
        panel.Children.Add(baseValues);
        var joint = Field(baseValues, T("Bot-ID", "Joint ID"), "GadgetAttachmentJoint",
            T($"Transformatieslot van Sly’s skelet. Het voorbeeld gebruikt borstbot {defaults.Joint}.",
                $"Transform slot in Sly’s rig. The sample uses chest joint {defaults.Joint}."));
        var scale = Field(baseValues, T("Schaal", "Scale"), "GadgetAttachmentScale",
            T("Vermenigvuldig de modelgrootte met een waarde van 0,05 tot 4.", "Multiply model size by a value from 0.05 to 4."));
        var offset = AxisFields(T("Lokale afstand in meters", "Local offset in metres"), "Offset");
        var rotation = AxisFields(T("Lokale rotatie in graden", "Local rotation in degrees"), "Rotation");
        var reset = new Button { Content = T("Herstel voorbeeldplaatsing", "Reset sample placement"),
            HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 1, 0, 0) };
        panel.Children.Add(reset);
        var message = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            Margin = new Thickness(0, 6, 0, 0) };
        panel.Children.Add(message);

        SafeHouseGadgetModels.Attachment? valid = null;
        string? importError = null;
        onSly.Click += (_, _) => { orbitAngle = 0; RefreshPreview(frame: true); };
        rotateView.Click += (_, _) => { orbitAngle = (orbitAngle + 90) % 360; RefreshPreview(frame: true); };
        viewport.SizeChanged += (_, _) => RefreshPreview(frame: true);
        foreach (var input in offset.Concat(rotation).Append(joint).Append(scale))
            input.TextChanged += (_, _) => UpdateValidity();
        reset.Click += (_, _) => SetFields(defaults);
        remove.Click += (_, _) =>
        {
            result = new GadgetAttachmentEdit(null, null);
            dialog.DialogResult = true;
        };
        apply.Click += (_, _) =>
        {
            if (valid is null) return;
            result = new GadgetAttachmentEdit(valid, bytes);
            dialog.DialogResult = true;
        };
        sample.Click += (_, _) => Import(() => ExampleAsset("Survey-Jetpack.glb"), "Survey-Jetpack.glb");
        pick.Click += (_, _) =>
        {
            var picker = new OpenFileDialog { Filter = "GLB (*.glb)|*.glb", CheckFileExists = true };
            if (picker.ShowDialog(dialog) == true) ImportFile(picker.FileName);
        };
        drop.DragOver += (_, e) =>
        {
            e.Effects = DroppedGlb(e.Data) is null ? DragDropEffects.None : DragDropEffects.Copy;
            e.Handled = true;
        };
        drop.Drop += (_, e) =>
        {
            if (DroppedGlb(e.Data) is { } path) ImportFile(path);
            e.Handled = true;
        };
        SetFields(source);
        if (stored is not null) Import(() => stored, source.File);
        RefreshPreview(frame: true);
        return dialog.ShowDialog() == true ? result : null;

        TextBox[] AxisFields(string label, string name)
        {
            var heading = new TextBlock { Text = label, Margin = new Thickness(0, 5, 0, 1) };
            panel.Children.Add(heading);
            var row = new UniformGrid { Columns = 3 };
            panel.Children.Add(row);
            return new[] { "X", "Y", "Z" }.Select(axis =>
                Field(row, axis, $"GadgetAttachment{name}{axis}", label + " · " + axis, label + " · " + axis)).ToArray();
        }

        static TextBox Field(Panel parent, string label, string name, string description, string? accessibleLabel = null)
        {
            var cell = new StackPanel { Margin = new Thickness(0, 0, 6, 4) };
            cell.Children.Add(new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap });
            var input = new TextBox { Name = name, MaxLength = 28, Margin = new Thickness(0, 3, 0, 0), ToolTip = description };
            AutomationProperties.SetName(input, accessibleLabel ?? label);
            AutomationProperties.SetHelpText(input, description);
            cell.Children.Add(input);
            parent.Children.Add(cell);
            return input;
        }

        void SetFields(SafeHouseGadgetModels.Attachment attachment)
        {
            joint.Text = attachment.Joint.ToString(CultureInfo.CurrentCulture);
            scale.Text = attachment.Scale.ToString(CultureInfo.CurrentCulture);
            for (var axis = 0; axis < 3; axis++)
            {
                offset[axis].Text = attachment.Offset[axis].ToString(CultureInfo.CurrentCulture);
                rotation[axis].Text = attachment.Rotation[axis].ToString(CultureInfo.CurrentCulture);
            }
        }

        static string? DroppedGlb(IDataObject data) =>
            data.GetData(DataFormats.FileDrop) is string[] { Length: 1 } paths
            && Path.GetExtension(paths[0]).Equals(".glb", StringComparison.OrdinalIgnoreCase) ? paths[0] : null;

        void ImportFile(string path) => Import(() => SafeHouseGadgetModels.Import(path), Path.GetFileName(path));

        void Import(Func<byte[]> load, string label)
        {
            try
            {
                var candidate = load();
                SafeHouseGadgetModels.ValidateGlb(candidate);
                gadgetModel = RenderGadgetAttachment(candidate);
                bytes = candidate;
                filename = label;
                importError = null;
            }
            catch (Exception issue) when (IsGadgetPreviewError(issue))
            {
                importError = issue.Message;
            }
            UpdateValidity();
            RefreshPreview(frame: true);
        }

        void UpdateValidity()
        {
            valid = null;
            apply.IsEnabled = false;
            remove.IsEnabled = current is not null || bytes is not null;
            if (bytes is null)
            {
                message.Text = importError ?? T("Statische GLB · ingesloten textures · maximaal 32 MiB en 16.384 driehoeken.",
                    "Static GLB · embedded textures · up to 32 MiB and 16,384 triangles.");
                return;
            }
            try
            {
                if (!int.TryParse(joint.Text, NumberStyles.Integer, CultureInfo.CurrentCulture, out var slot) || slot is < 0 or > 255)
                    throw new InvalidDataException(T("Vul bij bot-ID een geheel getal van 0 tot 255 in.",
                        "Enter a whole number from 0 to 255 for the joint ID."));
                var anchor = offset.Select(Number).ToArray();
                var angles = rotation.Select(Number).ToArray();
                var size = Number(scale);
                if (anchor.Any(value => Math.Abs(value) > 3) || angles.Any(value => Math.Abs(value) > 360) || size is < 0.05 or > 4)
                    throw new InvalidDataException(T("Gebruik ±3 m voor afstand, ±360° voor rotatie en een schaal van 0,05 tot 4.",
                        "Use ±3 m for offset, ±360° for rotation and a scale from 0.05 to 4."));
                var attachment = new SafeHouseGadgetModels.Attachment(defaults.File, slot, anchor, angles, size);
                SafeHouseGadgetModels.Validate(attachment, id);
                valid = attachment;
                apply.IsEnabled = true;
                message.Text = importError ?? ShortcutTip("Test de bevestiging op Sly in de game met F5.",
                    "Use F5 to check how the attachment fits on Sly in the game.");
            }
            catch (InvalidDataException issue)
            {
                message.Text = importError ?? issue.Message;
            }
            RefreshPreview(frame: false);
        }

        void RefreshPreview(bool frame)
        {
            var lit = new Model3DGroup();
            var character = onSly.IsChecked == true ? rig : null;
            var modelBounds = gadgetModel?.Bounds ?? Rect3D.Empty;
            var bounds = character?.Character.Bounds ?? modelBounds;
            if (character is not null) lit.Children.Add(character.Character);
            if (gadgetModel is not null)
            {
                if (character is null) lit.Children.Add(gadgetModel);
                else if (valid is { } settings)
                {
                    if (character.Joints.TryGetValue(settings.Joint, out var mount))
                    {
                        var positioned = new Model3DGroup { Transform = new MatrixTransform3D(GadgetPreviewPlacement(settings, mount)) };
                        positioned.Children.Add(gadgetModel);
                        lit.Children.Add(positioned);
                    }
                    else if (importError is null)
                        message.Text = T($"Bot {settings.Joint} ontbreekt in het lokale PAL-model.", $"Joint {settings.Joint} is missing from the local PAL model.");
                }
            }
            lit.Children.Add(new AmbientLight(Color.FromRgb(138, 142, 175)));
            lit.Children.Add(new DirectionalLight(Colors.Wheat, new Vector3D(-3, -5, -4)));
            visual.Content = lit;
            rotateView.IsEnabled = !bounds.IsEmpty;
            caption.Text = character is null
                ? filename ?? T("Sleep een GLB hierheen of kies een model.", "Drop a GLB here or choose a model.")
                : T("Sly PAL · referentiehouding", "Sly PAL · bind pose") + (filename is null ? "" : $" · {filename}");
            caption.ToolTip = caption.Text;
            if (!frame || bounds.IsEmpty) return;
            var center = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
            var distance = Math.Max(0.01, new Vector3D(bounds.SizeX, bounds.SizeY, bounds.SizeZ).Length) * 1.45;
            var direction = character is null ? new Vector3D(0.65, 0.32, 1) : new Vector3D(-1, 0.3, 0.55);
            var view = Matrix3D.Identity;
            view.Rotate(new Quaternion(new Vector3D(0, 1, 0), orbitAngle));
            direction = view.Transform(direction);
            direction.Normalize();
            var right = Vector3D.CrossProduct(-direction, camera.UpDirection);
            right.Normalize();
            var up = Vector3D.CrossProduct(right, -direction);
            var aspect = viewport.ActualHeight > 0 ? Math.Max(0.1, viewport.ActualWidth / viewport.ActualHeight) : 2;
            camera.Width = Math.Max(0.01, Math.Max(ProjectLength(right), ProjectLength(up) * aspect)) * 1.12;
            camera.Position = center + direction * distance;
            camera.LookDirection = -direction * distance;
            camera.NearPlaneDistance = distance / 100;
            camera.FarPlaneDistance = distance * 10;

            double ProjectLength(Vector3D axis) =>
                Math.Abs(axis.X) * bounds.SizeX + Math.Abs(axis.Y) * bounds.SizeY + Math.Abs(axis.Z) * bounds.SizeZ;
        }

        double Number(TextBox input)
        {
            if ((double.TryParse(input.Text, NumberStyles.Float, CultureInfo.CurrentCulture, out var number)
                || double.TryParse(input.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out number)) && double.IsFinite(number))
                return number;
            var label = AutomationProperties.GetName(input);
            throw new InvalidDataException(T($"Vul een geldig getal in bij ‘{label}’.", $"Enter a valid number for ‘{label}’."));
        }
    }

    private Model3DGroup RenderGadgetAttachment(byte[] bytes)
    {
        var parts = GltfModels.Read(bytes);
        if (parts.Count > 64 || parts.Sum(part => part.Triangles) > 16_384)
            throw new InvalidDataException(T("Gebruik maximaal 64 onderdelen en 16.384 driehoeken.",
                "Use up to 64 parts and 16,384 triangles."));
        var model = new Model3DGroup();
        foreach (var part in parts)
        {
            if (part.Geometry.Positions.Any(point =>
                (point - new Point3D()).LengthSquared is not (>= 0 and <= 100)))
                throw new InvalidDataException(T("Houd alle vertices binnen 10 meter van de oorsprong.",
                    "Keep all vertices within 10 metres of the origin."));
            if (part.Geometry.TriangleIndices.Count % 3 != 0)
                throw new InvalidDataException(T("Het GLB-model bevat een onvolledige driehoek.",
                    "The GLB model contains an incomplete triangle."));
            model.Children.Add(GadgetPreviewSurface(part));
        }
        if (model.Children.Count == 0 || model.Bounds.IsEmpty || parts.All(part => part.Triangles == 0))
            throw new InvalidDataException(T("De gekozen GLB bevat geen zichtbaar model.", "The selected GLB has no visible meshes."));
        return model;
    }
}
