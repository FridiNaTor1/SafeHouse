using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Do not share source, paths or arbitrary library names. Only entries
    // created by this workflow can be addressed again by ordinal.
    private static bool GeneratedFx(string key, string source) =>
        GuestShaderPipeline.ValidLibraryName(key) && key.StartsWith("lib/fx_",StringComparison.Ordinal)
        && source.StartsWith("vec3 studioFx_" + key[7..^5] + "(vec3 rgb, vec2 uv) {\n",StringComparison.Ordinal);

    private static object ShaderToolsContext(ProjectArchive p, JsonObject pipe)
    {
        var libs=GuestShaderPipeline.Libraries(pipe);
        var editable=libs.Where(kv => GeneratedFx(kv.Key,kv.Value)).Select((kv,i)=>i+1).ToArray();
        object? tint=null;
        if(libs.TryGetValue("lib/water.glsl",out string? water) &&
           WaterTintLinked(p,pipe) && WaterTint.Recognise(water,out var settings))
            tint=new {color=settings.Hex, strength=settings.Strength};
        return new {freeSlots=8-libs.Count, editable, tint};
    }

    // Wrap the result of the user's sfShade, including early exits. An
    // effect injected at the beginning can disappear behind a sky layer.
    // Work on original offsets so that comments and formatting survive.
    private static string WrapShaderOutput(string code, Match fn, string function, string uv)
    {
        string visible=ShaderCodeOnly(code);
        int start=fn.Index+fn.Length, end=start, depth=1;
        for (;end<visible.Length && depth>0;end++)
            depth+=visible[end]=='{'?1:visible[end]=='}'?-1:0;
        if(depth!=0) throw new InvalidDataException("Incomplete sfShade.");
        var returns=Regex.Matches(visible[start..end],@"\breturn\b([^;{}]+);",RegexOptions.NonBacktracking);
        if(returns.Count==0) throw new InvalidDataException("Missing sfShade return.");
        foreach(Match match in returns.Reverse())
        {
            Group value=match.Groups[1];
            int pos=start+value.Index;
            code=code.Insert(pos+value.Length,", "+uv+")").Insert(pos," "+function+"(");
        }
        return code;
    }

    private string AiShaderModule(ProjectArchive p, JsonObject pipe, JsonElement action)
    {
        AiProperties(action,"op","name","body","replace");
        bool replace=action.TryGetProperty("replace",out var slot);
        string key;
        if(replace)
        {
            int index=slot.GetInt32();
            var allowed=GuestShaderPipeline.Libraries(pipe).Where(kv=>GeneratedFx(kv.Key,kv.Value)).ToArray();
            if(action.TryGetProperty("name",out _) || index<1 || index>allowed.Length)
                throw AiInvalid();
            key=allowed[index-1].Key;
        }
        else
        {
            string id=action.GetProperty("name").GetString() ?? "";
            key="lib/fx_"+id+".glsl";
            if(!GuestShaderPipeline.ValidLibraryName(key) || id.Length==0 || !char.IsAsciiLetterLower(id[0]) ||
               id.Contains("__",StringComparison.Ordinal)) throw AiInvalid();
        }
        string function="studioFx_"+key[7..^5];
        string body=(action.GetProperty("body").GetString()??"").ReplaceLineEndings("\n").Trim();
        if(body.Length is < 1 or > 4096 || body.Any(c=>(c is < ' ' or > '~') && c is not '\n' and not '\t') ||
           body.IndexOfAny(['#','\\','"','\''])>=0 || body.Contains("//") || body.Contains("/*") ||
           !Regex.IsMatch(body,@"\breturn\b",RegexOptions.NonBacktracking)) throw AiInvalid();
        int depth=0;
        foreach(char ch in body)
        {
            if(ch=='{' && ++depth>8 || ch=='}' && --depth<0) throw AiInvalid();
        }
        if(depth!=0) throw AiInvalid();
        string source=$"vec3 {function}(vec3 rgb, vec2 uv) {{\n{body}\n}}\n";
        string diff;
        if(replace)
        {
            string previous=pipe["libraries"]![key]!.GetValue<string>();
            pipe["libraries"]![key]=source;
            p.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Encode(pipe));
            diff=T("Vervangen","Replace")+" · "+key+"\n"+previous+"\n"+T("Nieuw","New");
        }
        else
        {
            var module=new StudioModule(key,function,key,key,source);
            foreach(var (path,text) in PrepareShaderModule(p,module,out _,atOutput:true)) p.SetText(path,text);
            diff=T("Toevoegen en koppelen aan de uitvoer","Add and connect to output")+" · "+key;
        }
        _=GuestShaders.SectionBytes(p);
        return diff+"\n"+source;
    }

    private string AiWaterTint(ProjectArchive p,JsonObject pipe,JsonElement action)
    {
        AiProperties(action,"op","color","strength");
        int strength=action.GetProperty("strength").GetInt32();
        if(!WaterTintLinked(p,pipe) || !WaterTint.Recognise(pipe["libraries"]?["lib/water.glsl"]?.GetValue<string>()??"",out var old) ||
           strength<0 || strength>100 || !WaterTint.ReadColour(action.GetProperty("color").GetString()??"",out var colour))
            throw AiInvalid();
        var tint=new WaterTint(colour,strength);
        pipe["libraries"]!["lib/water.glsl"]=tint.Source();
        p.SetText(GuestShaders.Pipeline,GuestShaderPipeline.Encode(pipe));
        _=GuestShaders.SectionBytes(p);
        return T("Waterkleur","Water tint")+$" · {old.Hex} {old.Strength}% → {tint.Hex} {strength}%";
    }
}
