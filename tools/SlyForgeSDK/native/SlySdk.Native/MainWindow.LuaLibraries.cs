using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasLuaLibraries => project?.Entries.Keys.Any(SafeHouseLuaLibraries.IsSource) == true;

    private void ImportLuaLibraries()
    {
        EnsureLuaProject();
        var picker = new OpenFileDialog
        {
            Title = T("Importeer Lua-bibliotheken", "Import Lua libraries"),
            Filter = T("Lua-bibliotheken|*.lua", "Lua libraries|*.lua"), CheckFileExists = true, Multiselect = true
        };
        if (picker.ShowDialog(this) == true) ImportLuaLibraryFiles(picker.FileNames);
    }

    private void ImportLuaLibraryFiles(IReadOnlyList<string> files)
    {
        if (files.Count == 0) return;
        EnsureLuaProject();
        var occupied = new HashSet<string>(project?.Entries.Keys.AsEnumerable() ?? [], StringComparer.OrdinalIgnoreCase);
        var pending = new List<SafeHouseLuaLibraries.Module>();
        long bytes = project?.Entries.Where(entry => SafeHouseLuaLibraries.IsSource(entry.Key)).Sum(entry => (long)entry.Value.Length) ?? 0;
        var utf8 = new UTF8Encoding(false, true);
        foreach (var file in files)
        {
            if (!file.EndsWith(".lua", StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException(T("Kies Lua-bestanden (.lua).", "Choose Lua files (.lua)."));
            var id = SafeHouseLuaLibraries.IdFromFileStem(Path.GetFileNameWithoutExtension(file));
            var path = SafeHouseLuaLibraries.PathFor(id);
            if (!occupied.Add(path))
                throw new InvalidDataException(T($"Lua-bibliotheek '{id}' bestaat al. Kies een bestand met een andere naam.",
                    $"Lua library '{id}' already exists. Choose a file with a different name."));
            if (new FileInfo(file).Length > SafeHouseLuaLibraries.SourceLimit)
                throw LibrarySizeError();
            var source = File.ReadAllText(file, utf8);
            bytes += utf8.GetByteCount(source);
            if (bytes > SafeHouseLuaLibraries.SourceLimit) throw LibrarySizeError();
            pending.Add(new SafeHouseLuaLibraries.Module(id, path, source));
        }

        EnsureAssetProject();
        foreach (var module in pending) project!.SetText(module.Path, module.Source);
        modified = true;
        UpdateTree();
        RefreshProjectOverview();
        var opened = pending[0];
        OpenText(opened.Path);
        FilterRows();
        UpdateLuaDebuggerControls();
        Log(T($"Lua-bibliotheek geïmporteerd · gebruik require(\"{opened.Id}\") in Runtime.lua.",
            $"Lua library imported · use require(\"{opened.Id}\") in Runtime.lua."));

        InvalidDataException LibrarySizeError() => new(T("De Lua-bibliotheken overschrijden de SafeHouse-limiet van 64 KiB.",
            "The Lua libraries exceed the SafeHouse limit of 64 KiB."));
    }

    private void AddLuaLibrariesMenu(ContextMenu menu)
    {
        var paths = project?.Entries.Keys.Where(SafeHouseLuaLibraries.IsSource).Order(StringComparer.Ordinal).ToArray() ?? [];
        if (paths.Length == 0) return;
        bool canInsert = current == "scripts" && !CodeEditor.IsReadOnly && sourcePath is { } source
            && (source == SafeHouseLuaMods.ProjectSource || SafeHouseLuaLibraries.IsSource(source));
        var libraries = new MenuItem { Header = canInsert ? T("Voeg Lua-bibliotheekaanroep in", "Insert Lua library import")
            : T("Kopieer Lua-bibliotheekaanroep", "Copy Lua library import") };
        foreach (var path in paths)
        {
            string id;
            try { id = SafeHouseLuaLibraries.IdFromPath(path); }
            catch (ArgumentException) { continue; }
            if (sourcePath == path) continue;
            var call = $"local library_{id} = require(\"{id}\")";
            var item = new MenuItem { Header = id.Replace("_", "__"), ToolTip = call };
            item.Click += (_, _) => Try(() =>
            {
                if (!canInsert)
                {
                    Clipboard.SetText(call);
                    return;
                }
                if (CodeEditor.IsReadOnly || sourcePath is not { } target
                    || (target != SafeHouseLuaMods.ProjectSource && !SafeHouseLuaLibraries.IsSource(target))) return;
                CodeEditor.Document.Insert(0, call + "\n");
                CodeEditor.Focus();
            });
            libraries.Items.Add(item);
        }
        if (libraries.Items.Count > 0) menu.Items.Add(libraries);
    }
}
