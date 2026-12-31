using System.IO;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Data-only companion to platform/shader_libraries.h. Only the native host
// rewrites the checked source and passes it to the GLSL compiler. A successful
// check here never implies successful GPU compilation or a valid render.
internal static class GuestShaderLibraries
{
    internal readonly record struct Cost(int Work=0,int Reads=0,int Loops=0,int Calls=0);
    internal sealed record Report(Cost Guest,Cost Total);
    private static readonly Cost GuestCap = new(8192,64,128,256);
    private static readonly Cost TotalCap = new(16384,480,128,256);
    private readonly record struct Site(string File,int Line=1,int Column=1)
    {
        internal InvalidDataException Error(string reason) => new($"{File}:{Line}:{Column}: {reason}");
    }
    private readonly record struct Token(string Text,Site Where);
    private static readonly Site Pipeline = new(GuestShaders.Pipeline);

    private static void Charge(ref Cost sum, Cost amount, int multiplier, Site site, bool host=false)
    {
        var cap=host ? TotalCap : GuestCap;
        int Increment(int old,int unit,int ceiling,string message)
        {
            if (unit!=0 && multiplier>(ceiling-old)/unit) throw site.Error(message);
            return old+unit*multiplier;
        }
        int reads=Increment(sum.Reads,amount.Reads,cap.Reads,host ? "Combined graph texture budget exceeded." : "Guest texture budget exceeded.");
        int loops=Increment(sum.Loops,amount.Loops,cap.Loops,"Loop iteration budget exceeded.");
        int calls=Increment(sum.Calls,amount.Calls,cap.Calls,"Function call budget exceeded.");
        int work=Increment(sum.Work,amount.Work,cap.Work,host ? "Combined graph work budget exceeded." : "Guest work budget exceeded.");
        sum=new(work,reads,loops,calls);
    }

    private static bool Alpha(char c) => char.IsAsciiLetter(c) || c=='_';
    private static bool Digit(char c) => char.IsAsciiDigit(c);
    private static bool Blank(char c) => c is ' ' or '\t';
    private static bool TypeName(string text) => text is "int" or "float" or "vec2" or "vec3" or "vec4" or "bool";
    private static bool Builtin(string text) => TypeName(text) || text is
        "min" or "max" or "mix" or "step" or "smoothstep" or "clamp" or "abs" or "sign" or "sin" or "cos" or
        "tan" or "asin" or "acos" or "atan" or "sqrt" or "inversesqrt" or "exp" or "exp2" or "log" or "log2" or "pow" or
        "round" or "floor" or "ceil" or "fract" or "mod" or "normalize" or "length" or "distance" or "dot" or "reflect" or
        "refract" or "cross" or "radians" or "degrees";
    private static readonly Dictionary<string,Cost> Helpers = new(StringComparer.Ordinal) {
        ["sfSample"]=new(1,1), ["sfDepth"]=new(1,1), ["sfWorld"]=new(8,1), ["sfNormalAt"]=new(32,4),
        ["sfLightCount"]=new(1), ["sfLightCapacity"]=new(1), ["sfLampCount"]=new(1), ["sfSceneWeather"]=new(1),
        ["sfLampPos"]=new(2), ["sfLampColor"]=new(2), ["sfIrradiance"]=new(1024,54),
        ["sfSkyMask"]=new(16,1), ["sfWaterMask"]=new(16,1),
        ["sfSkyUV"]=new(16,1), ["sfWaterUV"]=new(16,1),
        ["sfSkyImage"]=new(2,1), ["sfWaterImage"]=new(2,1),
        ["sfHasSky"]=new(1), ["sfHasWater"]=new(1)
    };
    private static readonly string[] ReservedPrefixes = [
        "gl_","cane","Cane","sfBound","SF_","texture","texelFetch","image","sampler","atomic","subpass"];
    private static bool SafeName(string text)
    {
        if (text.Length==0 || !Alpha(text[0]) || text.Contains("__",StringComparison.Ordinal) ||
            Builtin(text) || Helpers.ContainsKey(text)) return false;
        foreach (var prefix in ReservedPrefixes)
            if (text.StartsWith(prefix,StringComparison.Ordinal)) return false;
        return text is not ("main" or "pixel" or "time" or "surface" or "camera" or "clipToWorld" or "vertexUV" or
            "frameData" or "fragOutput" or "sceneTexture" or "depthTexture" or "colorIndex" or "depthIndex" or "indices" or
            "sfLoopLimit" or "true" or "false" or "if" or "else" or "switch" or "case" or "discard" or "for" or "while" or
            "do" or "return" or "break" or "continue" or "struct" or "in" or "out" or "inout" or "uniform" or "layout" or
            "buffer" or "shared" or "asm" or "const" or "attribute" or "varying");
    }

