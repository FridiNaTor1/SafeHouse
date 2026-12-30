using System.Windows;
using System.Windows.Automation;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal partial class MobilityWindow
{
    private Rect3D bounds = Rect3D.Empty;
    private double angle, startAngle, startX;

    private void InitStage()
    {
        Preview.SizeChanged += (_, _) => Aim();
        Stage.MouseLeftButtonDown += (_, e) =>
        {
            if (bounds.IsEmpty) return;
            Stage.Focus();
            startX = e.GetPosition(Stage).X;
            startAngle = angle;
            Stage.CaptureMouse();
        };
        Stage.MouseMove += (_, e) =>
        {
            if (!Stage.IsMouseCaptured) return;
            angle = startAngle - (e.GetPosition(Stage).X - startX) * .012;
            Aim();
        };
        Stage.MouseLeftButtonUp += (_, _) => Stage.ReleaseMouseCapture();
        Stage.KeyDown += (_, e) =>
        {
            if (e.Key is not (Key.Right or Key.Left)) return;
            angle += e.Key == Key.Left ? .2 : -.2;
            Aim();
            e.Handled = true;
        };
    }

    private void Display(byte[]? glb)
    {
        if (glb == null)
        {
            bounds = Rect3D.Empty;
            Vehicle.Content = null;
            Stage.Focusable = false;
            Stage.Cursor = Cursors.Arrow;
            EmptyPreview.Text = Import.IsChecked == true
                ? T("Kies een GLB om het model te bekijken.", "Choose a GLB to preview the model.")
                : T("De modelbouwer opent met een lege scène.", "Model Builder will open with an empty scene.");
            PreviewCaption.Text = "";
            AutomationProperties.SetName(Stage, EmptyPreview.Text);
            return;
        }

        var model = MainWindow.MobilityPreview(glb);
        bounds = model.Bounds;
        angle = -.85;
        EmptyPreview.Text = "";
        Stage.Focusable = true;
        Stage.Cursor = Cursors.Hand;
        PreviewCaption.Text = T("Sleep of gebruik de pijltjestoetsen om te draaien.",
                                "Drag or use the arrow keys to rotate.");
        AutomationProperties.SetName(Stage, PreviewTitle.Text + " · " + PreviewCaption.Text);
        model.Children.Add(new AmbientLight(Color.FromRgb(151, 162, 184)));
        model.Children.Add(new DirectionalLight(Colors.Wheat, new Vector3D(1, -3, -2)));
        model.Children.Add(new DirectionalLight(Color.FromRgb(94, 123, 181), new Vector3D(-1, -1, 2)));
        Vehicle.Content = model;
        Aim();
    }

    private void Aim()
    {
        if (bounds.IsEmpty || Preview.ActualWidth <= 0 || Preview.ActualHeight <= 0) return;
        var size = (Vector3D)bounds.Size;
        var center = bounds.Location + size * .5;
        var extent = Math.Max(.05, size.Length);
        var eye = new Vector3D(Math.Sin(angle), .45, Math.Cos(angle));
        eye.Normalize();
        var across = new Vector3D(Math.Cos(angle), 0, -Math.Sin(angle));
        var up = Vector3D.CrossProduct(eye, across);
        // Fit all yaw angles at once. The zoom stays still while the model turns.
        var horizontal = Math.Sqrt(size.X * size.X + size.Z * size.Z);
        var height = size.Y * up.Y + horizontal * eye.Y;
        var width = Math.Max(horizontal, height * Preview.ActualWidth / Preview.ActualHeight);
        Preview.Camera = new OrthographicCamera(center + eye * (extent * 2), -eye, up, Math.Max(.001, width * 1.12))
            { NearPlaneDistance = .001, FarPlaneDistance = extent * 4 };
    }
}
