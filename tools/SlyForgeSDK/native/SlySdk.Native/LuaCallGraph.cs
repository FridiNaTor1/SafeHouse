using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal sealed class LuaCallGraph
{
    internal sealed record CallSite(string Name, int Line);
    internal sealed record Function(string? Name, int Line, int EndLine, IReadOnlyList<CallSite> Calls);

    private static readonly HashSet<string> Keywords = new(StringComparer.Ordinal)
    {
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto",
        "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"
    };

    private static readonly Regex Number = new(
        @"\G(?:0[xX](?:[0-9a-fA-F]+(?:\.(?!\.)[0-9a-fA-F]*)?|\.[0-9a-fA-F]+)(?:[pP][+-]?[0-9]+)?|(?:[0-9]+(?:\.(?!\.)[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)",
        RegexOptions.CultureInvariant);

    internal Function FileScope { get; }
    internal IReadOnlyList<Function> Functions { get; }

    private LuaCallGraph(Function fileScope, Function[] functions)
    {
        FileScope = fileScope;
        Functions = functions;
    }

    internal Function AtLine(int line)
    {
        // Declarations occur before their nested functions, even when both start on one line.
        for (var index = Functions.Count - 1; index >= 0; index--)
        {
            var function = Functions[index];
            if (function.Line <= line && line <= function.EndLine) return function;
        }
        return FileScope;
    }

    internal static LuaCallGraph Parse(string source, CancellationToken cancellation = default)
    {
        var tokens = Tokenize(source, cancellation, out int endLine);
        var file = new FunctionBuilder(null, 1, endLine);
        var active = file;
        var functions = new List<FunctionBuilder>();
        var blocks = new Stack<Block>();

        for (int index = 0; index < tokens.Count; index++)
        {
            if ((index & 255) == 0) cancellation.ThrowIfCancellationRequested();
            var token = tokens[index];
            switch (token.Text)
            {
                case "function":
                    int next = index + 1;
                    string? name;
                    if (next < tokens.Count && tokens[next].Kind == TokenKind.Name)
                    {
                        int afterName = AfterName(tokens, next);
                        name = ReadName(tokens, next, afterName);
                        next = afterName;
                    }
                    else
                    {
                        name = AssignedName(tokens, index);
                    }
                    blocks.Push(new Block(BlockKind.End, active));
                    active = new FunctionBuilder(name, token.Line, endLine);
                    functions.Add(active);
                    index = next - 1;
                    break;
                case "if":
                    blocks.Push(new Block(BlockKind.End));
                    break;
                case "for":
                case "while":
                    blocks.Push(new Block(BlockKind.LoopHeader));
                    break;
                case "do":
                    if (blocks.TryPeek(out var loop) && loop.Kind == BlockKind.LoopHeader) blocks.Pop();
                    blocks.Push(new Block(BlockKind.End));
                    break;
                case "repeat":
                    blocks.Push(new Block(BlockKind.Until));
                    break;
                case "until":
                    if (blocks.TryPeek(out var repeat) && repeat.Kind == BlockKind.Until) blocks.Pop();
                    break;
                case "end":
                    if (blocks.TryPeek(out var block) && block.Kind != BlockKind.Until)
                    {
                        blocks.Pop();
                        if (block.Parent is { } parent)
                        {
                            active.EndLine = token.Line;
                            active = parent;
                        }
                    }
                    break;
                default:
                    if (token.Kind != TokenKind.Name || index > 0 && IsMemberSeparator(tokens[index - 1])) break;
                    int afterCallName = AfterName(tokens, index);
                    if (afterCallName < tokens.Count && TakesArguments(tokens[afterCallName]))
                        active.Calls.Add(new CallSite(ReadName(tokens, index, afterCallName), token.Line));
                    index = afterCallName - 1;
                    break;
            }
        }

        return new LuaCallGraph(file.ToFunction(), functions.Select(function => function.ToFunction()).ToArray());
    }

    private static bool TakesArguments(Token token) => token.Kind == TokenKind.String || token.Text is "(" or "{";

    private static bool IsMemberSeparator(Token token) => token.Text is "." or ":";

    private static int AfterName(List<Token> tokens, int start)
    {
        int next = start + 1;
        while (next + 1 < tokens.Count && IsMemberSeparator(tokens[next]) && tokens[next + 1].Kind == TokenKind.Name)
            next += 2;
        return next;
    }

    private static string ReadName(List<Token> tokens, int start, int end) =>
        end == start + 1 ? tokens[start].Text : string.Concat(tokens.GetRange(start, end - start).Select(token => token.Text));

    private static string? AssignedName(List<Token> tokens, int function)
    {
        int end = function - 1;
        if (end < 1 || tokens[end].Text != "=" || tokens[end - 1].Kind != TokenKind.Name) return null;
        int start = end - 1;
        while (start >= 2 && IsMemberSeparator(tokens[start - 1]) && tokens[start - 2].Kind == TokenKind.Name)
            start -= 2;

        // A computed receiver and a multiple-assignment target cannot be attributed from this name alone.
        if (start > 0 && (IsMemberSeparator(tokens[start - 1]) || tokens[start - 1].Text == ",")) return null;
        return ReadName(tokens, start, end);
    }

    internal static List<Token> Tokenize(string source, CancellationToken cancellation, out int line,
        List<(int Start, int End)>? nonCode = null)
    {
        var tokens = new List<Token>();
        line = 1;
        int position = 0;
        while (position < source.Length)
        {
            cancellation.ThrowIfCancellationRequested();
            int start = position;
            char current = source[position];
            if (char.IsWhiteSpace(current))
            {
                while (position < source.Length && char.IsWhiteSpace(source[position])) position++;
            }
            else if (current == '-' && position + 1 < source.Length && source[position + 1] == '-')
            {
                position += 2;
                if (!TryReadLongBracket(source, position, out int afterComment))
                {
                    int end = source.AsSpan(position).IndexOfAny('\r', '\n');
                    afterComment = end < 0 ? source.Length : position + end;
                }
                position = afterComment;
                nonCode?.Add((start, position));
            }
            else if (current is '\'' or '"')
            {
                position = AfterQuotedString(source, position);
                tokens.Add(new Token("", line, TokenKind.String, start, position));
                nonCode?.Add((start, position));
            }
            else if (current == '[' && TryReadLongBracket(source, position, out int afterString))
            {
                position = afterString;
                tokens.Add(new Token("", line, TokenKind.String, start, position));
                nonCode?.Add((start, position));
            }
            else if (char.IsAsciiDigit(current) || current == '.' && position + 1 < source.Length && char.IsAsciiDigit(source[position + 1]))
            {
                position += Number.Match(source, position).Length;
                tokens.Add(new Token("", line, TokenKind.Symbol, start, position));
            }
            else if (char.IsLetter(current) || current == '_')
            {
                position++;
                while (position < source.Length && (char.IsLetterOrDigit(source[position]) || source[position] == '_')) position++;
                var name = source[start..position];
                tokens.Add(new Token(name, line, Keywords.Contains(name) ? TokenKind.Keyword : TokenKind.Name, start, position));
            }
            else
            {
                position = AfterOperator(source, position);
                tokens.Add(new Token(source[start..position], line, TokenKind.Symbol, start, position));
            }

            for (int index = start; index < position; index++)
                if (source[index] == '\n' || source[index] == '\r' && (index + 1 == position || source[index + 1] != '\n')) line++;
        }
        return tokens;
    }

    private static bool TryReadLongBracket(string source, int start, out int end)
    {
        end = start;
        if (start >= source.Length || source[start] != '[') return false;
        int content = start + 1;
        while (content < source.Length && source[content] == '=') content++;
        if (content == source.Length || source[content] != '[') return false;

        string close = "]" + new string('=', content - start - 1) + "]";
        int closing = source.IndexOf(close, content + 1, StringComparison.Ordinal);
        end = closing < 0 ? source.Length : closing + close.Length;
        return true;
    }

    private static int AfterQuotedString(string source, int start)
    {
        char quote = source[start];
        int index = start + 1;
        while (index < source.Length)
        {
            char current = source[index];
            if (current is '\r' or '\n') break;
            index++;
            if (current == quote) break;
            if (current != '\\' || index == source.Length) continue;

            char escape = source[index++];
            if (escape == 'z')
                while (index < source.Length && char.IsWhiteSpace(source[index])) index++;
            else if (escape == '\r' && index < source.Length && source[index] == '\n') index++;
        }
        return index;
    }

    private static int AfterOperator(string source, int index)
    {
        int next = index + 1;
        if (next == source.Length) return next;
        char first = source[index];
        char second = source[next];
        if (first == '.' && second == '.')
            return next + (next + 1 < source.Length && source[next + 1] == '.' ? 2 : 1);
        bool isPair = first == ':' && second == ':' || (first is '=' or '~' or '>' or '<') && second == '=';
        return isPair ? next + 1 : next;
    }

    private enum BlockKind { End, LoopHeader, Until }
    internal enum TokenKind { Name, Keyword, String, Symbol }
    private readonly record struct Block(BlockKind Kind, FunctionBuilder? Parent = null);
    internal readonly record struct Token(string Text, int Line, TokenKind Kind, int Start, int End);

    private sealed class FunctionBuilder(string? name, int line, int endLine)
    {
        internal int EndLine { get; set; } = endLine;
        internal List<CallSite> Calls { get; } = [];
        internal Function ToFunction() => new(name, line, EndLine, Calls.ToArray());
    }
}
