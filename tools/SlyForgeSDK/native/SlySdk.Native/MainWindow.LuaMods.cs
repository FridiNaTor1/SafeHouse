using System.IO;
using System.Text.RegularExpressions;
using System.Windows.Threading;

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

    private void EnsureLuaProject()
    {
        if (IsGuestProject)
            throw new InvalidOperationException(T("Gebruik Project → Leeg project voor Lua. Je C++-mod blijft ongewijzigd.",
                "Choose Project → Blank project for Lua. Your C++ mod stays unchanged."));
    }

    private void OpenLuaModStarter()
    {
        EnsureLuaProject();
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
            if (ChooseModExportPath(archive) is not { } destination) return;
            buildingLuaMod = true;
            UpdateExportControl();
            var replacements = GetTextureReplacements(archive);
            await SafeHouseLuaMods.Build(archive, game, drafts, replacements, destination);
            RecordPackageExport(destination, archive);
            LogBuild(T($"Lua-mod geëxporteerd · {destination}", $"Lua mod exported · {destination}"));
        }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            buildingLuaMod = false;
            UpdateExportControl();
        }
    }

    private static bool IsLuaRuntimeOutput(string line) => line.StartsWith(LuaOutputPrefix, StringComparison.Ordinal);

    private void QueueLuaRuntimeOutput(ProjectArchive? source, string line, SafeHouseLuaLibraries.SourceMap? sourceMap)
    {
        if (!IsLuaRuntimeOutput(line) || Dispatcher.HasShutdownStarted) return;
        Dispatcher.InvokeAsync(() => ShowLuaRuntimeOutput(source, line, sourceMap), DispatcherPriority.Background);
    }

    private void ShowLuaRuntimeOutput(ProjectArchive? source, string line, SafeHouseLuaLibraries.SourceMap? sourceMap = null)
    {
        var detail = line.IndexOf(' ', LuaOutputPrefix.Length);
        var fault = detail >= 0 && line.AsSpan(detail + 1).StartsWith("disabled: ", StringComparison.Ordinal);
        OutputLocation? location = null;
        if (fault && source is not null && ReferenceEquals(project, source) && detail > LuaOutputPrefix.Length
            && line[LuaOutputPrefix.Length..detail] == source.Manifest["id"]?.GetValue<string>())
        {
            var match = LuaErrorLine.Match(line);
            if (match.Success && int.TryParse(match.Groups[1].Value, out var number) && number > 0)
            {
                if (sourceMap?.Find(number) is { } mapped)
                {
                    if (source.ReadText(mapped.Path) == mapped.Source)
                        location = new OutputLocation(mapped.Path, mapped.Line, projectSession);
                    if (sourceMap.HasLibraries)
                        line = line[..match.Index] + $"{mapped.Path}:{mapped.Line}:" + line[(match.Index + match.Length)..];
                }
                else if (sourceMap is null && !HasLuaLibraries)
                    location = new OutputLocation(SafeHouseLuaMods.ProjectSource, number, projectSession);
            }
        }
        OutputPane.Append(line, fault ? OutputLevel.Error : OutputLevel.Info, build: true, location: location);
    }
}
