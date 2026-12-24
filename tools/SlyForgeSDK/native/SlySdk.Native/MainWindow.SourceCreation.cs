using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static bool IsNativeSource(string path) => path.StartsWith("native/", StringComparison.OrdinalIgnoreCase)
        && Path.GetExtension(path).ToLowerInvariant() is ".cpp" or ".h" or ".hpp";

    private ContextMenu CreateSourceMenu()
    {
        var menu = new ContextMenu();
        Add(T("Nieuwe Lua-bron…", "New Lua source…"), () => NewSource(".lua"));
        Add(T("Nieuw JSON-bestand…", "New JSON file…"), () => NewSource(".json"));
        Add(T("Nieuwe C++-bron…", "New C++ source…"), () => NewSource(".cpp"));
        Add(T("Nieuwe C++-header…", "New C++ header…"), () => NewSource(".hpp"));
        menu.Items.Add(new Separator());
        Add(T("Voeg speelbare Lua-wereldhook toe", "Add playable Lua world hook"), OpenLuaModStarter);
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
        var menu = CreateSourceMenu();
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
            Text = extension is ".cpp" or ".hpp"
                ? T("C++-bron voor de SafeHouse-codebase. Je project bewaart de bron. Bouw de runtime met SafeHouse om C++ uit te voeren.",
                    "C++ source for the SafeHouse codebase. The project keeps the source. Build the runtime with SafeHouse to execute C++.")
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
            ".cpp" => "// SafeHouse source\n",
            _ => "#pragma once\n"
        });
    }

    private string AddProjectSource(string fileName, string extension, string source)
    {
        var folder = extension switch
        {
            ".lua" => "scripts",
            ".json" => "data",
            ".cpp" or ".h" or ".hpp" => "native",
            _ => throw new InvalidDataException(T("Onbekend bronbestandstype.", "Unknown source file type."))
        };
        EnsureAssetProject();
        var archive = project!;
        var name = SafeName(fileName);
        var path = $"{folder}/{name}{extension}";
        for (int copy = 2; archive.Entries.Keys.Contains(path, StringComparer.OrdinalIgnoreCase) || !IsProjectScriptFile(path); copy++)
            path = $"{folder}/{name}-{copy}{extension}";
        archive.SetText(path, source);
        modified = true;
        UpdateTree();
        OpenText(path);
        FilterRows();
        return path;
    }
}
