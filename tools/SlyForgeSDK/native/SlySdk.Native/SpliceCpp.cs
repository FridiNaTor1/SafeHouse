using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Extract a whole definition or an explicitly selected expression. This is
// an authoring tool. The original module and its event bindings stay intact.
internal static class SpliceCpp
{
    internal sealed record Result(string Code, string Identifier, string[] Diagnostics, int Offset, int Length);
    private sealed class Form(int start, int end, string atom = "")
    {
        internal readonly int Start=start;
        internal int End=end;
        internal readonly string Atom=atom;
        internal readonly List<Form> Args=[];
        internal string Op => Args.Count>0 ? Args[0].Atom : "";
        internal uint Module;
    }
    private static readonly Regex Token=new(
        """;[^\n]*|"(?:\\[\s\S]|[^"\\])*"?|\(|\)|[^ \t\r\n\v\f();"]+""",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    private static bool Id(string text, out uint value) =>
        uint.TryParse(text,NumberStyles.None,CultureInfo.InvariantCulture,out value) && !text.Contains('\0');
    private static bool Symbol(string text) => text.StartsWith("sym",StringComparison.Ordinal) && Id(text[3..],out _);
    private static string CppText(string value)
    {
        // Emit bytes, never source text as C++ tokens. Fixed-width octal
        // escapes cannot consume a digit from the following character.
        var b=new StringBuilder("\"");
        foreach(var c in Encoding.UTF8.GetBytes(value))
            if(c is >=32 and <=126 && c!='\\' && c!='"') b.Append((char)c);
            else b.Append('\\').Append(System.Convert.ToString(c,8).PadLeft(3,'0'));
        return b.Append('"').ToString();
    }
    internal static Result Convert(string source,int start,int length,bool dutch=false)
    {
        string T(string nl,string en)=>dutch?nl:en;
        Result Fail(string msg,int pos,int len=0)=>new("","",[msg],pos,len);
        if(start<0 || length<0 || start>source.Length-length || source.Length>4_194_304)
            return Fail(T("Controleer het selectiebereik en de bestandsgrootte.","Check selection bounds and file size."),0);
        var scope=new Stack<Form>();
        var candidates=new List<Form>();
        int selectedStart=-1,selectedEnd=-1;
        int stop=start+length, total=0;
        var bad=T("Selecteer één complete expressie met bijbehorende haakjes.",
            "Select one complete expression including its matching brackets.");
        foreach(var token in Token.EnumerateMatches(source))
        {
            if (source[token.Index]==';') continue;
            if (++total>350000 || scope.Count>512)
                return Fail(T("Dit script is te groot voor de voorbeeldweergave.","This script exceeds the preview limit."),token.Index);
            int a=token.Index,b=a+token.Length;
            if(length>0 && a<stop && b>start)
            {
                if(a<start || b>stop) return Fail(bad,start,length);
                if(selectedStart<0) selectedStart=a;
                selectedEnd=b;
            }
            if(source[a]==')')
            {
                if(!scope.TryPop(out var closing)) return Fail(bad,a,1);
                closing.End=b;
                if(length>0 ? closing.Start>=start && b<=stop : closing.Start<=start && start<=b && closing.Op=="define")
                    candidates.Add(closing);
                continue;
            }
            string text=source[a]=='(' ? "" : source[a..b];
            var node=new Form(a,b,text);
            if(scope.TryPeek(out var parent))
            {
                node.Module=parent.Module;
                if(parent.Op=="module" && parent.Args.Count==1 && Id(text,out uint module)) parent.Module=module;
                parent.Args.Add(node);
            }
            if(text=="") scope.Push(node);
        }
        if(scope.Count>0) return Fail(bad,scope.Peek().Start,1);
        var target=length==0 ? candidates.FirstOrDefault() :
            candidates.Find(n=>n.Start==selectedStart && n.End==selectedEnd);
        if(target==null) return Fail(bad,start,length);
        var code=source[target.Start..target.End];
        if(code.Length>65536) return Fail(T("Selecteer een korter onderdeel.","Select a smaller section."),target.Start,code.Length);
        try {
            var builder=new Writer(dutch,target.Module);
            string hash=System.Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(code)))[..12].ToLowerInvariant();
            return builder.Function(target,hash);
        }
        catch(FormatException e) { return Fail(e.Message,target.Start,code.Length); }
    }

    // Sly 3 BIF table in bif.cpp. Decline an unknown call or the wrong
    // number of arguments before emitting any possible side effects.
    private static bool Accepts(string name, int count) => name switch {
            "float-max" or "current-time" or "clock-time-2" or "world-index" or "object-4794C4" or
            "object-4794C8" or "object-4794CC" or "bif-107" or "bif-108" or "world-condition" or
            "find-player-object" or "find-world-object" or "find-camera-object" or "battle-manager-468D24" or
            "sw-first-3EBC" or "near-clip-center" or "object-46F770" or "bif-149" or "bif-150" or "bif-151" or
            "bif-152" or "bif-153" or "bif-154" or "bif-155" or "bif-156" or "bif-157" or "bif-158" or
            "bif-159" or "bif-163" or "bif-164" or "bif-167" or "bif-169" or "bif-170" or "bif-174" or
            "bif-176" or "bif-177" => count == 0,
            "print" or "print-sidebag" or "boolean?" or "number?" or "integer?" or "float?" or "symbol?" or
            "vector?" or "matrix?" or "clq?" or "lm?" or "smp?" or "list?" or "null?" or "object?" or
            "null-obj?" or "method?" or "procedure?" or "not" or "car" or "cdr" or "length" or "shuffle" or
            "eval" or "sqrt" or "sin" or "cos" or "tan" or "asin" or "acos" or "atan" or "rad-normalize" or
            "vector-lth" or "matrix-transpose" or "matrix-invert" or "matrix-decompose-to-translate" or
            "matrix-decompose-to-rotate" or "matrix-decompose-to-euler" or "matrix-decompose-to-radian-normal" or
            "matrix-tilt-upright" or "floor" or "ceiling" or "round" or "truncate" or "abs" or
            "cancel-callback" or "bif-139" or "symbol-value" or "bif-146" or "add-coins" or "bif-166" or
            "bif-168" or "bif-173" => count == 1,
            "=" or "<" or "<=" or ">" or ">=" or "eqv?" or "equal?" or "cons" or "set-car!" or "set-cdr!" or
            "nth" or "member?" or "map" or "filter" or "for-each" or "sort" or "lm" or "random" or "atan2" or
            "vector-dot-product" or "vector-cross-product" or "vector-project-normal" or
            "vector-project-tangent" or "vector-radian-normal" or "matrix-calculate-dmat" or "clq-evaluate" or
            "lm-limit" or "lm-check?" or "modulo" or "scaled-limit" or "defer-object-update" or "geto" or
            "find-objects" or "find-objects-in-bounding-box" or "find-objects-in-bounding-sphere" or "bif-137" or
            "set-progress-field" or "bif-147" or "bif-160" or "bif-161" or "bif-162" or "bif-175" => count == 2,
            "near?" or "clq" or "smp" or "matrix-interpolate-rotate" or "clq-evaluate-lm" or "lerp" or "addo" or
            "ensureo" or "seto!" or "hit-test-objects" or "hit-test-objects-first" or "convert-object-position" or
            "convert-object-vector" or "convert-object-matrix" or "bif-165" or "bif-172" => count == 3,
            "clq-fit" or "smooth-float" or "smooth-vector" or "bif-171" => count == 4,
            "+" or "-" or "*" or "/" or "get-element" or "vector-distance" or "vector-distance-squared" or
            "vector-normalize" or "max" or "min" => count >= 1,
            "print-frame" or "list" or "append" or "vector" or "matrix" or "bif-142" or "bif-143" or "bif-144" => count >= 0,
            "vector-ballistic-velocity" => count >= 3,
            "matrix-look-at" or "schedule-callback" or "find-object" or "find-object-119" or
            "find-objects-of-names" or "find-object-kind-4" or "find-nearest-objects" or "bif-138" => count >= 2,
            _ => false
    };

    private sealed class Writer(bool dutch,uint module)
    {
        private readonly StringBuilder output=new();
        private readonly HashSet<string> locals=new(StringComparer.Ordinal);
        private readonly SortedSet<string> external=new(StringComparer.Ordinal);
        private int sequence,indent=1;
        private string T(string nl,string en)=>dutch?nl:en;
        private void Line(string text)=>output.Append(' ',indent*4).AppendLine(text);
        private string Let(string expression)
        {
            string temp="v"+(++sequence);
            Line($"[[maybe_unused]] auto {temp} = {expression};");
            return temp;
        }
        private FormatException Unsupported(Form f)
        {
            var name=f.Op.Length==0?f.Atom:f.Op;
            if(name.Length>50) name=name[..50]+"…";
            return new FormatException(T($"Handwerk nodig bij ‘{name}’, teken {f.Start+1}. De code is niet toegevoegd.",
                $"Manual conversion required for '{name}' at character {f.Start+1}. No code was added."));
        }
        private string Reference(string name)
        {
            if(locals.Contains(name)) return name;
            external.Add(name);
            return $"game.variable({module}u, {uint.Parse(name[3..],CultureInfo.InvariantCulture)}u)";
        }
        internal Result Function(Form f,string hash)
        {
            var body=f;
            var part="selection";
            if(f.Op=="define") {
                if(f.Args.Count!=3 || !Symbol(f.Args[1].Atom)) throw Unsupported(f);
                part=f.Args[1].Atom;
                body=f.Args[2];
            }
            string name=$"m{module}_{part}_{hash}";
            output.AppendLine("#pragma once").AppendLine()
                .AppendLine("// Supply a mission adapter for properties, values and game calls.")
                .AppendLine("// Keep the original module until you have connected and tested this function.")
                .AppendLine("namespace splice_missions {")
                .AppendLine("template<class Game>")
                .Append($"inline auto {name}(Game& game");
            if(body.Op=="lambda") {
                if(body.Args.Count<3 || body.Args[1].Atom is not ("" or "#none")) throw Unsupported(body);
                foreach(var arg in body.Args[1].Args) {
                    if(!Symbol(arg.Atom) || !locals.Add(arg.Atom)) throw Unsupported(arg);
                    output.Append($", typename Game::Value {arg.Atom}");
                }
            }
            output.AppendLine(") {");
            string result=body.Op=="lambda" ? Block(body.Args.Skip(2),0) : Expr(body,0);
            Line("return "+result+";");
            output.AppendLine("}").AppendLine("} // namespace splice_missions");
            var notes=new List<string>{
                T("C++-sjabloon. Koppel de Game-aanroepen aan je missie en test de volgorde van gebeurtenissen.",
                  "C++ template. Connect Game calls to your mission and test the event order.")};
            if(external.Count>0) notes.Add(T("Gedeelde symbolen in de adapter: ","Shared symbols in the adapter: ")+string.Join(", ",external.Take(20)));
            return new(output.ToString(),name,notes.ToArray(),f.Start,f.End-f.Start);
        }
        private string Block(IEnumerable<Form> items,int depth)
        {
            string last="game.void_value()";
            foreach(var item in items) {
                if(item.Op=="define") {
                    if(item.Args.Count!=3 || !Symbol(item.Args[1].Atom)) throw Unsupported(item);
                    var name=item.Args[1].Atom;
                    string value=Expr(item.Args[2],depth+1);
                    if(!locals.Add(name)) throw Unsupported(item);
                    Line($"[[maybe_unused]] auto {name} = {value};");
                    last="game.void_value()";
                } else last=Expr(item,depth+1);
            }
            return last;
        }
        private string Branch(Form f,int depth)
        {
            var prior=locals.ToArray();
            indent++;
            string value=Expr(f,depth+1);
            locals.Clear();
            locals.UnionWith(prior);
            indent--;
            return value;
        }
        // Every call is sequenced into a local before the next argument is
        // evaluated. C++ does not otherwise guarantee argument order.
        private string Expr(Form f,int depth)
        {
            if(depth>80 || sequence>4000) throw Unsupported(f);
            string atom=f.Atom;
            if(atom!="")
            {
                if(Symbol(atom)) return Let(Reference(atom));
                if(atom=="#t" || atom=="#f") return Let(atom=="#t"?"game.boolean(true)":"game.boolean(false)");
                if(atom.StartsWith("#obj:",StringComparison.Ordinal) && Id(atom[5..],out uint id)) return Let($"game.object({id}u)");
                if(int.TryParse(atom,NumberStyles.AllowLeadingSign,CultureInfo.InvariantCulture,out int n))
                    return Let($"game.integer({n.ToString(CultureInfo.InvariantCulture)})");
                if(atom.IndexOfAny(['.','E','e'])>=0 && float.TryParse(atom,NumberStyles.Float,CultureInfo.InvariantCulture,out float x) && float.IsFinite(x)) {
                    string number=x.ToString("R",CultureInfo.InvariantCulture);
                    if(number.IndexOfAny(['.','E','e'])<0) number+=".0";
                    return Let("game.real("+number+"f)");
                }
                if(atom.Length>=2 && atom[0]=='"' && atom[^1]=='"' && !atom.Contains('\\') && !atom.Contains('\0'))
                    return Let($"game.text({CppText(atom[1..^1])})");
                throw Unsupported(f);
            }
            var args=f.Args;
            if(args.Count==0) throw Unsupported(f);
            switch(f.Op) {
                case "begin": return Block(args.Skip(1),depth);
                case "set!" when args.Count==3 && Symbol(args[1].Atom):
                    var value=Expr(args[2],depth+1);
                    Line($"{Reference(args[1].Atom)} = {value};");
                    return "game.void_value()";
                case "if" when args.Count is 3 or 4: {
                    var test=Expr(args[1],depth+1);
                    // The VM tests the raw payload here, but only tagged
                    // boolean false short-circuits and/or.
                    var result=Let("game.void_value()");
                    Line($"if (game.if_true({test})) {{");
                    var yes=Branch(args[2],depth);
                    indent++; Line($"{result} = {yes};"); indent--;
                    if(args.Count==4) {
                        Line("} else {");
                        var no=Branch(args[3],depth);
                        indent++; Line($"{result} = {no};"); indent--;
                    }
                    Line("}");
                    return result;
                }
                case "and": case "or": {
                    bool and=f.Op=="and";
                    var result=Let(and ? "game.boolean(true)" : "game.boolean(false)");
                    foreach(var arg in args.Skip(1)) {
                        Line("if ("+(and?"!":"")+$"game.is_false({result})) {{");
                        var right=Branch(arg,depth);
                        indent++; Line($"{result} = {right};"); indent--;
                        Line("}");
                    }
                    return result;
                }
            }
            var values=new List<string>();
            string op=f.Op;
            string call;
            if(op=="" || Symbol(op)) { call="call";values.Add(Expr(args[0],depth+1)); }
            else if(op.Length>2 && op.StartsWith('<') && op.EndsWith('>')) {
                if(!Accepts(op[1..^1],args.Count-1)) throw Unsupported(f);
                call=op switch{
                    "<find-object>"=>"find_object","<find-player-object>"=>"player",
                    "<geto>"=>"get","<seto!>"=>"set","<null-obj?>"=>"is_null",
                    "<not>"=>"logical_not","<=>"=>"equal","<+>"=>"add","<->"=>"subtract",
                    "<*>"=>"multiply","</>"=>"divide","<<>"=>"less","<>>"=>"greater",
                    _=>"builtin"
                };
                if(call=="builtin") values.Add(CppText(op[1..^1]));
            }
            else throw Unsupported(f);
            foreach(var arg in args.Skip(1)) values.Add(Expr(arg,depth+1));
            return Let($"game.{call}({string.Join(", ",values)})");
        }
    }
}
