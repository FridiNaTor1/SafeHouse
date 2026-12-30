using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Microsoft.VisualBasic.FileIO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void AddMenuAction(ContextMenu menu, string title, Action run, bool enabled = true)
    {
        var item = new MenuItem { Header = title, IsEnabled = enabled };
        item.Click += (_, _) => Try(run);
        menu.Items.Add(item);
    }

    private void OpenRecentProject(Recent item)
    {
        if (ConfirmClose()) Try(() => Open(item.Path));
    }

    private void OpenRecentByKey(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter || RecentProjects.SelectedItem is not Recent item) return;
        OpenRecentProject(item);
        e.Handled = true;
    }

    private void SetRecentProjectMenu(object sender, ContextMenuEventArgs e)
    {
        if (sender is not ListBoxItem { DataContext: Recent item } row) return;
        PrepareRecentProjectMenu(row, item);
    }

    private ContextMenu PrepareRecentProjectMenu(ListBoxItem row, Recent item)
    {
        row.IsSelected = true;
        var exists = File.Exists(item.Path);
        var folder = Path.GetDirectoryName(item.Path);
        var menu = new ContextMenu();
        AddMenuAction(menu, T("Open project", "Open project"), () => OpenRecentProject(item), exists);
        AddMenuAction(menu, T("Tonen in Verkenner", "Show in File Explorer"), () =>
        {
            var start = File.Exists(item.Path)
                ? new ProcessStartInfo("explorer.exe") { Arguments = $"/select,\"{item.Path}\"", UseShellExecute = true }
                : new ProcessStartInfo(folder!) { UseShellExecute = true };
            using var process = Process.Start(start);
        }, exists || Directory.Exists(folder));
        menu.Items.Add(new Separator());
        AddMenuAction(menu, T("Verwijder uit recente projecten", "Remove from recent projects"), () => ForgetRecent(item));
        AddMenuAction(menu, T("Verplaats projectbestand naar Prullenbak…", "Move project file to Recycle Bin…"),
            () => TrashRecent(item), exists && Path.GetExtension(item.Path).Equals(".slyn", StringComparison.OrdinalIgnoreCase));
        row.ContextMenu = menu;
        return menu;
    }

    private void ForgetRecent(Recent item)
    {
        settings.Recent.RemoveAll(entry => string.Equals(entry.Path, item.Path, StringComparison.OrdinalIgnoreCase));
        WriteSettings();
        RecentProjects.ItemsSource = settings.Recent.ToArray();
    }

    private void TrashRecent(Recent item)
    {
        if (!File.Exists(item.Path) || !Path.GetExtension(item.Path).Equals(".slyn", StringComparison.OrdinalIgnoreCase)) return;
        var message = T($"Verplaats dit .slyn-bestand naar de Prullenbak?\n\n{item.Path}",
            $"Move this .slyn file to the Recycle Bin?\n\n{item.Path}");
        if (MessageBox.Show(this, message, "Sly SDK", MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No)
            != MessageBoxResult.Yes) return;
        try { FileSystem.DeleteFile(item.Path, UIOption.AllDialogs, RecycleOption.SendToRecycleBin, UICancelOption.ThrowException); }
        catch (OperationCanceledException) { return; }
        if (string.Equals(projectPath, item.Path, StringComparison.OrdinalIgnoreCase))
        {
            projectPath = null;
            modified = true;
        }
        ForgetRecent(item);
    }
}
