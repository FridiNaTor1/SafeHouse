using System.IO;
using System.Text;

namespace SlySdk.Native;

public partial class ShaderLibraryEditor
{
    internal void VerifyLooseFiles(string output)
    {
        if (!SmokeProbe || !OpenLoose.IsEnabled || SaveLoose.IsEnabled) throw new InvalidOperationException("Unexpected file controls.");
        string folder = Directory.CreateDirectory(Path.Combine(output, "glsl-" + Guid.NewGuid().ToString("N"))).FullName;
        string original = Path.Combine(folder, "proof.glsl");
        string saved = Path.Combine(folder, "saved.glsl");
        const string key = "lib/proof.glsl";
        const string author = "// Å · 光\r\nvec3 local(vec3 c){return c;}\r\n";
        static bool Unexpected(string name) => throw new InvalidOperationException("Unexpected confirmation " + name);
        File.WriteAllText(original, author, new UTF8Encoding(true));
        if (!ImportLoose(original, Unexpected) || !Equals(Libraries.SelectedItem, key) || Source.Text != author ||
            !SaveLoose.IsEnabled || draft.Queued != 0 || !ExportLoose(saved, Unexpected) ||
            !File.ReadAllBytes(saved).SequenceEqual(File.ReadAllBytes(original)))
            throw new InvalidDataException("Loose GLSL roundtrip.");
        File.WriteAllText(saved, "keep");
        if (ExportLoose(saved, _ => false) || File.ReadAllText(saved) != "keep" ||
            !ExportLoose(saved, path => path == saved) || File.ReadAllText(saved) != author)
            throw new InvalidDataException("GLSL save confirmation.");
        string changed = Path.Combine(folder, "changed.glsl");
        File.WriteAllText(changed, "draft");
        bool conflict = false;
        try { ExportLoose(changed, path => { File.WriteAllText(path, "new work"); return true; }); }
        catch (InvalidDataException) { conflict = true; }
        if (!conflict || File.ReadAllText(changed) != "new work")
            throw new InvalidDataException("GLSL save lost newer work.");
        Source.Document.Insert(0, "// unsaved\n");
        string pending = Source.Text;
        if (ImportLoose(original, _ => false) || Source.Text != pending || draft.Read(key) != pending ||
            !ImportLoose(original, name => name == key) || Source.Text != author)
            throw new InvalidDataException("GLSL import confirmation.");
        Source.Document.UndoStack.Undo();
        if (Source.Text != pending || draft.Read(key) != pending) throw new InvalidDataException("GLSL replacement undo.");
        string unchanged = draft.Encode();
        void Refuse(string path, byte[] bad)
        {
            File.WriteAllBytes(path, bad);
            try { ImportLoose(path, Unexpected); }
            catch (Exception issue) when (issue is InvalidDataException or DecoderFallbackException)
            {
                if (draft.Encode() == unchanged && Equals(Libraries.SelectedItem, key) && Source.Text == pending) return;
            }
            throw new InvalidDataException("Invalid import changed a draft or was accepted.");
        }
        Refuse(original, [0xff, 0x80]);
        Refuse(original, "a\0b"u8.ToArray());
        Refuse(original, "#include \"../external.glsl\"\n"u8.ToArray());
        Refuse(original, "#include \"lib/missing.glsl\"\n"u8.ToArray());
        Refuse(original, LooseUtf8.GetBytes(new string('x', GuestShaders.MaxFileBytes)));
        Refuse(original, new byte[GuestShaders.MaxFileBytes + 1]);
        Refuse(Path.Combine(folder, "bad.zip"), "zip"u8.ToArray());
        File.Copy(saved, original, true);
        const string reference = "#include \"lib/proof.glsl\"\n// #include \"../ignored.glsl\"\n";
        string linked = Path.Combine(folder, "linked.glsl");
        File.WriteAllText(linked, reference);
        if (!ImportLoose(linked, Unexpected) || Source.Text != reference || draft.Read(key) != pending || draft.Queued != 0)
            throw new InvalidDataException("Local include changed the linked source or staged a directive.");
    }
}
