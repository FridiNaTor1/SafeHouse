using System.IO;
using System.Text.RegularExpressions;
using System.Windows.Threading;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool buildingLuaMod;
    private int projectSession;
    private const string LuaOutputPrefix = "mods: Lua ";
    private static readonly Regex LuaErrorLine = new(@"scripts/main\.lua:([0-9]+):", RegexOptions.CultureInvariant);
    private bool HasLuaMod => project?.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource) == true;
    private string LuaRuntimeRequired => T("Koppel een SafeHouse-runtime met Sly 3 Lua API 1 op het startscherm.",
        "Connect a SafeHouse runtime with Sly 3 Lua API 1 on Welcome.");

    private void OpenLuaModStarter()
    {
        EnsureAssetProject();
        var archive = project!;
        if (!archive.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource))
        {
            archive.SetText(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.StarterSource);
            modified = true;
            UpdateTree();
            UpdateExportControl();
            RefreshProjectOverview();
        }
        OpenText(SafeHouseLuaMods.ProjectSource);
    }

    private async void ExportLuaMod()
    {
        if (buildingLuaMod || project is not { } archive) return;
        try
        {
            var game = activeInstallation;
            var drafts = worldEdits.Where(edit => edit.Region == game?.Region).ToArray();
            if (worldEdits.Count > 0 && drafts.Length == 0)
                throw new InvalidOperationException(T("Kies op Start de editie van de wereldwijzigingen.",
                    "Choose the edition of the world edits on Welcome."));
            var picker = new SaveFileDialog { FileName = SafeName(archive.Name) + ".sly3mod",
                Filter = "SafeHouse mod|*.sly3mod", DefaultExt = ".sly3mod" };
            if (picker.ShowDialog(this) != true) return;
            buildingLuaMod = true;
            UpdateExportControl();
            var replacements = GetTextureReplacements(archive);
            await SafeHouseLuaMods.Build(archive, game, drafts, replacements, picker.FileName);
            RecordPackageExport(picker.FileName, archive);
            LogBuild(T($"Lua-mod geëxporteerd · {picker.FileName}", $"Lua mod exported · {picker.FileName}"));
        }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            buildingLuaMod = false;
            UpdateExportControl();
        }
    }

    private static bool IsLuaRuntimeOutput(string line) => line.StartsWith(LuaOutputPrefix, StringComparison.Ordinal);

    private void QueueLuaRuntimeOutput(ProjectArchive? source, string line)
    {
        if (!IsLuaRuntimeOutput(line) || Dispatcher.HasShutdownStarted) return;
        Dispatcher.InvokeAsync(() => ShowLuaRuntimeOutput(source, line), DispatcherPriority.Background);
    }

    private void ShowLuaRuntimeOutput(ProjectArchive? source, string line)
    {
        var detail = line.IndexOf(' ', LuaOutputPrefix.Length);
        var fault = detail >= 0 && line.AsSpan(detail + 1).StartsWith("disabled: ", StringComparison.Ordinal);
        OutputLocation? location = null;
        if (fault && source is not null && ReferenceEquals(project, source))
        {
            var match = LuaErrorLine.Match(line);
            if (match.Success && int.TryParse(match.Groups[1].Value, out var number) && number > 0)
                location = new OutputLocation(SafeHouseLuaMods.ProjectSource, number, projectSession);
        }
        OutputPane.Append(line, fault ? OutputLevel.Error : OutputLevel.Info, build: true, location: location);
    }
}
