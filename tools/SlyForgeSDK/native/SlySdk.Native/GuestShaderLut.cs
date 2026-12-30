using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// .cube is an import format only. Projects and packages carry a bounded grid,
// never a file reference. Shared by Windows and the data-only SDK targets.
internal static class GuestShaderLut
{
    internal const int Limit = 12 * 1024 * 1024;
    internal const string MixKey = "gradeLut";
    internal sealed record Cube(int Size, string Hex);
    private static readonly UTF8Encoding Utf8 = new(false, true);

    internal static Task<Cube> Read(string path, bool nl, CancellationToken token) => Task.Run(async () =>
    {
        token.ThrowIfCancellationRequested();
        if (!string.Equals(Path.GetExtension(path), ".cube", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(nl ? "Kies een .cube-bestand." : "Choose a .cube file.");
        byte[] bytes;
        await using (var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 65536,
            FileOptions.Asynchronous | FileOptions.SequentialScan))
        {
            CheckLength(file.Length, nl);
            bytes = new byte[(int)file.Length];
            await file.ReadExactlyAsync(bytes, token).ConfigureAwait(false);
        }
        return Parse(bytes, nl, token);
    }, token);

    private static void CheckLength(long length, bool nl)
    {
        if (length is <= 0 or > Limit)
            throw new InvalidDataException(nl ? "Kies een niet-leeg bestand van maximaal 12 MiB." :
                "Choose a non-empty file up to 12 MiB.");
    }

    private static ReadOnlySpan<char> Next(ref ReadOnlySpan<char> line)
    {
        line = line.TrimStart();
        int i = 0;
        while (i < line.Length && !char.IsWhiteSpace(line[i])) ++i;
        var word = line[..i];
        line = line[i..];
        return word;
    }

    // Reject locale-specific decimal marks, grouping, hex, NaN and Infinity.
    private static bool Scalar(ReadOnlySpan<char> token, out double value)
    {
        value = 0;
        if (token.Length is 0 or > 64) return false;
        foreach (char c in token)
            if (!char.IsAsciiDigit(c) && c is not ('+' or '-' or '.' or 'e' or 'E')) return false;
        return double.TryParse(token, NumberStyles.AllowLeadingSign | NumberStyles.AllowDecimalPoint |
            NumberStyles.AllowExponent, CultureInfo.InvariantCulture, out value) && value is >= 0 and <= 1;
    }

    internal static Cube Parse(byte[] bytes, bool nl = false, CancellationToken token = default)
    {
        token.ThrowIfCancellationRequested();
        CheckLength(bytes.Length, nl);
        string text;
        try { text = Utf8.GetString(bytes); }
        catch (DecoderFallbackException)
        {
            throw new InvalidDataException(nl ? "Het bestand is geen geldige UTF-8-tekst." : "The file is not valid UTF-8 text.");
        }
        ReadOnlySpan<char> input = text.AsSpan();
        if (input.StartsWith("\uFEFF")) input = input[1..];
        int number = 0, size = 0, used = 0;
        double[] rgb = [];
        bool title = false, low = false, high = false;
        InvalidDataException Error(string dutch, string english) =>
            new(nl ? $"Regel {number} · {dutch}" : $"Line {number} · {english}");
        while (!input.IsEmpty)
        {
            if ((++number & 255) == 1) token.ThrowIfCancellationRequested();
            int split = input.IndexOfAny('\r','\n');
            var line = split < 0 ? input : input[..split];
            int skip = split >= 0 && input[split..].StartsWith("\r\n") ? 2 : 1;
            input = split < 0 ? default : input[(split + skip)..];
            if (line.IndexOfAny('\0','\uFEFF') >= 0)
                throw Error("Onverwachte NUL of BOM.", "Unexpected NUL or BOM.");
            line = line.Trim();
            if (line.IsEmpty || line[0] == '#') continue;
            if (line.StartsWith("TITLE") && line.Length > 5 && char.IsWhiteSpace(line[5]))
            {
                var body = line[5..].TrimStart();
                int closing = body.Length >= 2 && body[0] == '"' ? body[1..].IndexOf('"') + 1 : 0;
                if (title || used != 0 || closing == 0 ||
                    !(body[(closing+1)..].TrimStart().IsEmpty || body[(closing+1)..].TrimStart()[0] == '#'))
                    throw Error("Gebruik één TITLE met dubbele aanhalingstekens vóór de tabel.",
                        "Use a single double-quoted TITLE before the table.");
                title = true;
                continue;
            }
            int comment = line.IndexOf('#');
            if (comment >= 0) line = line[..comment].TrimEnd();
            var first = Next(ref line);
            if (first.SequenceEqual("LUT_3D_SIZE"))
            {
                var n = Next(ref line);
                if (size != 0 || !line.IsEmpty || n.Length is 0 or > 64 ||
                    n.IndexOfAnyExceptInRange('0', '9') >= 0 ||
                    !int.TryParse(n, NumberStyles.None, CultureInfo.InvariantCulture, out size) || size is < 2 or > 65)
                    throw Error("Geef één LUT_3D_SIZE van 2 t/m 65 op.", "Use one LUT_3D_SIZE from 2 to 65.");
                rgb = new double[size * size * size * 3];
                continue;
            }
            if (first.SequenceEqual("DOMAIN_MIN") || first.SequenceEqual("DOMAIN_MAX"))
            {
                bool minimum = first.SequenceEqual("DOMAIN_MIN");
                if (used != 0 || (minimum ? low : high))
                    throw Error("Dubbele of te late domeingrens.", "Duplicate or misplaced domain.");
                for (int c = 0; c < 3; c++)
                    if (!Scalar(Next(ref line), out double edge) || edge != (minimum ? 0 : 1))
                        throw Error("Alleen DOMAIN_MIN 0 0 0 en DOMAIN_MAX 1 1 1 zijn geldig.",
                            "Only DOMAIN_MIN 0 0 0 and DOMAIN_MAX 1 1 1 are supported.");
                if (!line.IsEmpty) throw Error("Verwacht drie domeinwaarden.", "Expected three domain values.");
                if (minimum) low = true; else high = true;
                continue;
            }
            if (size == 0) throw Error("Gebruik een 3D-tabel met LUT_3D_SIZE.", "Use a 3D table with LUT_3D_SIZE.");
            if (used == rgb.Length) throw Error("Te veel tabelrijen.", "Too many table rows.");
            if (!Scalar(first, out rgb[used]) || !Scalar(Next(ref line), out rgb[used+1]) ||
                !Scalar(Next(ref line), out rgb[used+2]) || !line.IsEmpty)
                throw Error("Geef drie RGB-waarden van 0 t/m 1 op.", "Expected three RGB values from 0 to 1.");
            used += 3;
        }
        if (size == 0 || used != rgb.Length)
            throw Error("Onvolledige 3D-tabel.", "Incomplete 3D table.");
        token.ThrowIfCancellationRequested();
        return new Cube(size, Resample(rgb, size));
    }

    private static string Resample(double[] values, int n)
    {
        static double Mix(double a, double b, double t) => a + (b - a) * t;
        var result = new byte[9*9*9*3];
        int index = 0;
        for (int b = 0; b < 9; ++b)
        for (int g = 0; g < 9; ++g)
        for (int r = 0; r < 9; ++r)
        {
            double x = r*(n-1)/8.0, y = g*(n-1)/8.0, z = b*(n-1)/8.0;
            int x0 = Math.Min((int)x, n-2), y0 = Math.Min((int)y, n-2), z0 = Math.Min((int)z, n-2);
            int k = ((z0*n+y0)*n+x0)*3;
            for (int c = 0; c < 3; c++, k++)
            {
                double Red(int at) => Mix(values[at], values[at+3], x-x0);
                double Green(int at) => Mix(Red(at), Red(at+3*n), y-y0);
                double level = Mix(Green(k), Green(k+3*n*n), z-z0);
                result[index++] = (byte)Math.Clamp(Math.Floor(level*255 + .5000000001), 0, 255);
            }
        }
        return Convert.ToHexStringLower(result);
    }

    // Only splice the selected property. Preserve whitespace, key order, escaped
    // Unicode, comments inside shader strings and all other original JSON tokens.
    internal static string Replace(string original, string? hex)
    {
        if (hex != null && !GuestShaderPipeline.ValidLut(hex))
            throw new InvalidDataException("Expected 729 lowercase RRGGBB entries.");
        return Splice(original, false, hex == null ? null : "\"" + hex + "\"");
    }

    internal static string Mix(string original, double? value) =>
        Splice(original, true, value?.ToString("R", CultureInfo.InvariantCulture));

    private static string Splice(string original, bool mix, string? literal)
    {
        _ = GuestShaderPipeline.Parse(original);
        int bom = original.StartsWith('\uFEFF') ? 1 : 0;
        var bytes = Utf8.GetBytes(original[bom..]);
        var read = new Utf8JsonReader(bytes);
        read.Read();
        if (mix)
        {
            while (read.Read() && read.TokenType == JsonTokenType.PropertyName)
            {
                bool found = read.ValueTextEquals("params");
                read.Read();
                if (found) break;
                read.Skip();
            }
        }
        string name = mix ? MixKey : "lut";
        int last = (int)read.BytesConsumed;
        bool any = false;
        string Result(int start, int end, string? replacement)
        {
            string next = original[..(bom + Utf8.GetCharCount(bytes, 0, start))] + replacement +
                original[(bom + Utf8.GetCharCount(bytes, 0, end))..];
            _ = GuestShaderPipeline.Parse(next);
            return next;
        }
        while (read.Read() && read.TokenType == JsonTokenType.PropertyName)
        {
            int keyAt = (int)read.TokenStartIndex;
            bool found = read.ValueTextEquals(name);
            read.Read();
            int valueAt = (int)read.TokenStartIndex;
            read.Skip();
            int end = (int)read.BytesConsumed;
            if (found)
            {
                if (literal != null) return Result(valueAt, end, literal);
                if (any) return Result(last, end, null);
                if (read.Read() && read.TokenType == JsonTokenType.PropertyName)
                    return Result(keyAt, (int)read.TokenStartIndex, null);
                return Result(keyAt, end, null);
            }
            last = end;
            any = true;
        }
        return literal == null ? original : Result(last, last, (any ? "," : "") + "\"" + name + "\":" + literal);
    }
}
