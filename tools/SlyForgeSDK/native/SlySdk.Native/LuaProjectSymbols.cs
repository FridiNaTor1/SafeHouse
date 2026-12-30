using System.Text.RegularExpressions;
using Token = SlySdk.Native.LuaCallGraph.Token;
using TokenKind = SlySdk.Native.LuaCallGraph.TokenKind;

namespace SlySdk.Native;

internal sealed class LuaProjectSymbols
{
    private const int CacheLimit = 32;
    private readonly Dictionary<string, FileScope> cache = new(StringComparer.OrdinalIgnoreCase);

    internal sealed record Match(string Name, string? Arguments, string Path, int Line)
    {
        internal string Signature => Arguments is null ? Name : $"{Name}({Arguments})";
    }

    internal FileScope Read(string path, string source)
    {
        if (cache.TryGetValue(path, out var existing) && existing.Source == source) return existing;
        if (cache.Count >= CacheLimit) cache.Clear();
        return cache[path] = new FileScope(path, source);
    }

    internal IEnumerable<Match> Find(FileScope file, int offset, string prefix,
        Func<IEnumerable<(string Path, string Source)>>? sources)
    {
        if (!file.IsCode(offset)) yield break;
        int separator = prefix.IndexOfAny(['.', ':']);
        if (separator < 0)
        {
            foreach (var symbol in file.VisibleNames(offset))
                if (symbol.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    yield return symbol;
            yield break;
        }

        string alias = prefix[..separator];
        char delimiter = prefix[separator];
        var (module, members) = file.Members(alias, offset);
        if (module is not null && sources is not null)
        {
            string path = SafeHouseLuaLibraries.PathFor(module);
            foreach (var candidate in sources())
            {
                if (!string.Equals(path, candidate.Path, StringComparison.OrdinalIgnoreCase)) continue;
                members = members.Concat(Read(candidate.Path, candidate.Source).Exports())
                    .DistinctBy(member => member.Name, StringComparer.Ordinal);
                break;
            }
        }

        foreach (var entry in members)
        {
            var qualified = entry with { Name = alias + delimiter + entry.Name };
            if (qualified.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                yield return qualified;
        }
    }

    internal sealed class FileScope
    {
        private readonly string path;
        private readonly List<Token> tokens;
        private readonly List<(int Start, int End)> nonCode = [];
        private readonly List<Declaration> declarations = [];
        private readonly Scope root;
        private readonly Scope?[] tokenScopes;
        private int export = -1;

        internal string Source { get; }
        internal bool IsCode(int offset) => !nonCode.Any(span => offset > span.Start && offset <= span.End);

        internal FileScope(string path, string source)
        {
            this.path = path;
            Source = source;
            tokens = LuaCallGraph.Tokenize(source, default, out _, nonCode);
            root = new Scope(null, 0, source.Length + 1, "root", 0);
            tokenScopes = new Scope?[tokens.Count];
            Parse();
        }

        internal IEnumerable<Match> VisibleNames(int offset) => declarations
            .Where(item => !item.Name.Contains('.') && item.Start <= offset && item.Scope.Contains(offset))
            .OrderByDescending(item => item.Scope.Depth).ThenByDescending(item => item.Start)
            .DistinctBy(item => item.Name, StringComparer.Ordinal).Select(item => ToMatch(item, item.Name));

        internal (string? Module, IEnumerable<Match> Local) Members(string alias, int offset)
        {
            var owner = Resolve(alias, offset);
            var members = TableMembers(alias, owner, offset);
            return (owner?.Module, members);
        }

        internal IEnumerable<Match> Exports()
        {
            if (export < 0) return [];
            if (Text(export) == "{") return Fields(export);
            if (!IsName(export) || Text(export + 1) is "(" or "." or ":" or "[" or "{" or ",") return [];
            var returned = tokens[export];
            return TableMembers(returned.Text, Resolve(returned.Text, returned.Start), returned.Start);
        }

        private void Parse()
        {
            Scope scope = root;
            int braces = 0;
            for (int index = 0; index < tokens.Count; index++)
            {
                Token token = tokens[index];
                tokenScopes[index] = scope;
                switch (token.Text)
                {
                    case "{":
                        braces++;
                        break;
                    case "}":
                        braces = Math.Max(0, braces - 1);
                        break;
                    case "function":
                        int name = index + 1;
                        int parameters = IsName(name) ? AfterName(name) : name;
                        int close = AfterParameters(parameters);
                        if (parameters != name)
                            Declare(Name(name, parameters), tokens[name], scope, Text(index - 1) == "local",
                                arguments: Arguments(parameters, close));
                        scope = Enter("function");
                        if (parameters > name + 1 && Text(parameters - 2) == ":") Declare("self", token, scope, true);
                        if (close > parameters)
                        {
                            for (int parameter = parameters + 1; parameter < close; parameter++)
                                if (IsName(parameter)) Declare(tokens[parameter].Text, tokens[parameter], scope, true);
                            index = close;
                        }
                        break;
                    case "local":
                        if (Text(index + 1) != "function") LocalNames(ref index, scope);
                        break;
                    case "for":
                        scope = Enter("loop");
                        for (int variable = index + 1; IsName(variable); variable += 2)
                        {
                            Declare(Text(variable), tokens[variable], scope, true);
                            if (Text(variable + 1) != ",") break;
                        }
                        break;
                    case "then":
                        scope = Enter("branch");
                        break;
                    case "elseif":
                    case "else":
                        if (scope.Kind == "branch") scope = Leave();
                        if (token.Text == "else") scope = Enter("branch");
                        break;
                    case "do":
                        if (scope.Kind == "loop") scope.Kind = "block";
                        else scope = Enter("block");
                        break;
                    case "repeat":
                        scope = Enter("repeat");
                        break;
                    case "until":
                        if (scope.Kind == "repeat") scope = Leave();
                        break;
                    case "end":
                        scope = Leave();
                        break;
                    case "return":
                        if (scope == root && export < 0 && braces == 0) export = index + 1;
                        break;
                    default:
                        if (braces == scope.Braces && token.Kind == TokenKind.Name && Text(index - 1) is not ("." or ":" or ","))
                        {
                            int next = AfterName(index);
                            if (Text(next) == "=")
                            {
                                DeclareAssignment(Name(index, next), token, scope, false, next + 1);
                                index = next;
                            }
                        }
                        break;
                }

                Scope Enter(string kind) => new(scope, token.Start, Source.Length + 1, kind, braces);
                Scope Leave()
                {
                    if (scope.Parent is not { } parent) return scope;
                    scope.End = token.Start;
                    return parent;
                }
            }
        }

        private void LocalNames(ref int index, Scope scope)
        {
            int first = index + 1;
            int last = first;
            while (IsName(last) && Text(last + 1) == "," && IsName(last + 2)) last += 2;
            if (!IsName(last)) return;
            int value = first == last && Text(last + 1) == "=" ? last + 2 : -1;
            for (int item = first; item <= last; item += 2)
                DeclareAssignment(tokens[item].Text, tokens[item], scope, true, value);
            index = Text(last + 1) == "=" ? last + 1 : last;
        }

        private void DeclareAssignment(string name, Token token, Scope scope, bool isLocal, int value)
        {
            string? arguments = Text(value) == "function" ? Arguments(value + 1, AfterParameters(value + 1)) : null;
            Declare(name, token, scope, isLocal, arguments, value);
        }

        private void Declare(string name, Token token, Scope scope, bool isLocal, string? arguments = null, int value = -1)
        {
            int dot = name.IndexOf('.');
            var owner = dot >= 0 ? Resolve(name[..dot], token.Start)?.Identity : null;
            var existing = !isLocal && dot < 0 ? Resolve(name, token.Start) : null;
            if (existing is not null && existing.Module is null && Text(value) is not ("{" or "require") && arguments is null)
                return;
            declarations.Add(new Declaration(name, arguments, token.Line, token.Start, scope, owner,
                existing?.Identity ?? token.Start, Require(value), Text(value) == "{" ? value : -1));
        }

        private Declaration? Resolve(string name, int offset) => declarations
            .Where(item => item.Name == name && item.Start <= offset && item.Scope.Contains(offset))
            .OrderByDescending(item => item.Scope.Depth).ThenByDescending(item => item.Start).FirstOrDefault();

        private IEnumerable<Match> TableMembers(string alias, Declaration? owner, int offset)
        {
            string prefix = alias + ".";
            var assignments = declarations.Where(item => item.Start <= offset && item.Scope.Contains(offset)
                && item.Owner == owner?.Identity && item.Name.StartsWith(prefix, StringComparison.Ordinal))
                .OrderByDescending(item => item.Start).Select(item => ToMatch(item, item.Name[prefix.Length..]));
            return assignments.Concat(Fields(owner?.Table ?? -1)).DistinctBy(item => item.Name, StringComparer.Ordinal);
        }

        private IEnumerable<Match> Fields(int table)
        {
            if (table < 0) yield break;
            int depth = 1;
            for (int index = table + 1; index < tokens.Count && depth > 0; index++)
            {
                var token = tokens[index];
                if (token.Text == "{") { depth++; continue; }
                if (token.Text == "}") { depth--; continue; }
                if (depth != 1 || tokenScopes[index] != tokenScopes[table] || !IsName(index)
                    || Text(index + 1) != "=" || Text(index - 1) is not ("{" or "," or ";")) continue;
                int value = index + 2;
                if (Text(value) == "function")
                {
                    yield return new Match(token.Text, Arguments(value + 1, AfterParameters(value + 1)), path, token.Line);
                    continue;
                }
                var forwarded = IsName(value) && Text(value + 1) is "," or ";" or "}" ? Resolve(Text(value), token.Start) : null;
                yield return forwarded is null ? new Match(token.Text, null, path, token.Line) : ToMatch(forwarded, token.Text);
            }
        }

        private Match ToMatch(Declaration symbol, string name) => new(name, symbol.Arguments, path, symbol.Line);

        private string? Require(int index)
        {
            if (Text(index) != "require") return null;
            int value = index + (Text(index + 1) == "(" ? 2 : 1);
            if (value >= tokens.Count || tokens[value] is not { Kind: TokenKind.String } token || token.End - token.Start < 3)
                return null;
            if (Source[token.Start] is not ('\'' or '"') || Source[token.End - 1] != Source[token.Start]) return null;
            string id = Source[(token.Start + 1)..(token.End - 1)];
            return Regex.IsMatch(id, @"\A[a-z][a-z0-9_]{0,62}\z", RegexOptions.CultureInvariant) ? id : null;
        }

        private bool IsName(int index) => index >= 0 && index < tokens.Count && tokens[index].Kind == TokenKind.Name;
        private string Text(int index) => index >= 0 && index < tokens.Count ? tokens[index].Text : "";
        private int AfterName(int index)
        {
            int next = index + 1;
            while (Text(next) is "." or ":" && IsName(next + 1)) next += 2;
            return next;
        }

        private string Name(int start, int end) => string.Concat(tokens.GetRange(start, end - start).Select(token => token.Text)).Replace(':', '.');

        private int AfterParameters(int open)
        {
            if (Text(open) != "(") return open;
            int next = open + 1;
            while (IsName(next) || Text(next) is "," or "...") next++;
            return Text(next) == ")" ? next : open;
        }

        private string Arguments(int open, int close) => close > open
            ? string.Join(", ", tokens.GetRange(open + 1, close - open - 1).Where(token => token.Text != ",").Select(token => token.Text))
            : "";

        private sealed record Declaration(string Name, string? Arguments, int Line, int Start, Scope Scope, int? Owner,
            int Identity, string? Module, int Table);

        private sealed class Scope(Scope? parent, int start, int end, string kind, int braces)
        {
            internal Scope? Parent { get; } = parent;
            internal int Depth { get; } = parent is null ? 0 : parent.Depth + 1;
            internal int End { get; set; } = end;
            internal string Kind { get; set; } = kind;
            internal int Braces { get; } = braces;
            internal bool Contains(int offset) => offset >= start && offset <= End;
        }
    }
}
