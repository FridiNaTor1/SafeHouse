using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Project data is never a prompt. Only numeric editor values and allowlisted
    // mode IDs cross this boundary. In particular, omit shaders, LUTs, user paths,
    // free-form labels, asset bytes, game captures and the full project manifest.
    private object AiShaderContext(ProjectArchive p)
    {
        var fragment = p.ReadText(GuestShaders.Fragment);
        var bound = ShaderCatalog.Read(fragment);
        var looks = ShaderCatalog.Params.Where(f => bound.ContainsKey(f.Id))
            .ToDictionary(f => f.Id, f => new[]{bound[f.Id], f.Min, f.Max});
        if (ShaderStrength.Read(p.ReadText(GuestWorkspace.Manifest)) is { } strength)
            looks["intensity"] = [strength.Value, 0, 1];
        if (!HasPipeline(p)) return new { version = 1, looks };
        var pipe = GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline));
        var effective = GuestShaderPipeline.Values(pipe);
        var table = new JsonObject();
        foreach (var item in PipelineSchema["params"]!.AsArray().OfType<JsonObject>())
        {
            var id = item["id"]!.GetValue<string>();
            if (id == GuestShaderLut.MixKey && !pipe.ContainsKey("lut")) continue;
            var spec = new JsonArray(effective[id], item["min"]!.DeepClone(), item["max"]!.DeepClone(),
                item["group"]!.GetValue<string>());
            if (item["choices"] is JsonArray choices)
                spec.Add(new JsonArray(choices.Select(c => c?["en"]?.DeepClone()).ToArray()));
            table[id] = spec;
        }
        static string[] IDs(string group) => PipelineSchema[group]!.AsArray()
            .Select(t => t!["id"]!.GetValue<string>()).ToArray();
        return new { version = 2, looks, table, passes = PassIds(pipe), technique = pipe["technique"],
            debug = pipe["debug"], tools=ShaderToolsContext(p,pipe), availablePasses = IDs("passes"), techniques = IDs("techniques"),
            debugModes = IDs("debug"), points = pipe["points"] ?? new JsonArray() };
    }

    private const string AiShaderInstructions = """
        You can edit the shader project in memory. Use the actual IDs from context.
        looks and table give [current, inclusiveMinimum, inclusiveMaximum, optionalGroup, optionalIntegerChoices].
        For shader v1 and v2 use {"op":"shader.look","values":{"intensity":0.85}}. Only edit listed looks. Intensity uses 0.05 steps (0, 0.05, ..., 1).
        For v2 use {"op":"shader.pipeline","values":{"waterRain":0.4}} to edit table fields.
        Optional pipeline fields: passes (complete ordered list including retained passes, look only first),
        technique (ID), debug (ID). Preserve unrequested settings, passes, techniques and lights.
        Include the relevant pass for an effect. Integer choices start at zero. No extrapolation.
        {"op":"shader.point","row":[id,world,x,y,z,radius,red,green,blue,power]} inserts/replaces one row.
        Integers only. ID 1..65535, world 0..39, XYZ cm -1000000..1000000, radius cm 10..1200,
        RGB bytes 0..255 not black, power 1..200. Use real coordinates provided by the creator.
        {"op":"shader.removePoint","id":123} deletes a known ID only when asked.
        Never provide filesystem paths or script commands. Only shader.module can contain code.
        For v2, tools.tint when present supports {"op":"shader.waterTint","color":"#12A7B2","strength":72}
        (0..100, 0 resets the Laguna water tint, including streams). For original procedural GLSL use
        {"op":"shader.module","name":"lagoon","body":"float wet = sfWaterMask(uv);\nreturn mix(rgb, rgb * vec3(0.8, 1.04, 1.12), wet * 0.6);"}.
        Provide only the ASCII function body up to 4096 characters. Studio creates a library and applies it to
        the output of the look pass. If missing, enable look first. Use a fresh name [a-z][a-z0-9_]{0,28}
        without double underscores. One new module uses one of tools.freeSlots. To replace a generated effect
        only when explicitly requested, omit name, supply replace (1-based number from tools.editable) and body.
        Never overwrite other modules. Do replacements before additions. The input is vec3 rgb and vec2 uv.
        Return vec3, preserve untargeted pixels. Float time is in seconds.
        In projects with // SlyForge: scene-weather 1 in post.frag, sfSceneWeather() returns
        vec2(signed precipitation, lightning). Positive is rain and negative is snow. Use scalar/vector GLSL math,
        local variables and if blocks, no comments, globals, directives, texture samplers or arbitrary functions.
        For water use float sfWaterMask(uv), vec2 sfWaterUV(uv) and for sky float sfSkyMask(uv), vec2 sfSkyUV(uv).
        Make procedural clouds, stars and waves with sin, cos, fract, dot, mix and smoothstep. Optional
        sfWaterImage(vec2) and sfSkyImage(vec2) require sfHasWater() or sfHasSky() respectively, both floats.
        Never say a source was compiled or an image generated.
        """;

    private string AiShaderAction(ProjectArchive p, string op, JsonElement action)
    {
        static string F(double value) => value.ToString("0.########", CultureInfo.InvariantCulture);
        var review = new List<string>();
        var invalid = T("Controleer de shaderwaarden.", "Check the shader values.");
        if (op == "shader.look")
        {
            AiProperties(action, "op", "values");
            string manifest = p.ReadText(GuestWorkspace.Manifest);
            string fragment = p.ReadText(GuestShaders.Fragment);
            string startFragment = fragment, startManifest = manifest;
            foreach (var prop in action.GetProperty("values").EnumerateObject())
            {
                double next = prop.Value.GetDouble();
                if (prop.Name == "intensity" && ShaderStrength.Read(manifest) is { } s)
                {
                    if (next is < 0 or > 1 || !double.IsFinite(next) ||
                        Math.Abs(next * 20 - Math.Round(next * 20)) > 1e-6)
                        throw new StudioAiException(T("Gebruik voor sterkte stappen van 5%, van 0% tot 100%.",
                            "Use intensity steps of 5% from 0% to 100%."), "shader.look intensity must be a multiple of 0.05 from 0 to 1.");
                    manifest = s.Set(manifest, next);
                    review.Add(T("Sterkte", "Strength") + "  " + F(s.Value * 100) + "% → " + F(next * 100) + "%");
                }
                else
                {
                    var setting = ShaderCatalog.Params.Single(s => s.Id == prop.Name);
                    var last = ShaderCatalog.Read(fragment)[prop.Name];
                    fragment = ShaderCatalog.Set(fragment, prop.Name, next);
                    review.Add(T(setting.Nl, setting.En) + "  " + F(last) + " → " + F(next));
                }
            }
            if (manifest != startManifest) p.SetText(GuestWorkspace.Manifest, manifest);
            if (fragment != startFragment) p.SetText(GuestShaders.Fragment, fragment);
        }
        else
        {
            if (!HasPipeline(p)) throw new InvalidDataException(invalid);
            var pipe = GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline));
            if(op=="shader.module") return AiShaderModule(p,pipe,action);
            if(op=="shader.waterTint") return AiWaterTint(p,pipe,action);
            if (op == "shader.pipeline")
            {
                AiProperties(action,"op","values","passes","technique","debug");
                if (action.TryGetProperty("values",out var values))
                {
                    var currentValues = GuestShaderPipeline.Values(pipe);
                    foreach (var prop in values.EnumerateObject())
                    {
                        var id = prop.Name;
                        if (!currentValues.TryGetValue(id, out var old) ||
                            (id == GuestShaderLut.MixKey && !pipe.ContainsKey("lut")))
                            throw new InvalidDataException(invalid);
                        var field = PipelineSchema["params"]!.AsArray().Single(x => x!["id"]!.GetValue<string>() == id)!;
                        var next = prop.Value.GetDouble();
                        if (!double.IsFinite(next)) throw new InvalidDataException(invalid);
                        pipe["params"]![id] = next;
                        review.Add(PipelineLabel(field) + "  " + F(old) + " → " + F(next));
                    }
                }
                foreach (string key in new[]{"passes","technique","debug"})
                {
                    if (!action.TryGetProperty(key, out var change)) continue;
                    static string Read(JsonObject root,string key) =>
                        key == "passes" ? string.Join(" · ",PassIds(root)) : root[key]!.GetValue<string>();
                    var before = Read(pipe,key);
                    pipe[key] = JsonNode.Parse(change.GetRawText());
                    var after = Read(pipe,key);
                    if (after != before) review.Add(key + "  " + before + " → " + after);
                }
            }
            else if (op is "shader.point" or "shader.removePoint")
            {
                bool drop = op == "shader.removePoint";
                AiProperties(action,"op",drop ? "id" : "row");
                var points = pipe["points"]?.AsArray() ?? new JsonArray();
                var row = drop ? null : JsonNode.Parse(action.GetProperty("row").GetRawText())!.AsArray();
                var id = drop ? action.GetProperty("id").GetInt32() : row![0]!.GetValue<int>();
                var item = points.FirstOrDefault(x => x![0]!.GetValue<int>() == id);
                string before = item?.ToJsonString() ?? "—";
                if (drop)
                {
                    if (item == null) throw new InvalidDataException(invalid);
                    points.Remove(item);
                }
                else if (item != null) points[points.IndexOf(item)] = row;
                else points.Add(row);
                if (points.Count == 0) pipe.Remove("points");
                else if (pipe["points"] == null) pipe["points"] = points;
                review.Add(T("Lichtpunt ", "Light ") + id + "  " + before + " → " + (row?.ToJsonString() ?? "—"));
            }
            else throw new InvalidDataException(invalid);
            // The identical validator is used by the editor and export, including
            // discrete ranges, light uniqueness and the maximum encoded size.
            p.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Encode(pipe));
        }
        if (review.Count == 0) throw new InvalidDataException(invalid);
        return string.Join("\n", review);
    }
}
