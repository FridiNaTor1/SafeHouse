namespace SlySdk.Native;

// Lexical C++ index for the editor. Offsets are UTF-16 code units, including
// a final slot for the caret at EOF. No preprocessing or template guessing.
internal sealed class CppBrackets
{
    // Zero denotes ordinary code. A positive entry is the mate offset + 1.
    private const int Hidden = -1, Unmatched = -2;
    private readonly int[] index;
    internal IReadOnlyList<(int Offset, string Message)> Errors { get; }

    internal CppBrackets(string text)
    {
        index = new int[text.Length + 1];
        var opens = new Stack<int>();
        Span<int> depth = stackalloc int[3];
        depth.Clear();
        int unmatched = 0;
        for (int i = 0; i < text.Length;)
        {
            int start = i;
            char ch = text[i++];
            int end = 0;
            if (ch == '/' && i < text.Length && text[i] == '*')
            {
                int close = text.IndexOf("*/", i + 1, StringComparison.Ordinal);
                end = close < 0 ? index.Length : close + 2;
            }
            else if (ch == '/' && i < text.Length && text[i] == '/')
                end = LineCommentEnd(text, i + 1);
            else if (ch is '"' or '\'')
                end = QuoteEnd(text, i, ch);
            else if (char.IsAsciiDigit(ch) || ch == '.' && i < text.Length && char.IsAsciiDigit(text[i]))
            {
                // Consume a preprocessing number. Apostrophes in 1'000,
                // 0xff'ff and 0b10'01 do not introduce character literals.
                while (i < text.Length)
                {
                    if (IdentifierPart(text[i]) || text[i] == '.') ++i;
                    else if (text[i] == '\'' && i + 1 < text.Length && IdentifierPart(text[i + 1])) i += 2;
                    else if (text[i] is '+' or '-' && text[i - 1] is 'e' or 'E' or 'p' or 'P') ++i;
                    else break;
                }
                continue;
            }
            else if (IdentifierPart(ch))
            {
                while (i < text.Length && IdentifierPart(text[i])) ++i;
                if (i == text.Length || text[i] is not ('"' or '\'')) continue;
                var prefix = text.AsSpan(start, i - start);
                if (text[i] == '"' && prefix is "R" or "u8R" or "uR" or "UR" or "LR")
                    end = RawEnd(text, i + 1);
                else if (prefix is "u8" or "u" or "U" or "L")
                    end = QuoteEnd(text, i + 1, text[i]);
                if (end == 0) continue;
            }
            if (end != 0)
            {
                index.AsSpan(start, end - start).Fill(Hidden);
                i = end;
                continue;
            }

            int kind = Kind(ch);
            if (kind < 0) continue;
            index[start] = Unmatched;
            ++unmatched;
            if (ch is '(' or '[' or '{')
            {
                opens.Push(start);
                ++depth[kind];
                continue;
            }
            // Recover at the nearest matching opener without crossing pairs.
            // A stray closer cannot consume unrelated enclosing blocks. Every
            // opener is pushed and popped at most once, even in broken code.
            if (depth[kind] == 0) continue;
            int open;
            do
            {
                open = opens.Pop();
                --depth[Kind(text[open])];
            } while (Kind(text[open]) != kind);
            index[open] = start + 1;
            index[start] = open + 1;
            unmatched -= 2;
        }

        var errors = new List<(int, string)>(unmatched);
        if (unmatched > 0)
            for (int i = 0; i < text.Length; ++i)
                if (index[i] == Unmatched)
                    errors.Add((i, text[i] switch
                    {
                        '(' => "Expected ')' to match '('",
                        '[' => "Expected ']' to match '['",
                        '{' => "Expected '}' to match '{'",
                        ')' => "Expected '(' before ')'",
                        ']' => "Expected '[' before ']'",
                        _ => "Expected '{' before '}'"
                    }));
        Errors = errors;
    }

    internal (int At, int Mate)? AtCaret(int offset)
    {
        if ((uint)offset >= (uint)index.Length) return null;
        int at = offset > 0 && IsBracket(index[offset - 1]) ? offset - 1 : offset;
        int value = index[at];
        return IsBracket(value) ? (at, value == Unmatched ? -1 : value - 1) : null;
    }

    internal bool InCode(int offset) => (uint)offset < (uint)index.Length && index[offset] != Hidden;
    private static bool IsBracket(int value) => value == Unmatched || value > 0;
    private static bool IdentifierPart(char c) => c == '_' || char.IsLetterOrDigit(c);
    private static int Kind(char c) => c switch { '(' or ')' => 0, '[' or ']' => 1, '{' or '}' => 2, _ => -1 };

    private static int AfterNewline(string text, int i) =>
        text[i] == '\r' && i + 1 < text.Length && text[i + 1] == '\n' ? i + 2 : i + 1;

    private static int LineCommentEnd(string text, int i)
    {
        while (i < text.Length)
        {
            if (text[i] is not ('\r' or '\n')) { ++i; continue; }
            bool continued = text[i - 1] == '\\';
            i = AfterNewline(text, i);
            if (!continued) return i;
        }
        return text.Length + 1;
    }

    private static int QuoteEnd(string text, int i, char quote)
    {
        bool escaped = false;
        while (i < text.Length)
        {
            char c = text[i++];
            // Line splicing precedes escape processing. If the last two
            // characters are backslashes, the first still escapes the next line.
            if (c == '\\' && i < text.Length && text[i] is '\r' or '\n')
            {
                i = AfterNewline(text, i);
                continue;
            }
            if (c is '\r' or '\n') return AfterNewline(text, i - 1);
            if (!escaped && c == quote) return i;
            escaped = !escaped && c == '\\';
        }
        return text.Length + 1;
    }

    private static int RawEnd(string text, int start)
    {
        // A C++ raw-string delimiter is at most sixteen basic characters.
        int body = start;
        while (body < text.Length && text[body] != '(')
        {
            if (body - start == 16 || text[body] is <= ' ' or > '~' or ')' or '\\') return 0;
            ++body;
        }
        if (body == text.Length) return text.Length + 1;
        var delimiter = text.AsSpan(start, body - start);
        for (int i = body + 1; i < text.Length - delimiter.Length - 1; ++i)
            if (text[i] == ')' && text[i + delimiter.Length + 1] == '"'
                && text.AsSpan(i + 1, delimiter.Length).SequenceEqual(delimiter))
                return i + delimiter.Length + 2;
        return text.Length + 1;
    }
}
