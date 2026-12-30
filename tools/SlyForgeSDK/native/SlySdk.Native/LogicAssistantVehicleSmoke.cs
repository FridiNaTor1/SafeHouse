#if !SLY_REVIEW
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Called with the saved beacon project still open. Keep it byte-for-byte
    // intact while checking the actual assistant route and its nested review.
    private void SmokeAssistantVehicles(LogicStudioWindow editor, string output, string prefix, Action<string> step)
    {
        const string model = """
            {"op":"logic.model","id":"comet","name":"Comet","x":-185,"y":325,"parts":[
              {"shape":"loft","name":"Shell","position":[0,0,0],"color":"#197670",
               "sections":[[-1.5,0.42,0.08,0.29,0.51],[-1,0.59,0,0.36,0.62],[0.83,0.6,0,0.31,0.64],[1.5,0.45,0.08,0.2,0.51]]},
              {"shape":"wedge","name":"Fairing","position":[0,0.31,0.79],"size":[1.02,0.28,0.57],"rotation":[0,180,0],"color":"#215C78"},
              {"shape":"box","name":"Stripe","position":[0,0.35,-1],"size":[0.09,0.04,0.44],"color":"#EAC147"}
            ]}
            """;
        var root=Directory.CreateDirectory(Path.Combine(output,prefix+"vehicle-check")).FullName;
        var before=editor.Document.Encode();
        void Check(bool success,string detail)
        {
            if (!success) throw new InvalidDataException("Assistant vehicle · "+detail);
            step("vehicle · "+detail);
        }
        StudioWalk Plan(string actions)
        {
            var c=StudioContext();
            var json="{\"revision\":\""+c.Revision+"\",\"summary\":\"Vehicle\",\"actions\":["+actions+"]}";
            return c.Preview(json).Walk ?? throw new InvalidDataException("Expected vehicle steps.");
        }
        void Reject(string actions)
        {
            try { Plan(actions); }
            catch (StudioAiException) { return; }
            throw new InvalidDataException("Invalid vehicle plan accepted.");
        }
        string Command(string spec) => "{\"op\":\"logic.vehicle\",\"id\":\"comet\","+spec+"}";
        Reject(model.Replace("0.29,0.51","0.01,0.51",StringComparison.Ordinal));
        Reject(model.Replace("\"Shell\"","\"../unsafe\"",StringComparison.Ordinal));
        Reject(model+","+Command("\"chassis\":\"car\",\"speedKmh\":181"));
        Reject(model+","+Command("\"chassis\":\"jetpack\",\"speedKmh\":40"));
        Reject(model+","+Command("\"chassis\":\"skateboard\""));
        Reject(model+","+Command("\"chassis\":\"car\"")+",{\"op\":\"logic.validate\"}");
        Check(editor.Document.Encode().SequenceEqual(before),"invalid plans and unsupported controllers leave the graph alone");
        var add=Plan(model+",{\"op\":\"logic.validate\"}");
        add.Start();
        add.Prepare(0).Run();
        add.Prepare(1).Run();
        editor.UpdateLayout();
        var built=editor.Document.Encode();
        Check(editor.Document.Hud!=null && editor.Document.Nodes.Count==3 && editor.Document.Wires.Count==2 &&
            editor.Document.Objects.Any(o=>o.Id=="comet") && !editor.Document.Problems(editor.AssistantDutch).Any(),
            "editable shell, trigger, score and HUD coexist");
        var snapshot=Path.Combine(root,"Model.slyn");
        LogicProject.Save(snapshot,editor.Document,editor.AssistantDutch);
        Check(LogicProject.Read(snapshot,editor.AssistantDutch).Document.Encode().SequenceEqual(built),"model and graph round trip");
        foreach (string kind in new[] {"car","truck","jetpack"})
        {
            bool jet=kind=="jetpack";
            var vehicle=Plan(Command($"\"chassis\":\"{kind}\","+(jet
                ? "\"fuelCapacity\":125,\"liftAcceleration\":1575" : "\"fit\":\"body\",\"speedKmh\":45,\"brakeMps2\":20.5")));
            vehicle.Start();
            var show=vehicle.Prepare(0);
            var visit=Dispatcher.InvokeAsync(() =>
            {
                var window=editor.OwnedWindows.OfType<LogicVehicleWindow>().Single();
                try
                {
                    window.SetFolder(root);
                    window.ProjectName.Text=kind;
                    window.Width=window.MinWidth;
                    window.Height=470;
                    window.UpdateLayout();
                    Check(window.Create.IsEnabled && window.Vehicle.Content!=null && window.Chassis.SelectedIndex==
                        (jet ? 2 : kind=="truck" ? 1 : 0) && window.Scroll.ExtentWidth<=window.Scroll.ViewportWidth+1,
                        kind+" · compact review "+window.Problem.Text);
                    var archive=window.MakeProject();
                    var body=archive.Entries[ObjectSamples.Model(archive)];
                    var draft=ModelBuilderDocument.Read(archive.Entries[jet ? "data/ModelBuilder/attachment.json" : LogicVehicle.Draft]);
                    Check(draft.BuildGlb().SequenceEqual(body) && draft.Parts.Count(p=>p.Name.StartsWith("custom_",StringComparison.Ordinal))>=1 &&
                        archive.ReadText("include/model_parts.hpp").Contains("node_actuator") &&
                        archive.Regions.SequenceEqual(["Europe","USA"]),kind+" · model, actuator and regions");
                    string config=jet ? archive.Entries.Keys.Single(n=>n.EndsWith("/ability.json",StringComparison.Ordinal)) : LogicVehicle.Config;
                    var data=ModValueForm.ReadObject(archive.ReadText(config));
                    Check(jet ? data["liftAcceleration"]!.GetValue<double>()==1575 && data["fuelCapacity"]!.GetValue<double>()==125 :
                        data["vehicles"]![0]!["drive"]!["speedKmh"]!.GetValue<double>()==45 &&
                        data["vehicles"]![0]!["drive"]!["brakeMps2"]!.GetValue<double>()==20.5,kind+" · controller values");
                    // QA checkout only. Cancelling the modal must not create its own destination.
                    GuestWorkspace.CreateRecovered(archive,Path.Combine(root,"qa-"+kind,kind+".slyn"));
                }
                finally { if(window.IsVisible) window.DialogResult=false; }
            },DispatcherPriority.ApplicationIdle);
            show.Run();
            if(visit.Status==DispatcherOperationStatus.Pending) {visit.Abort();throw new InvalidDataException("Missing vehicle review.");}
            visit.Task.GetAwaiter().GetResult();
            Check(!Directory.Exists(Path.Combine(root,kind)) && editor.Document.Encode().SequenceEqual(built),
                kind+" · cancel preserves source");
        }
        editor.Undo.RaiseEvent(new RoutedEventArgs(Button.ClickEvent,editor.Undo));
        Check(editor.Document.Encode().SequenceEqual(before),"undo restores original graph and assets");
    }
}
#endif