    private static (List<Token> Includes,List<Token> Tokens) Scan(string file,string raw)
    {
        string s=raw.Replace("\r\n","\n",StringComparison.Ordinal).Replace('\r','\n');
        List<Token> includes=[], tokens=[];
        int i=0, start=0, line=1;
        Site Location() => new(file,line,i-start+1);
        char Peek() => i<s.Length ? s[i] : '\0';
        void Require(bool ok,string why) { if (!ok) throw Location().Error(why); }
        void Skip() { if (s[i++]=='\n') { start=i; ++line; } }
        bool Is(string part) => s.AsSpan(i).StartsWith(part,StringComparison.Ordinal);
        while(i<s.Length) {
            if (Blank(Peek()) || Peek()=='\n') { Skip(); continue; }
            if (Is("//")) { while(i<s.Length && Peek()!='\n') Skip(); continue; }
            if (Is("/*")) {
                int end=s.IndexOf("*/",i+2,StringComparison.Ordinal);
                Require(end>=0,"Unclosed comment.");
                while (i<end+2) Skip();
                continue;
            }
            var at=Location();
            if (Peek()=='#') {
                Require(tokens.Count==0 && s.AsSpan(start,i-start).IndexOfAnyExcept(' ','\t')<0,
                        "Put each include on its own line before code.");
                Require(Is("#include"),"#include is the only directive.");
                i+=8;
                Require(Blank(Peek()),"Expected a space after #include.");
                while (Blank(Peek())) ++i;
                Require(Peek()=='"',"Use a double-quoted library name.");
                int nameStart=++i;
                while (i<s.Length && Peek()!='"' && Peek()!='\n') ++i;
                string name=s[nameStart..i];
                Require(Peek()=='"' && GuestShaderPipeline.ValidLibraryName(name),"Expected lib/name.glsl.");
                ++i;
                while (Blank(Peek())) ++i;
                Require(i==s.Length || Peek()=='\n',"Nothing may follow an include.");
                includes.Add(new(name,at));
                continue;
            }
            int first=i;
            if (Alpha(Peek())) {
                while (Alpha(Peek()) || Digit(Peek())) ++i;
                Require(i-first<=64,"Identifier exceeds 64 characters.");
            } else if (Digit(Peek()) || (Peek()=='.' && i+1<s.Length && Digit(s[i+1]))) {
                while (Digit(Peek())) ++i;
                if (Peek()=='.') { ++i; while(Digit(Peek())) ++i; }
                if (Peek() is 'e' or 'E') {
                    ++i;
                    if (Peek() is '-' or '+') ++i;
                    Require(Digit(Peek()),"Malformed exponent.");
                    while (Digit(Peek())) ++i;
                }
                Require(!Alpha(Peek()) && Peek()!='.' && i-first<=32,"Malformed decimal literal.");
            } else {
                Require(".()[]{};,+-*/%?:=!&|<>".Contains(Peek()),"Unsupported character.");
                bool pair=i+1<s.Length && s.Substring(i,2) is
                    "++" or "--" or "+=" or "-=" or "*=" or "/=" or "==" or "!=" or "&&" or "||" or "<=" or ">=";
                i+=pair?2:1;
            }
            tokens.Add(new(s[first..i],at));
        }
        tokens.Add(new("",Location()));
        return (includes,tokens);
    }

    private sealed class Project(SortedDictionary<string,string> libraries)
    {
        internal readonly SortedDictionary<string,string> Libraries=libraries;
        internal readonly HashSet<string> Used=new(StringComparer.Ordinal);
        internal int Scalars;
        internal Cost Guest;
    }
    private sealed class Function(Site site)
    {
        internal readonly Site Site=site;
        internal readonly List<(Token Name,int Count)> Calls=[];
        internal Cost Direct,Total;
        internal int Mark,Depth;
    }
    private readonly record struct Variable(bool Writable=false,int Size=0,int Bound=0);

