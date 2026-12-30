using System.IO;
using System.Text.RegularExpressions;
using ICSharpCode.AvalonEdit.Document;

namespace SlySdk.Native;

internal sealed partial class CppEditorAssistance
{
    // Only the verified, public SDK headers and the project's own include/
    // directory are candidates. Never import a path supplied by a diagnostic.
    private sealed record Symbol(string Name, string Header, string Signature)
    {
        internal string Include => Header.StartsWith("sly/", StringComparison.Ordinal)
            ? $"#include <{Header}>" : $"#include \"{Header}\"";
    }

    private sealed record Header(string Text, List<Symbol> Exports, string[] Imports);
    private readonly Dictionary<string, Header> headers = new(StringComparer.Ordinal);
    private int headerGeneration = -1;
    private static readonly Regex Includes = new(
        """^\uFEFF?[\t ]*#[\t ]*include[\t ]*[<"](?<path>[\w./-]+)[>"]""", RegexOptions.Multiline | RegexOptions.CultureInvariant);

    // Declarations only. A scope without a public namespace is skipped using
    // the same lexical bracket index as the editor (including literals).
    private static readonly Regex Declarations = new("""
        ^[\t ]*(?:
           namespace\s+(?<ns>[\w:]+)\s*\{
          |extern\s+"C"\s*\{
          |(?:(?:struct|class|enum(?:\s+class)?)\s+|using\s+(?:\w+::)*)(?<type>\w+)
          |(?:inline[\t ]+)?constexpr[\t ]+[\w:]+[\t ]+(?<constant>\w+)[\t ]*=
          |typedef\b[^\r\n]*\b(?<alias>sly_\w+_t)\s*;
          |\#define[\t ]+(?<macro>SLY_\w+)\b
          |(?:template[\t ]*<[^>\r\n]+>[\t ]*)?(?:(?:inline|static|constexpr|extern|const|unsigned|long)[\t ]+)*
             [\w:]+[*&]?[\t ]+(?<function>\w+)[\t ]*\(
        ) | [\{\}]
        """, RegexOptions.Multiline | RegexOptions.IgnorePatternWhitespace | RegexOptions.CultureInvariant |
            RegexOptions.NonBacktracking);

    private static string[] Imports(string text, CppBrackets index, bool sdk = false) =>
        Includes.Matches(text).Where(m => index.InCode(m.Index)).Select(m =>
        {
            string path = m.Groups["path"].Value;
            return sdk && !path.StartsWith("sly/", StringComparison.Ordinal) ? "sly/" + path : path;
        }).ToArray();

    private static Header ParseHeader(string path, string text)
    {
        var index = new CppBrackets(text);
        var found = new List<Symbol>();
        var scopes = new Stack<string>();
        string scope = "";
        int skip = 0;
        foreach (Match match in Declarations.Matches(text))
        {
            if (match.Index < skip || !index.InCode(match.Index)) continue;
            var token = match.Value.TrimStart();
            if (token == "}")
            {
                if (!scopes.TryPop(out var outer)) break;
                scope = outer;
                continue;
            }
            if (token.EndsWith('{'))
            {
                string name = match.Groups["ns"].Value;
                if (token == "{" || name.EndsWith("detail", StringComparison.Ordinal) || name == "wire")
                {
                    if (index.AtCaret(match.Index + match.Length) is not { Mate: >= 0 } pair) break;
                    skip = pair.Mate + 1;
                    continue;
                }
                scopes.Push(scope);
                if (name.Length != 0) scope += name + "::";
                continue;
            }
            var identifier = match.Groups["type"].Value + match.Groups["alias"].Value +
                match.Groups["macro"].Value + match.Groups["function"].Value + match.Groups["constant"].Value;
            if (identifier.Length is 0 or > 96 || scope.Length > 120 || identifier.StartsWith("__", StringComparison.Ordinal))
                continue;
            int end = text.IndexOfAny(['\r', '\n', '{', ';'], match.Index);
            if (end < 0) end = text.Length;
            string signature = text[match.Index..Math.Min(end, match.Index + 220)].Trim();
            found.Add(new Symbol(scope + identifier, path, signature));
            if (match.Groups["constant"].Success && path.StartsWith("sly/", StringComparison.Ordinal))
                foreach (Match extra in Regex.Matches(signature, @",\s*(\w+)\s*="))
                    found.Add(new Symbol(scope + extra.Groups[1].Value, path, signature));
            if (path.StartsWith("sly/", StringComparison.Ordinal) && token.StartsWith("enum ", StringComparison.Ordinal) &&
                end < text.Length && text[end] == '{' && index.AtCaret(end + 1) is { Mate: >= 0 } pairEnd)
            {
                string enumScope = token.StartsWith("enum class ", StringComparison.Ordinal) ? scope + identifier + "::" : scope;
                foreach (Match value in Regex.Matches(text[(end + 1)..pairEnd.Mate], @"(?:^|,)\s*(\w+)\b"))
                {
                    var name = value.Groups[1];
                    if (index.InCode(end + 1 + name.Index))
                        found.Add(new Symbol(enumScope + name.Value, path, signature + " · " + name.Value));
                }
            }
        }
        return new Header(text, found, Imports(text, index, path.StartsWith("sly/", StringComparison.Ordinal)));
    }

