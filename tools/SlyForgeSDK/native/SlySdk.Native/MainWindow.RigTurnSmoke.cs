using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using HelixToolkit.Wpf;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the rotated, non-uniformly scaled shoulder from the translation test.
    // Give its parent a different orientation so world and parent space disagree.
    private async Task SmokeJointTurn(byte[] fixture,string output,Action<bool,string> verify)
    {
        var root = GltfMaterialEdit.ReadDocument(fixture,out var size);
        var baseRotation = RigWorkshopDocument.FromDegrees(new(13,19,-11,0));
        root["nodes"]![1]!["rotation"] = new JsonArray(baseRotation.X,baseRotation.Y,baseRotation.Z,baseRotation.W);
        root["nodes"]![1]!["scale"] = new JsonArray(1.1f,1.1f,1.1f);
        var model = GltfMaterialEdit.WriteDocument(fixture,size,root);
        const double at = .625;
        const int elbow = 3, shoulder = 2;
        static Point3D Position(GltfAnimation.Frame frame,int id) => frame.WorldTransforms[id].Transform(new Point3D());
        static string Others(GltfAnimation.Clip clip,int pivot) => MotionProject.Revision(clip with
        {
            Channels = clip.Channels.Where(c => c.Node != pivot || c.Path != PathKind.Rotation).ToArray()
        });

        foreach (bool english in new[] { false,true })
        {
            var editor = new RigWorkshop(model,"Pose",false,english,CreateSurfaceBrush)
                { Owner = this, ShowInTaskbar = false, Width = 800, Height = 530 };
            try
            {
                editor.Show();
                await Dispatcher.Yield(DispatcherPriority.Background);
                var camera = editor.View.Camera!;
                if (english)
                    editor.View.Camera = new OrthographicCamera(camera.Position,camera.LookDirection,camera.UpDirection,
                        camera.LookDirection.Length*.85);
                else camera.Position += new Vector3D(.02,-.04,.01);
                await Dispatcher.Yield(DispatcherPriority.Background);
                editor.Snap.IsChecked = editor.Timeline.Snap = false;
                editor.Time.Text = "0.625";
                ClickRigSource(editor.Go);
                editor.Timeline.Focus();
                RigBounds(editor,editor.MoveZ,editor.MoveRotate);
                verify(editor.MoveRotate.TranslatePoint(new Point(editor.MoveRotate.ActualWidth,0),editor.View).X
                    <= editor.View.ActualWidth+1, "parent rotation fits 800 × 530 " + (english ? "EN" : "NL"));
                if (english) ClickRigSource(editor.MoveRotate);
                else RigKeyPress(editor,Key.R);
                verify(Equals(editor.MoveRotate.Tag,"active"),"rotation mode via " + (english ? "button" : "R"));

                var unchanged = editor.Data;
                var source = new RigWorkshopDocument(unchanged);
                var clip = source.Animation.Clips.Single();
                var reference = source.Animation.Sample(clip,at);
                var original = RigDot(editor,elbow);
                var centre = RigDot(editor,shoulder);
                var radius = original-centre;
                var side = new Vector(-radius.Y,radius.X);
                var aim = centre + radius*.64 + side*.3;
                void Drag(int tip,Point point)
                {
                    if (!editor.BeginJointDrag(RigDot(editor,tip),capture:false))
                        throw new InvalidOperationException("Missing joint handle " + tip);
                    editor.MoveJointTo(point);
                }

                Drag(elbow,aim);
                verify(editor.Data == unchanged && editor.ActiveNode == shoulder && editor.MoveTrail.IsVisible &&
                    editor.Kind.SelectedIndex == (int)PathKind.Rotation && (RigDot(editor,elbow)-aim).Length < .2,
                    "projected endpoint follows pointer on the original side of the sphere");
                editor.MoveJointTo(aim+new Vector(8,-5),ModifierKeys.Shift);
                verify((RigDot(editor,elbow)-aim-new Vector(.8,-.5)).Length < .2,"rotation Shift refines only new travel");
                RigKeyPress(editor,Key.Escape);
                verify(!editor.Undo.IsEnabled && editor.Data == unchanged && (RigDot(editor,elbow)-original).Length < .01,
                    "cancelled rotation restores endpoint and writes no key");

                editor.AutoKey.IsChecked = !english;
                editor.KeyRange.SelectedIndex = english ? 3 : 0;
                Drag(elbow,aim);
                CaptureValueForm(editor,output,english ? "rig-turn-ortho-en.png" : "rig-turn-perspective-nl.png");
                editor.EndJointDrag(cancel:false);
                if (english)
                {
                    verify(editor.Data == unchanged && !editor.Undo.IsEnabled,"rotation preview waits for I");
                    RigKeyPress(editor,Key.I);
                }
                var saved = new RigWorkshopDocument(editor.Data);
                var result = saved.Animation.Clips.Single();
                var lane = result.Channels.Single(c => c.Node == shoulder && c.Path == PathKind.Rotation);
                var pose = saved.Animation.Sample(result,at);
                var before = Position(reference,elbow)-Position(reference,shoulder);
                var after = Position(pose,elbow)-Position(pose,shoulder);
                verify((before-after).Length > .001 && Math.Abs(before.Length-after.Length) < 1e-5 &&
                    (Position(reference,shoulder)-Position(pose,shoulder)).Length < 1e-6 &&
                    (editor.View.Viewport.Point3DtoPoint2D(Position(pose,elbow))-aim).Length < .2 &&
                    Others(clip,shoulder) == Others(result,shoulder) && clip.Duration == result.Duration,
                    "saved parent rotation preserves pivot, length, duration and every other track");
                verify(lane.Times.Contains(at) && (english ? lane.Times.Length > 4 &&
                    lane.Times.Contains((double)(.625f-.2f)) && lane.Times.Contains((double)(.625f+.2f)) :
                    lane.Times.SequenceEqual([0d,at,1d,2d])),
                    english ? "manual rotation uses the chosen 200 ms range" : "auto key adds one rotation at the typed sub-frame");
                CaptureValueForm(editor,output,english ? "rig-turn-keyed-en.png" : "rig-turn-keyed-nl.png");
                ClickRigSource(editor.Undo);
                verify(editor.Data.SequenceEqual(unchanged) && !editor.Undo.IsEnabled,"one undo restores the entire turn");

                if (!english)
                {
                    Drag(1,centre);
                    verify(editor.Status.Text.Contains("ouderbot") && !editor.MoveTrail.IsVisible,"root cannot rotate a missing parent");
                    Drag(4,centre);
                    verify(editor.Status.Text.Contains("ongelijk") && editor.Data.SequenceEqual(unchanged) &&
                        !editor.MoveTrail.IsVisible, "anisotropic ancestor refuses rotation without a translation fallback");
                }
                else
                {
                    editor.AutoKey.IsChecked = true;
                    editor.KeyRange.SelectedIndex = 0;
                    var rootDot = RigDot(editor,1);
                    var rel = RigDot(editor,shoulder)-rootDot;
                    Drag(shoulder,rootDot+new Vector(-rel.Y,rel.X)*3);
                    editor.EndJointDrag(cancel:false);
                    var end = new RigWorkshopDocument(editor.Data);
                    var fresh = end.Animation.Clips.Single();
                    var f = end.Animation.Sample(fresh,at);
                    verify(fresh.Channels.Length == clip.Channels.Length+1 && Others(clip,1) == Others(fresh,1) &&
                        Math.Abs((Position(f,shoulder)-Position(f,1)).Length-
                        (Position(reference,shoulder)-Position(reference,1)).Length) < 1e-5,
                        "unreachable target clamps to bone radius and adds only the absent parent rotation");
                }
                RigKeyPress(editor,Key.R);
                verify(Equals(editor.MovePlane.Tag,"active"),"R returns to free drag");
            }
            finally { editor.CloseTest(); }
        }
    }
}