    private sealed class Stage(Project project,bool vertex)
    {
        private readonly HashSet<string> active=new(StringComparer.Ordinal),included=new(StringComparer.Ordinal);
        private readonly SortedDictionary<string,Function> functions=new(StringComparer.Ordinal);
        private readonly List<Dictionary<string,Variable>> scopes=[new(StringComparer.Ordinal)];
        private Function? function;
        private int weight=1, depth, cursor;
        private List<Token> tokens=[];
        private Token Current => tokens[cursor];
        private string Next => Current.Text;

        private void Require(bool ok,string why) { if (!ok) throw Current.Where.Error(why); }
        private void Count(Cost extra)
        {
            if (function!=null) Charge(ref function.Direct,extra,weight,Current.Where);
            else Charge(ref project.Guest,extra,weight,Current.Where);
        }
        private Token Take()
        {
            Require(Next.Length!=0,"Unexpected end of shader.");
            Count(new(1));
            return tokens[cursor++];
        }
        private void Expect(string part)
        {
            if (Next!=part) throw Current.Where.Error($"Expected '{part}'.");
            Take();
        }
        private bool Accept(string part) { if (Next!=part) return false; Take(); return true; }
        private Variable? Find(string key)
        {
            for(int i=scopes.Count-1;i>=0;--i)
                if(scopes[i].TryGetValue(key,out var v)) return v;
            return null;
        }
        private string Declare(Variable value=default)
        {
            Require(SafeName(Next) && Find(Next)==null && !functions.ContainsKey(Next),
                    "Use a fresh non-reserved variable name.");
            string name=Take().Text;
            scopes[^1].Add(name,value);
            return name;
        }
        private int Natural(int max,bool allowZero=false)
        {
            var text=Next;
            Require(text.Length is 1 or 2 && (text.Length==1 || text[0]!='0') && text.All(Digit),
                    "Use a decimal integer literal.");
            int n=(text[^1]-'0')+(text.Length==2?10*(text[0]-'0'):0);
            Require(n<=max && (n!=0 || allowZero),"Array index or literal bound out of range.");
            Take();
            return n;
        }
        private void Swizzle()
        {
            if (!Accept(".")) return;
            Require(Next.Length is >=1 and <=4 &&
                    (Next.AsSpan().IndexOfAnyExcept("xyzw")<0 || Next.AsSpan().IndexOfAnyExcept("rgba")<0 ||
                     Next.AsSpan().IndexOfAnyExcept("stpq")<0),"Invalid vector component.");
            Take();
        }
        private void Access(bool writing)
        {
            var v=Find(Next) ?? throw Current.Where.Error("Unknown variable or reserved host resource.");
            Require(!writing || v.Writable,"Loop indices and constants are read-only.");
            Take();
            if (v.Size!=0) {
                Expect("[");
                if (Find(Next) is Variable index) {
                    Require(index.Bound!=0 && index.Bound<=v.Size,"Use a loop index bounded by the array length.");
                    Take();
                } else Natural(v.Size-1,true);
                Expect("]");
            }
            Require(Next!="[","Only one-dimensional fixed arrays may be indexed.");
            Swizzle();
        }
        private void Call()
        {
            var key=Take();
            Count(new(Calls:1));
            if (Helpers.TryGetValue(key.Text,out var cost)) {
                if (vertex) throw key.Where.Error("Sampling and lighting helpers require the fragment stage.");
                Count(cost);
            } else if (!Builtin(key.Text)) {
                if (!SafeName(key.Text) || Find(key.Text)!=null) throw key.Where.Error("Unsupported function or host binding.");
                function!.Calls.Add((key,weight));
            }
            Expect("(");
            int arguments=0;
            if (!Accept(")")) {
                do { Expression(); ++arguments; } while(Accept(","));
                Expect(")");
            }
            if (key.Text is "sfHasSky" or "sfHasWater" or "sfSceneWeather") {
                if (arguments!=0) throw key.Where.Error(key.Text+" takes no arguments.");
            } else if (key.Text is "sfSkyMask" or "sfWaterMask" or "sfSkyUV" or "sfWaterUV" or "sfSkyImage" or "sfWaterImage") {
                if (arguments!=1) throw key.Where.Error(key.Text+" requires one UV argument.");
            }
            Swizzle();
        }
        private void Atom()
        {
            if (Next is "!" or "-" or "+") Take();
            Require(Next.Length!=0,"Missing expression.");
            if (Accept("(")) { Expression(); Expect(")"); Swizzle(); }
            else if (Digit(Next[0]) || (Next[0]=='.' && Next.Length>1) || Next is "true" or "false") Take();
            else if (Alpha(Next[0]) && tokens[cursor+1].Text=="(") Call();
            else if (!vertex && Next is "pixel" or "time") { Take(); Swizzle(); }
            else Access(false);
        }
        private void Expression()
        {
            Require(++depth<=32,"Expression nesting exceeds 32.");
            Atom();
            while(Next is "+" or "-" or "*" or "/" or "%" or "==" or "!=" or "&&" or "||" or "<" or "<=" or ">" or ">=") {
                Take(); Atom();
            }
            if(Accept("?")) { Expression(); Expect(":"); Expression(); }
            --depth;
        }
        private void Local()
        {
            var kind=Take().Text;
            var name=Declare(new(true));
            if (Accept("[")) {
                Require(kind!="bool","Unsupported array element type.");
                var size=Natural(16);
                int lanes=kind.StartsWith("vec",StringComparison.Ordinal) ? kind[^1]-'0' : 1;
                project.Scalars+=lanes*size;
                Require(project.Scalars<=256,"At most 256 array scalars per shader program.");
                scopes[^1][name]=new(true,size);
                Count(new(lanes*size));
                Expect("]");
                Require(Next==";","Use one array declaration per statement without an initializer.");
            } else { Expect("="); Expression(); }
            Expect(";");
        }
        private void Block()
        {
            Require(scopes.Count<=16,"Block nesting exceeds 16.");
            Expect("{");
            scopes.Add(new(StringComparer.Ordinal));
            while(!Accept("}")) Statement();
            scopes.RemoveAt(scopes.Count-1);
        }
        private void Loop()
        {
            Take();
            Expect("("); Expect("int");
            scopes.Add(new(StringComparer.Ordinal));
            string name=Declare();
            Expect("="); Expect("0"); Expect(";");
            Expect(name); Expect("<");
            var count=Natural(8);
            Expect(";");
            if (Accept("++")) Expect(name);
            else { Expect(name); Expect("++"); }
            Expect(")"); Expect("{");
            Require(scopes.Count<=16,"Block nesting exceeds 16.");
            Count(new(4*count,Loops:count));
            scopes[^1][name]=new(Bound:count);
            weight*=count;
            while(!Accept("}")) Statement();
            weight/=count;
            scopes.RemoveAt(scopes.Count-1);
        }
        private void Statement()
        {
            Require(Next.Length!=0,"Unclosed function or block.");
            if (Next=="for") Loop();
            else if (Accept("if")) {
                Expect("("); Expression(); Expect(")"); Block();
                if (Accept("else")) Block();
            } else if (Accept("return")) { Expression(); Expect(";"); }
            else if (TypeName(Next)) Local();
            else {
                Access(true);
                Require(Next is "=" or "+=" or "-=" or "*=" or "/=","Expected an assignment.");
                Take(); Expression(); Expect(";");
            }
        }
        private void Global()
        {
            if (Accept("const")) {
                Require(Next is "int" or "float","Only global scalar constants are allowed.");
                Take(); Declare(); Expect("="); Accept("-");
                Require(Next.Length!=0 && (Digit(Next[0]) || (Next[0]=='.' && Next.Length>1)),
                        "Use a numeric literal for global constants.");
                Take(); Expect(";");
                return;
            }
            Require(TypeName(Next),"Expected a function or constant declaration.");
            var result=Take().Text;
            Require(SafeName(Next) && !functions.ContainsKey(Next) && Find(Next)==null,
                    "Reserved name, duplicate function or overload.");
            Require(functions.Count<64,"At most 64 functions per stage.");
            var name=Take();
            function=new(name.Where);
            functions.Add(name.Text,function);
            Expect("(");
            scopes.Add(new(StringComparer.Ordinal));
            List<string> args=[];
            if(!Accept(")")) {
                do {
                    Require(TypeName(Next) && args.Count<8,"Expected up to eight scalar or vector parameters.");
                    args.Add(Take().Text);
                    Declare(new(true));
                } while(Accept(","));
                Expect(")");
            }
            if (name.Text=="sfVertex")
                Require(vertex && name.Where.File==GuestShaders.Vertex && result=="vec2" && args is ["vec2"],
                        "Expected vec2 sfVertex(vec2 uv) in screen.vert.");
            if (name.Text=="sfShade")
                Require(!vertex && name.Where.File==GuestShaders.Fragment && result=="vec3" && args is ["vec3","vec2"],
                        "Expected vec3 sfShade(vec3 rgb,vec2 uv) in post.frag.");
            Block();
            scopes.RemoveAt(scopes.Count-1);
            function=null;
        }
        private void Parse(string file,string raw,Site from)
        {
            if (!active.Add(file)) throw from.Error("Library include cycle.");
            if (!included.Add(file)) throw from.Error("Library included twice in the same stage.");
            if (active.Count>5) throw from.Error("Use at most four nested library levels.");
            var scanned=Scan(file,raw);
            foreach (var inc in scanned.Includes) {
                if (!project.Libraries.TryGetValue(inc.Text,out string? lib))
                    throw inc.Where.Error("Unknown project library "+inc.Text);
                project.Used.Add(inc.Text);
                Parse(inc.Text,lib,inc.Where);
            }
            active.Remove(file);
            tokens=scanned.Tokens;
            cursor=0;
            while(Next.Length!=0) Global();
        }
        private Cost Evaluate(string name,Site start,int down=1)
        {
            if (!functions.TryGetValue(name,out var fn)) throw start.Error("Unknown or missing function "+name);
            if (fn.Mark==1) throw start.Error("Recursive function "+name);
            if (down>16 || (fn.Mark==2 && down+fn.Depth-1>16)) throw start.Error("Function call chain exceeds 16.");
            if (fn.Mark==2) return fn.Total;
            fn.Mark=1;
            fn.Depth=1;
            fn.Total=fn.Direct;
            foreach(var (key,count) in fn.Calls) {
                var child=Evaluate(key.Text,key.Where,down+1);
                Charge(ref fn.Total,child,count,key.Where);
                fn.Depth=Math.Max(fn.Depth,1+functions[key.Text].Depth);
            }
            fn.Mark=2;
            return fn.Total;
        }
        internal void Build(IReadOnlyDictionary<string,string> files)
        {
            void Read(string file) => Parse(file,files[file[4..]],new(file));
            if (vertex) Read(GuestShaders.Vertex);
            else { Read(GuestShaders.Common); Read(GuestShaders.Fragment); }
            string entry=vertex?"sfVertex":"sfShade";
            var cost=Evaluate(entry,new Site(vertex?GuestShaders.Vertex:GuestShaders.Fragment));
            Charge(ref project.Guest,cost,1,functions[entry].Site);
            foreach (var (key,fn) in functions)
                if (fn.Mark==0) Charge(ref project.Guest,Evaluate(key,fn.Site),1,fn.Site);
        }
    }

    internal static Report? Check(IReadOnlyDictionary<string,string> files)
    {
        if (!files.TryGetValue("pipeline.json",out string? text)) return null;
        var pipeline=GuestShaderPipeline.Parse(text);
        if (!pipeline.ContainsKey("libraries")) return null;
        var project=new Project(GuestShaderPipeline.Libraries(pipeline));
        new Stage(project,true).Build(files);
        new Stage(project,false).Build(files);
        foreach (var key in project.Libraries.Keys)
            if (!project.Used.Contains(key)) throw Pipeline.Error("Remove or include unused library "+key);
        var total=project.Guest;
        Charge(ref total,new(1024,64),1,Pipeline,true);
        foreach (var pass in pipeline["passes"]!.AsArray()) {
            switch (pass!.GetValue<string>()) {
                case "look": Charge(ref total,new(4096,271),1,Pipeline,true); break;
                case "lights": Charge(ref total,new(2048,56),1,Pipeline,true); break;
                case "bloom": Charge(ref total,new(1024,42),1,Pipeline,true); break;
                // Remaining validated host-only passes have independent limits.
            }
        }
        return new(project.Guest,total);
    }
}
