using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class GuestDashboard
{
    internal static (string Provider, string Consumer) Create(string folder, string original)
    {
        if (Directory.Exists(folder) || File.Exists(folder))
            throw new IOException("Choose a new folder for the two projects.");
        string Sample(string name) => File.ReadAllText(Path.Combine(GuestWorkspace.Kit,"samples","dashboard",name));
        var provider = GuestWorkspace.Create(Path.Combine(folder,"Jetpack","Jetpack.slyn"), "jetpack", original);
        var jet = ProjectArchive.Load(provider);
        var workspace = GuestWorkspace.Load(jet,provider);
        var manifest = JsonNode.Parse(jet.ReadText(GuestWorkspace.Manifest))!.AsObject();
        manifest["permissions"]!.AsArray().Add("services.provide");
        var format = new JsonSerializerOptions { WriteIndented = true };
        jet.SetText(GuestWorkspace.Manifest,manifest.ToJsonString(format)+"\n");
        jet.SetText("include/telemetry.hpp", Sample("telemetry.hpp"));
        jet.SetText("src/main.cpp", "#include \"telemetry.hpp\"\n" + jet.ReadText("src/main.cpp"));
        workspace.Save(jet,provider);

        var consumer = GuestWorkspace.Create(Path.Combine(folder,"Dashboard","Dashboard.slyn"));
        var hud = ProjectArchive.Load(consumer);
        workspace = GuestWorkspace.Load(hud,consumer);
        hud.Manifest["regions"] = jet.Manifest["regions"]!.DeepClone();
        var caller = JsonNode.Parse(hud.ReadText(GuestWorkspace.Manifest))!.AsObject();
        var id = manifest["id"]!.ToString();
        caller["dependencies"] = new JsonArray(new JsonObject { ["id"]=id, ["version"]=">="+jet.Version });
        caller["permissions"]!.AsArray().Add("services.call."+id);
        hud.SetText(GuestWorkspace.Manifest,caller.ToJsonString(format)+"\n");
        foreach (var file in new[] {"src/main.cpp","include/message.hpp","src/message.cpp"})
            hud.SetText(file,Sample(file));
        workspace.Save(hud,consumer);
        return (provider,consumer);
    }
}