    private sealed record HeaderContext(Symbol[] Symbols, HashSet<string> Visible, int InsertAt, string NewLine);

    private HeaderContext? HeaderOptions()
    {
        if (editor.IsReadOnly || currentPath() is not { } path || !GuestWorkspace.Source(path) ||
            editor.Document.TextLength > 512 * 1024) return null;
        if (headerGeneration != projectGeneration())
        {
            headers.Clear();
            headerGeneration = projectGeneration();
        }
        var files = sources().ToArray();
        if (GuestWorkspace.EntrySource(files.Select(f => f.Path)) == null) return null;
        bool c = GuestWorkspace.UsesC(path, files.Select(f => f.Path));
        var available = new HashSet<string>(StringComparer.Ordinal);
        foreach (string sdk in SdkHeaders.All)
        {
            string name = sdk[SdkHeaders.Prefix.Length..];
            if (name.Contains("/detail/", StringComparison.Ordinal) || c && name != "sly/sdk.h") continue;
            if (!headers.ContainsKey(name))
            {
                try { headers[name] = ParseHeader(name, SdkHeaders.Read(sdk)); }
                catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
                {
                    // A missing or unverified header must not become a proposed edit.
                    continue;
                }
            }
            available.Add(name);
        }
        foreach (var file in files)
        {
            if (file.Path == path || !file.Path.StartsWith("include/", StringComparison.Ordinal) ||
                !GuestWorkspace.Source(file.Path) || file.Source.Length > 256 * 1024 ||
                c && file.Path.EndsWith(".hpp", StringComparison.Ordinal)) continue;
            string name = file.Path["include/".Length..];
            if (!headers.TryGetValue(name, out var cached) || cached.Text != file.Source)
                headers[name] = ParseHeader(name, file.Source);
            available.Add(name);
        }

        var visible = new HashSet<string>(StringComparer.Ordinal);
        var pendingImports = new Stack<string>(Imports(editor.Text, Index));
        while (pendingImports.TryPop(out string? name))
            if (visible.Add(name) && available.Contains(name))
                foreach (var dependency in headers[name].Imports) pendingImports.Push(dependency);

        var provided = visible.Where(available.Contains).SelectMany(name => headers[name].Exports)
            .Select(s => s.Name).ToHashSet(StringComparer.Ordinal);
        var symbols = available.SelectMany(name => headers[name].Exports)
            .Where(s => (!c || !s.Name.Contains("::", StringComparison.Ordinal)) &&
                (!provided.Contains(s.Name) || visible.Contains(s.Header)))
            .DistinctBy(s => (s.Name, s.Header)).ToArray();
        var doc = editor.Document;
        return new HeaderContext(symbols, visible, IncludeOffset(doc, Index),
            TextUtilities.GetNewLineFromDocument(doc, 1));
    }

