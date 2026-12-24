using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record HelpChapter(string Id, string Dutch, string English);
    private static readonly HelpChapter[] HelpChapters =
    [
        new("SDK", "Aan de slag", "Getting started"),
        new("API", "API-referentie en hooks", "API reference and hooks"),
        new("Worlds", "Werelden en gamecode", "Worlds and game code"),
        new("Models", "Personages, schepen en objecten", "Characters, ships and objects"),
        new("Scripts", "Missies, Lua en Splice", "Missions, Lua and Splice"),
        new("Shaders", "Materialen, UV en shaders", "Materials, UVs and shaders"),
        new("Campaign", "Een eigen campagne bouwen", "Build an original campaign")
    ];
    private string helpChapter = "SDK";

    private string HelpTitle(HelpChapter chapter) => T(chapter.Dutch, chapter.English);

    private string HelpSource(string id) =>
        File.ReadAllText(Path.Combine(Assets, "Help", $"{id}.{settings.Language}.md"));

    private void OpenHelpChapter(string id)
    {
        if (!HelpChapters.Any(chapter => chapter.Id == id)) return;
        helpChapter = id;
        if (current != "docs") Show("docs");
        else UseText(null);
    }

    private bool HelpMatches(BrowserItem item, string query) => query.Length == 0
        || item.Label.Contains(query, StringComparison.OrdinalIgnoreCase)
        || item.Value.Contains(query, StringComparison.OrdinalIgnoreCase)
        || HelpSource(item.Value).Contains(query, StringComparison.OrdinalIgnoreCase);
}
