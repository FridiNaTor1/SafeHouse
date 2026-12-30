using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static bool IsNativeSource(string path) =>
        (path.StartsWith("native/", StringComparison.OrdinalIgnoreCase)
         || path.StartsWith("src/", StringComparison.OrdinalIgnoreCase)
         || path.StartsWith("include/", StringComparison.OrdinalIgnoreCase))
        && Path.GetExtension(path).ToLowerInvariant() is ".cpp" or ".c" or ".h" or ".hpp";

    private ContextMenu CreateClassicSourceMenu()
    {
        var menu = new ContextMenu();
        Add(T("Nieuwe Lua-bron…", "New Lua source…"), () => NewSource(".lua"));
        Add(T("Nieuw JSON-bestand…", "New JSON file…"), () => NewSource(".json"));
        Add(T("Nieuwe C++-bron…", "New C++ source…"), () => NewSource(".cpp"));
        Add(T("Nieuwe C++-header…", "New C++ header…"), () => NewSource(".hpp"));
        menu.Items.Add(new Separator());
        Add(T("Voeg speelbare Lua-wereldhook toe", "Add playable Lua world hook"), OpenLuaModStarter);
        Add(T("Importeer Lua-bibliotheken…", "Import Lua libraries…"), ImportLuaLibraries);
        AddLuaLibrariesMenu(menu);
        Add(T("Importeer bronbestand…", "Import source file…"), ImportScript);
        return menu;

        void Add(string title, Action action)
        {
            var item = new MenuItem { Header = title };
            item.Click += (_, _) => Try(action);
            menu.Items.Add(item);
        }
    }

    private void OpenSourceMenu(object sender, RoutedEventArgs e)
    {
        if (sender is not Button button) return;
        var menu = ExplorerSourceMenu();
        menu.PlacementTarget = button;
        menu.Placement = PlacementMode.Bottom;
        menu.IsOpen = true;
    }

    private void NewSource(string extension)
    {
        var body = new StackPanel { Margin = new Thickness(16) };
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = T("Nieuw bronbestand", "New source file"),
            Content = body, Width = 388, SizeToContent = SizeToContent.Height, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = (Brush)FindResource("Panel"),
            Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize
        };
        var filename = new TextBox { Text = T("NieuwBestand", "NewSource") + extension, MaxLength = 100, Margin = new Thickness(0, 3, 0, 8) };
        var label = T("Bestandsnaam", "File name");
        AutomationProperties.SetName(filename, label);
        body.Children.Add(new TextBlock { Text = label });
        body.Children.Add(filename);
        var info = new TextBlock
        {
            Text = extension is ".cpp" or ".hpp" or ".c" or ".h"
                ? IsGuestProject
                    ? T("De mod bewaart bronbestanden in src en headers in include.",
                        "The mod stores source files in src and headers in include.")
                    : T("Dit .slyn-project bewaart de bewerkbare bron. Kies Project → Nieuwe C++-mod voor WebAssembly.",
                        "This .slyn project stores editable source. Choose Project → New C++ mod for WebAssembly.")
                : T("Het bestand wordt bij je .slyn-project opgeslagen.", "The file is saved with your .slyn project."),
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"), Margin = new Thickness(0, 0, 0, 10)
        };
        body.Children.Add(info);
        var create = new Button
        {
            Content = T("Bestand maken", "Create file"), IsDefault = true,
            Style = (Style)FindResource("Primary"), HorizontalAlignment = HorizontalAlignment.Right
        };
        create.Click += (_, _) => { if (!string.IsNullOrWhiteSpace(filename.Text)) dialog.DialogResult = true; };
        body.Children.Add(create);
        dialog.Loaded += (_, _) =>
        {
            filename.Focus();
            filename.Select(0, filename.Text.Length - extension.Length);
        };
        if (dialog.ShowDialog() != true) return;
        AddProjectSource(Path.GetFileNameWithoutExtension(filename.Text.Trim()), extension, extension switch
        {
            ".lua" => "local Module = {}\n\nreturn Module\n",
            ".json" => "{}\n",
            ".c" or ".cpp" => "// Mod source\n",
            _ => "#pragma once\n"
        });
    }

    private string AddProjectSource(string fileName, string extension, string source)
    {
        if (IsGuestProject && extension is not (".cpp" or ".hpp" or ".c" or ".h"))
            throw new InvalidOperationException(T(
                "Voeg hier een C- of C++-bestand toe. Kies Project → Leeg project voor Lua en JSON.",
                "Add a C or C++ file here. Choose Project → Blank project for Lua and JSON."));
        var folder = extension switch
        {
            ".lua" => "scripts",
            ".json" => "data",
            ".c" or ".cpp" => IsGuestProject ? "src" : "native",
            ".h" or ".hpp" => IsGuestProject ? "include" : "native",
            _ => throw new InvalidDataException(T("Onbekend bronbestandstype.", "Unknown source file type."))
        };
        EnsureAssetProject();
        var archive = project!;
        var name = SafeName(fileName);
        var path = $"{folder}/{name}{extension}";
        for (int copy = 2; archive.Entries.Keys.Contains(path, StringComparer.OrdinalIgnoreCase) || !IsProjectScriptFile(path); copy++)
            path = $"{folder}/{name}-{copy}{extension}";
        if (IsGuestProject && IsNativeSource(path) && !GuestWorkspace.Source(path))
            throw new InvalidDataException(T("Gebruik enkel letters A-Z, cijfers, streepjes en underscores in de bestandsnaam.",
                "Use only letters A-Z, digits, hyphens and underscores in the filename."));
        archive.SetText(path, source);
        modified = true;
        UpdateTree();
        OpenText(path);
        FilterRows();
        return path;
    }
}
