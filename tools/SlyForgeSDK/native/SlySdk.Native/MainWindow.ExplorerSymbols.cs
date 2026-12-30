using System.IO;
using System.Text.RegularExpressions;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Fast local navigation for incomplete files, even when clangd isn't running.
    // These results never control compilation, permissions or code generation.
    private sealed record ProjectOutline(object Revision, CodeSymbol[] Symbols);
    private readonly Dictionary<string,ProjectOutline> explorerOutlines=new(StringComparer.Ordinal);
    private static readonly Regex ExplorerDeclarations = new(
        @"(?m)^[ \t]*(?:(?:template[ \t]*<[^>\r\n]+>[ \t]*)?(?:class|struct|union|enum(?:[ \t]+class)?|namespace|using)[ \t]+(?<type>[_A-Za-z]\w*(?:::\w+)*)|(?:(?:inline|static)[ \t]+)*(?:const|constexpr|constinit)[ \t]+(?:[_A-Za-z][\w:<>,*&]*[ \t]+)+[*&]*(?<value>[_A-Za-z]\w*)[ \t]*(?:=|\{)|(?:[_A-Za-z][\w:<>,*&]*[ \t]+)+[*&]*(?<function>[_A-Za-z]\w*(?:::[_A-Za-z]\w*)*)[ \t]*\([^;{}]*\)[ \t]*(?:const[ \t]*)?(?:noexcept[ \t]*)?(?:override[ \t]*)?(?:\r?\n[ \t]*)?[;{])",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    private static CodeSymbol[] CppOutline(string text)
    {
        var index = new CppBrackets(text);
        List<CodeSymbol> found=[];
        int line=1, cursor=0;
        foreach(Match m in ExplorerDeclarations.Matches(text))
        {
            var name=m.Groups["type"].Success ? m.Groups["type"] :
                m.Groups["value"].Success ? m.Groups["value"] : m.Groups["function"];
            if(name.Value=="namespace") continue;
            if(!index.InCode(name.Index)) continue;
            var first=m.Value.TrimStart().AsSpan();
            if(first.StartsWith("return ") || first.StartsWith("throw ") || first.StartsWith("else ") ||
                first.StartsWith("co_return ") || first.StartsWith("case ")) continue;
            while(cursor<name.Index) if(text[cursor++]=='\n') line++;
            string kind = m.Groups["type"].Success ? "type" : m.Groups["value"].Success ? "constant" : "function";
            found.Add(new CodeSymbol(name.Value, kind, line, Cpp:true));
        }
        return found.ToArray();
    }

    private CodeSymbol[] ReadProjectOutline(string path, bool currentDocument = false)
    {
        bool reference=SdkHeaders.Is(path);
        if(reference && !currentDocument && explorerScope is not (ExplorerScope.Sdk or ExplorerScope.Pinned)) return [];
        if(!reference && (project==null || !project.Entries.ContainsKey(path))) return [];
        if(SafeHouseSpliceScripts.IsSource(path)) return [];
        var buffer=scriptDocuments.GetValueOrDefault(path)?.Source;
        object revision=buffer is not null ? buffer.Version : reference ? path : project!.Entries[path];
        if(explorerOutlines.TryGetValue(path,out var cache) && ReferenceEquals(cache.Revision,revision)) return cache.Symbols;
        try
        {
            string body=buffer?.Text ?? (reference ? SdkHeaders.Read(path) : project!.ReadText(path));
            CodeSymbol[] symbols=Path.GetExtension(path).ToLowerInvariant() switch
            {
                ".h" or ".hpp" or ".cpp" or ".c" or ".glsl" or ".vert" or ".frag" => CppOutline(body),
                ".json" => ReadJsonOutline(body,""),
                ".lua" => body.Split('\n').Select((line,i)=>(Declaration:LuaFunction.Match(line), Number:i+1))
                    .Where(x=>x.Declaration.Success)
                    .Select(x=>new CodeSymbol(x.Declaration.Groups["name"].Value,"",x.Number)).ToArray(),
                _ => []
            };
            explorerOutlines[path]=new(revision,symbols);
            return symbols;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or System.Text.DecoderFallbackException)
        {
            // Let opening the document report its exact error. Other files stay searchable.
            return [];
        }
    }

    private void AppendExplorerSymbols(TreeViewItem node,string[] words,List<ExplorerResult> results)
    {
        if(node.Tag is not string source || !source.StartsWith(ScriptFileAction,StringComparison.Ordinal)) return;
        var path=source[ScriptFileAction.Length..];
        // An explicit workspace path scopes the search before any other file is parsed.
        if (words.Length>0 && (GuestWorkspace.Source(words[0]) || words[0]==GuestWorkspace.Manifest) &&
            !path.Equals(words[0], StringComparison.OrdinalIgnoreCase)) return;
        foreach(var symbol in ReadProjectOutline(path))
        {
            string search=$"{symbol.Name} {symbol.Field} {path}";
            if(!words.All(word=>search.Contains(word,StringComparison.OrdinalIgnoreCase))) continue;
            var (icon,brush) = symbol switch {
                { Field: not null } or { Cpp:true, Arguments:"constant" } => ("ExplorerConfigIcon","Warning"),
                { Cpp:true, Arguments:"type" } => ("ExplorerClassIcon","AccentHover"),
                _ => ("CodeIcon","ExplorerCodeBrush")
            };
            var header=new ExplorerEntry(symbol.Name,(Geometry)FindResource(icon),(Brush)FindResource(brush));
            results.Add(new ExplorerResult(header,$"{path} · {symbol.Line}",node,symbol.Line));
        }
    }
}
