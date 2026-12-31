using Microsoft.Win32;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;

namespace SlySdk.Native;

public partial class ShaderLibraryEditor
{
    private readonly ProjectArchive fileSource;
    private readonly HashSet<string> fileSignatures = new(StringComparer.Ordinal);
    private static readonly UTF8Encoding LooseUtf8 = new(false, true);

    private bool ConfirmOverwrite(string name) =>
        MessageBox.Show(this, T($"Vervang de bestaande inhoud van {name}?", $"Replace the existing contents of {name}?"),
            Title, MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) == MessageBoxResult.Yes;

    private void FileAction(Action action)
    {
        try { action(); }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException
            or ArgumentException or NotSupportedException or InvalidOperationException or System.Runtime.InteropServices.COMException)
        {
            Feedback.Text = issue switch
            {
                InvalidDataException => issue.Message,
                DecoderFallbackException or EncoderFallbackException =>
                    T("Ongeldige tekst. Gebruik UTF-8.", "Invalid text. Use UTF-8."),
                _ => T("Bestand niet verwerkt. Controleer pad en toegangsrechten.", "File operation failed. Check the path and access rights.")
            };
        }
    }

    private void OpenLooseFile(object sender, RoutedEventArgs args) => FileAction(() =>
    {
        var dialog = new OpenFileDialog { Filter = "GLSL (*.glsl)|*.glsl", DefaultExt = ".glsl",
            CheckFileExists = true, Multiselect = false, RestoreDirectory = true, AddToRecent = false };
        if (dialog.ShowDialog(this) == true && ImportLoose(dialog.FileName, ConfirmOverwrite))
        {
            Feedback.Text = needsCopy
                ? T("Module geopend. Maak een kopie om verder te werken.", "Module opened. Create a copy to continue.")
                : T("Module geopend. Pas toe om het project bij te werken.", "Module opened. Apply to update the project.");
            Source.Focus();
        }
    });

    private void SaveLooseFile(object sender, RoutedEventArgs args) => FileAction(() =>
    {
        if (Libraries.SelectedItem is not string key) return;
        var dialog = new SaveFileDialog { Filter = "GLSL (*.glsl)|*.glsl", DefaultExt = ".glsl", AddExtension = true,
            FileName = Path.GetFileName(key), OverwritePrompt = false, RestoreDirectory = true, AddToRecent = false };
        if (dialog.ShowDialog(this) == true && ExportLoose(dialog.FileName, ConfirmOverwrite))
            Feedback.Text = T("Los bestand opgeslagen. Project ongewijzigd.", "Standalone file saved. Project unchanged.");
    });

    private void CheckLoose(string key, string text)
    {
        if (text.Contains('\0') || text.Contains('\uFEFF'))
            throw new InvalidDataException(T("Gebruik UTF-8 zonder ingesloten BOM of NUL.", "Use UTF-8 without embedded BOM or NUL."));
        // Never resolve a directive via the file system, even for an adjacent file.
        var body = Regex.Replace(text, @"//[^\r\n]*|/\*[\s\S]*?\*/", " ", RegexOptions.NonBacktracking);
        bool inCode = false;
        foreach (var line in body.ReplaceLineEndings("\n").Split('\n'))
        {
            if (string.IsNullOrWhiteSpace(line)) continue;
            if (!line.Contains('#')) { inCode = true; continue; }
            var include = Regex.Match(line, "^[ \\t]*#include[ \\t]+\"(lib/[a-z][a-z0-9_]{0,31}\\.glsl)\"[ \\t]*$");
            if (inCode || !include.Success || include.Groups[1].Value == key || !draft.Names.Contains(include.Groups[1].Value))
                throw new InvalidDataException(T("Alleen includes van bestaande projectmodules bovenaan zijn toegestaan.",
                    "Only includes of existing project modules at the top are allowed."));
        }
    }

    private bool ImportLoose(string path, Func<string, bool> confirm)
    {
        string key = "lib/" + Path.GetFileName(path);
        if (!draft.Enabled || !GuestShaderPipeline.ValidLibraryName(key))
            throw new InvalidDataException(T("Gebruik naam.glsl met 1–32 tekens. Begin met a–z, daarna a–z, 0–9 of _.",
                "Use name.glsl with 1–32 characters. Start with a–z, then a–z, 0–9 or _."));
        bool existing = draft.Names.Contains(key);
        if (!existing && !draft.CanAdd(key)) throw new InvalidDataException(T("Maximaal 8 modules.", "Up to 8 modules."));
        byte[] raw;
        using (var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            if (stream.Length > GuestShaders.MaxFileBytes) throw new InvalidDataException("GLSL · 16 KiB UTF-8");
            raw = new byte[(int)stream.Length];
            stream.ReadExactly(raw);
        }
        bool bom = raw.AsSpan().StartsWith(Encoding.UTF8.Preamble);
        string text = LooseUtf8.GetString(raw.AsSpan(bom ? 3 : 0));
        CheckLoose(key, text);

        // Account for escaping, staged includes and signatures before touching the author's document.
        var candidate = fileSource.Snapshot();
        var graph = GuestShaderPipeline.Parse(draft.Encode());
        graph["libraries"]!.AsObject()[key] = text;
        void Stage(string name, string body)
        {
            bool signed = candidate.Entries[name].AsSpan().StartsWith(Encoding.UTF8.Preamble);
            string encoded = signed ? "\uFEFF" + body : body;
            if (LooseUtf8.GetByteCount(encoded) > GuestShaders.MaxFileBytes)
                throw new InvalidDataException(name + " · 16 KiB UTF-8");
            candidate.SetText(name, encoded);
        }
        Stage(GuestShaders.Pipeline, GuestShaderPipeline.Encode(graph));
        foreach (var (name, body) in draft.Changes())
            if (name != GuestShaders.Pipeline) Stage(name, body);
        _ = GuestShaders.DraftSectionBytes(candidate);
        if (existing && !confirm(key)) return false;
        if (!existing) draft.Add(key);
        if (documents.TryGetValue(key, out var document) && document.Text != text)
            document.Replace(0, document.TextLength, text);
        draft.Replace(key, text);
        if (bom) fileSignatures.Add(key); else fileSignatures.Remove(key);
        RefreshNames(key);
        return true;
    }

    private bool ExportLoose(string path, Func<string, bool> confirm)
    {
        if (Libraries.SelectedItem is not string key) return false;
        if (!Path.GetExtension(path).Equals(".glsl", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(T("Kies een .glsl-bestand.", "Choose a .glsl file."));
        string text = draft.Read(key);
        byte[] bytes = LooseUtf8.GetBytes(fileSignatures.Contains(key) ? "\uFEFF" + text : text);
        if (bytes.Length > GuestShaders.MaxFileBytes) throw new InvalidDataException("GLSL · 16 KiB UTF-8");
        CheckLoose(key, text);
        var file = new FileInfo(path);
        bool replace = file.Exists;
        var modified = file.LastWriteTimeUtc;
        long length = replace ? file.Length : 0;
        if (replace && !confirm(file.FullName)) return false;
        string temp = Path.Combine(file.DirectoryName!, "." + Guid.NewGuid().ToString("N") + ".tmp");
        bool owned = false;
        try
        {
            using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                owned = true;
                stream.Write(bytes);
                stream.Flush(true);
            }
            if (replace)
            {
                file.Refresh();
                if (!file.Exists || file.LastWriteTimeUtc != modified || file.Length != length ||
                    file.Attributes.HasFlag(FileAttributes.ReparsePoint))
                    throw new InvalidDataException(T("Doel gewijzigd of gekoppeld. Kies een andere naam.", "Target changed or linked. Choose a different name."));
                File.Replace(temp, file.FullName, null);
            }
            else File.Move(temp, file.FullName);
            owned = false;
            return true;
        }
        finally { if (owned) File.Delete(temp); }
    }
}
