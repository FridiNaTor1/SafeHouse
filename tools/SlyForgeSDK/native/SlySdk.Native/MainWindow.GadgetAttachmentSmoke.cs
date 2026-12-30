using System.Globalization;
using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private SafeHouseGadgetDefinitions.Definition SmokeGadgetAttachment(ProjectArchive archive, string output)
    {
        const string id = "jetpack";
        var modelPath = SafeHouseGadgetModels.ProjectPath(id);
        var source = SafeHouseGadgetDefinitions.Read(archive)[id];
        var mount = source.Attachment ?? throw new InvalidOperationException("The Survey Jetpack has no attachment.");
        const double offsetChange = 0.08;
        var adjustedOffset = mount.Offset[0] + offsetChange;
        var originalJson = SafeHouseGadgetDefinitions.WriteJson(source);
        var originalModel = archive.Entries[modelPath].ToArray();
        var temp = Directory.CreateTempSubdirectory("slyforge-jetpack-smoke-");
        var temporaryModel = Path.Combine(temp.FullName, "Survey-Jetpack.glb");
        File.WriteAllBytes(temporaryModel, originalModel);
        try
        {
            DriveEditor(commit: false, detach: false);
            AssertUnchanged();
            DriveEditor(commit: false, detach: true);
            AssertUnchanged();
            DriveEditor(commit: true, detach: true);
            if (SafeHouseGadgetDefinitions.Read(archive)[id].Attachment is not null || archive.Entries.ContainsKey(modelPath))
                throw new InvalidOperationException("Detaching a model did not remove the attachment and its owned GLB.");
            DriveEditor(commit: true, detach: false);
            var edited = SafeHouseGadgetDefinitions.Read(archive)[id];
            if (edited.Attachment is not { Scale: 0.7 } attachment || attachment.Joint != mount.Joint
                || Math.Abs(attachment.Offset[0] - adjustedOffset) > 0.00001
                || !archive.Entries[modelPath].AsSpan().SequenceEqual(originalModel))
                throw new InvalidOperationException("The selected model and placement did not reach the project.");
            return edited;
        }
        finally
        {
            File.Delete(temporaryModel);
            temp.Delete();
        }

        void AssertUnchanged()
        {
            var after = SafeHouseGadgetDefinitions.Read(archive)[id];
            if (SafeHouseGadgetDefinitions.WriteJson(after) != originalJson || !archive.Entries[modelPath].AsSpan().SequenceEqual(originalModel))
                throw new InvalidOperationException("Cancelling model attachment changed the project.");
        }

        void DriveEditor(bool commit, bool detach)
        {
            Exception? failure = null;
            _ = Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
            {
                var settings = Application.Current.Windows.OfType<Window>().Single(window => window.Owner == this);
                try
                {
                    _ = Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
                    {
                        var editor = Application.Current.Windows.OfType<Window>().Single(window => window.Owner == settings);
                        try
                        {
                            if (detach)
                            {
                                Named<Button>(editor, "DetachGadgetModel").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                                return;
                            }
                            var drop = Named<Border>(editor, "GadgetModelDrop");
                            var data = new DataObject(DataFormats.FileDrop, new[] { temporaryModel });
                            var args = (DragEventArgs?)Activator.CreateInstance(typeof(DragEventArgs),
                                BindingFlags.Instance | BindingFlags.NonPublic, null,
                                [data, DragDropKeyStates.None, DragDropEffects.Copy, drop, new Point()], CultureInfo.InvariantCulture)
                                ?? throw new InvalidOperationException("The WPF GLB drop event could not be created.");
                            args.RoutedEvent = DragDrop.DropEvent;
                            drop.RaiseEvent(args);
                            var preview = FormElements<Viewport3D>(editor).Single();
                            var onSly = Named<CheckBox>(editor, "GadgetPreviewOnSly");
                            if (!onSly.IsEnabled || onSly.IsChecked != true)
                                throw new InvalidOperationException("The PAL Sly bind pose is unavailable in the attachment preview.");
                            var before = CombinedPlacement(preview);
                            if (commit) CaptureValueForm(editor, output, "jetpack-modelkoppeling-op-sly.png");
                            onSly.IsChecked = false;
                            onSly.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
                            if (PreviewGroups(preview).Length != 1)
                                throw new InvalidOperationException("The standalone GLB preview did not isolate the gadget.");
                            if (commit) CaptureValueForm(editor, output, "jetpack-modelkoppeling-los.png");
                            onSly.IsChecked = true;
                            onSly.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
                            var apply = Named<Button>(editor, "ApplyGadgetAttachment");
                            var scale = Named<TextBox>(editor, "GadgetAttachmentScale");
                            scale.Text = "5";
                            if (apply.IsEnabled) throw new InvalidOperationException("An out-of-range placement was accepted.");
                            scale.Text = mount.Scale.ToString(CultureInfo.InvariantCulture);
                            Named<TextBox>(editor, "GadgetAttachmentOffsetX").Text = adjustedOffset.ToString(CultureInfo.InvariantCulture);
                            var adjusted = CombinedPlacement(preview);
                            if (Math.Abs((adjusted.Transform(new Point3D()) - before.Transform(new Point3D())).Length - offsetChange) > 0.002)
                                throw new InvalidOperationException("Editing the offset did not move the GLB by 0.08 m on Sly's selected joint.");
                            scale.Text = "0.7";
                            if (!apply.IsEnabled) throw new InvalidOperationException("A valid model attachment could not be applied.");
                            if (commit) CaptureValueForm(editor, output, "jetpack-modelkoppeling-aangepast.png");
                            apply.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                        }
                        catch (Exception issue) { failure = issue; }
                        finally { if (editor.IsVisible) editor.DialogResult = false; }
                    }));
                    Named<Button>(settings, "EditGadgetAttachment").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    if (failure is null && commit)
                        FormElements<Button>(settings).Single(button => button.IsDefault).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                }
                catch (Exception issue) { failure = issue; }
                finally { if (settings.IsVisible) settings.DialogResult = false; }
            }));
            ShowCustomGadgets(archive, id);
            if (failure is not null) throw new InvalidOperationException("Jetpack attachment UI regression.", failure);
        }

        static T Named<T>(Window dialog, string name) where T : FrameworkElement =>
            FormElements<T>(dialog).Single(element => element.Name == name);

        static Model3DGroup[] PreviewGroups(Viewport3D preview) =>
            ((Model3DGroup)preview.Children.OfType<ModelVisual3D>().Single().Content).Children.OfType<Model3DGroup>().ToArray();

        static Matrix3D CombinedPlacement(Viewport3D preview)
        {
            var groups = PreviewGroups(preview);
            if (groups.Length != 2 || groups[0].Children.Count < 20)
                throw new InvalidOperationException("The viewport does not include the local Sly character and the GLB attachment.");
            return groups[1].Transform.Value;
        }
    }
}