    // Keep an existing BOM, licence, pragma once or conventional header guard.
    // Stop before any conditional group; never insert inside a comment or macro.
    private static int IncludeOffset(TextDocument doc, CppBrackets index)
    {
        int position = doc.TextLength > 0 && doc.GetCharAt(0) == '\uFEFF' ? 1 : 0;
        string? guard = null;
        foreach (var line in doc.Lines)
        {
            if (line.DelimiterLength == 0) break;
            string raw = doc.GetText(line);
            string row = raw.TrimStart('\uFEFF', ' ', '\t');
            if (row.Length == 0) continue;
            int start = line.Offset + raw.Length - row.Length;
            int next = line.Offset + line.TotalLength;
            if (!index.InCode(start))
            {
                if (row.StartsWith("//", StringComparison.Ordinal) && !row.EndsWith('\\') ||
                    row.EndsWith("*/", StringComparison.Ordinal) && index.InCode(next))
                    position = next;
                else if (index.InCode(next)) break;
                continue;
            }
            if (row.EndsWith('\\') || !index.InCode(line.EndOffset) && row.Contains("/*", StringComparison.Ordinal)) break;
            if (guard is not null)
            {
                if (!Regex.IsMatch(row, @"^#\s*define\s+" + Regex.Escape(guard) + @"\b")) break;
                guard = null;
            }
            else if (Regex.Match(row, @"^#\s*ifndef\s+(\w+)\s*$") is { Success: true } match)
            {
                guard = match.Groups[1].Value;
                continue;
            }
            else if (!Includes.IsMatch(row) && !Regex.IsMatch(row, @"^#\s*pragma\s+once\b")) break;
            position = next;
        }
        return position;
    }

    private (int Start, string Word)? ReferenceAt(int offset)
    {
        var doc = editor.Document;
        int left = offset, right = offset;
        bool Part(int at) => Identifier(doc.GetCharAt(at)) ||
            doc.GetCharAt(at) == ':' && (at > 0 && doc.GetCharAt(at - 1) == ':' ||
                at + 1 < doc.TextLength && doc.GetCharAt(at + 1) == ':');
        while (left > 0 && Part(left - 1)) left--;
        while (right < doc.TextLength && Part(right)) right++;
        if (left == right || right - left > 220 || !Index.InCode(left) ||
            left > 0 && doc.GetCharAt(left - 1) is '.' or '>' ||
            doc.GetText(doc.GetLineByOffset(left)).TrimStart().StartsWith('#')) return null;
        return (left, doc.GetText(left, right - left));
    }

    private Fix? HeaderFix(int offset, HeaderContext? context, bool compilerDiagnostic = false)
    {
        if (context == null || ReferenceAt(offset) is not { } reference) return null;
        var (start, word) = reference;
        if (word.Length < 3 || !compilerDiagnostic && CheckedByCompiler && !Problems.Any(p =>
            p.Severity == 1 && start <= p.Start && p.Start < start + word.Length)) return null;
        var options = context.Symbols.Where(s => s.Name == word).ToArray();
        if (options.Length == 0 && word.Length >= 5)
            options = context.Symbols.Where(s => OneEdit(word, s.Name)).ToArray();
        if (options.Length == 0 && !word.Contains("::", StringComparison.Ordinal))
            options = context.Symbols.Where(s => s.Name.EndsWith("::" + word, StringComparison.Ordinal)).ToArray();
        if (options.Length != 1) return null;
        var symbol = options[0];
        bool replace = word != symbol.Name, include = !context.Visible.Contains(symbol.Header);
        if (!replace && !include || include && context.InsertAt > start) return null;
        var title = replace ? T($"Vervang {word} door {symbol.Name}", $"Replace {word} with {symbol.Name}") : "";
        if (include)
            title += (replace ? "  +  " : "") + T($"Voeg {symbol.Include} toe", $"Add {symbol.Include}");
        return new Fix(title, start, word.Length, symbol.Name, include ? symbol.Include + context.NewLine : "", context.InsertAt);
    }
}
