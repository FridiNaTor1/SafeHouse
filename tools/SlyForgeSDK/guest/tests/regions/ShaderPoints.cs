using SlySdk.Native;
using System.Text.Json;
using System.Text.Json.Nodes;

// Parser, archive and byte-limit regressions. No guest or renderer is started.
internal static class ShaderPoints
{
    private static void Check(bool ok,string detail)
    {
        if (!ok) throw new InvalidDataException("Shader points: "+detail);
    }

    private static void Reject(Action action)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidDataException("An invalid shader point or unfinished source was accepted.");
    }

    internal static void Verify(string root,string[] regions)
    {
        const string prefix="{\"version\":2,\"technique\":\"screen\",\"passes\":[\"lights\"],\"params\":{\"power\":1},\"points\":";
        string Graph(string rows) => prefix+rows+"}";
        const string rows="[[12,4,661,-2400,185,225,255,140,75,60],[31,4,610,-2600,100,250,70,145,250,45]]";
        var project=GuestShaders.Starter("Points","Tests");
        Check(!project.Entries.ContainsKey(GuestShaders.Pipeline),"ordinary v1 source");
        Check(!GuestShaderPipeline.Parse(GuestShaderPipeline.Defaults).ContainsKey("points"),"ordinary v2 source");
        var graph=GuestShaderPipeline.Parse(Graph(rows));
        Check(GuestShaderPipeline.Encode(graph)==Graph(rows),"compact point encoding");
        graph["technique"]="raster";
        graph["passes"]=new JsonArray("bloom");
        var inactive=GuestShaderPipeline.Encode(graph);
        Check(GuestShaderPipeline.Parse(inactive)["points"]!.ToJsonString()==rows,"inactive effects keep points");
        project.SetText(GuestShaders.Pipeline,inactive);
        string file=Path.Combine(root,"ShaderPoints.slyn");
        project.SaveChecked(file,null);
        var reopened=ProjectArchive.Load(file);
        Check(reopened.ReadText(GuestShaders.Pipeline)==inactive && reopened.Regions.SequenceEqual(regions),
              "same data in both regions");
        Check(GuestShaders.DraftSectionBytes(reopened)==GuestShaders.SectionBytes(reopened),"valid draft size");

        int[] low=[1,0,-1000000,-1000000,-1000000,10,0,0,0,1];
        int[] high=[65535,39,1000000,1000000,1000000,1200,255,255,255,200];
        for (int col=0;col<10;++col) {
            var field=GuestShaderPipeline.PointBounds(col);
            Check((field.Min,field.Max)==(low[col],high[col]),field.Field);
            foreach (int value in new[]{low[col],high[col],low[col]-1,high[col]+1}) {
                int[] row=[12,4,661,-2400,185,225,255,140,75,60];
                row[col]=value;
                string text=Graph(JsonSerializer.Serialize(new[]{row}));
                if (value<low[col] || value>high[col]) Reject(()=>GuestShaderPipeline.Parse(text));
                else Check(GuestShaderPipeline.Encode(GuestShaderPipeline.Parse(text))==text,"accepted boundary");
            }
        }
        var many=Enumerable.Range(1,129).Select(id=>new[]{id,4,1,2,-3,100,255,0,0,100});
        Check(GuestShaderPipeline.Parse(Graph(JsonSerializer.Serialize(many.Take(128))))["points"]!.AsArray().Count==128,
              "128 rows");
        Reject(()=>GuestShaderPipeline.Parse(Graph(JsonSerializer.Serialize(many))));
        foreach (var token in new[]{"-0","0.0","1e0","-1E+0","true","null","\"1\"","01","+1","4294967296"})
            Reject(()=>GuestShaderPipeline.Parse(Graph("[[1,0,"+token+",0,0,10,1,1,1,1]]")));
        foreach (var broken in new[]{"null","[1]","[[]]","[[1,0,0,0,0,10,1,1,1]]",
                     "[[1,0,0,0,0,10,1,1,1,1,1]]","[[1,0,0,0,0,10,0,0,0,1]]",
                     "[[1,0,0,0,0,10,1,1,1,1],[1,1,0,0,0,10,1,1,1,1]]"})
            Reject(()=>GuestShaderPipeline.Parse(Graph(broken)));
        Reject(()=>GuestShaderPipeline.Parse(prefix+"[],\"poi\\u006ets\":[]}"));

        // The size indicator may count an unfinished library. Neither the
        // actual package path nor malformed point data can use that exception.
        graph["libraries"]=new JsonObject();
        project.SetText(GuestShaders.Pipeline,GuestShaderPipeline.Encode(graph));
        project.SetText(GuestShaders.Common,"#include \"lib/missing.glsl\"\n");
        Check(GuestShaders.DraftSectionBytes(project)>0,"count unfinished source");
        Reject(()=>GuestShaders.SectionBytes(project));
        project.SetText(GuestShaders.Pipeline,Graph("[[1,0,-0,0,0,10,1,1,1,1]]"));
        Reject(()=>GuestShaders.DraftSectionBytes(project));
        Console.WriteLine("PASS Shader point boundaries, strict integers, region-independent save and draft");
    }
}
