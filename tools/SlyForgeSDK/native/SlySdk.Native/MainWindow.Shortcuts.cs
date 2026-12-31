using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private ShortcutMap? shortcutMap;
    private ShortcutMap ShellShortcuts => shortcutMap ??= new(settings.Shortcuts);
    private event Action? ShortcutLabelsChanged;

    private string ShortcutKey(string action) => ShellShortcuts[action];
    internal string PlaytestShortcut => ShortcutKey("playtest");
    private string ShortcutText(string text) => ShellShortcuts.Describe(text);
    private string ShortcutTip(string nl, string en) => ShortcutText(T(nl, en));

    internal static string? ShortcutChord(Key key, ModifierKeys modifiers)
    {
        if ((modifiers & ~(ModifierKeys.Control | ModifierKeys.Shift)) != 0) return null;
        string? token = key switch
        {
            >= Key.F1 and <= Key.F12 => key.ToString(),
            >= Key.A and <= Key.Z when modifiers.HasFlag(ModifierKeys.Control) => key.ToString(),
            >= Key.D0 and <= Key.D9 when modifiers.HasFlag(ModifierKeys.Control) => key.ToString()[1..],
            _ => null
        };
        if (token == null) return null;
        return modifiers switch
        {
            ModifierKeys.None => token,
            ModifierKeys.Control => "Ctrl+" + token,
            ModifierKeys.Control | ModifierKeys.Shift => "Ctrl+Shift+" + token,
            _ => null
        };
    }

    private string? ShortcutAction(KeyEventArgs e) =>
        !e.Handled && ShortcutChord(e.Key, Keyboard.Modifiers) is { } chord ? ShellShortcuts.Action(chord) : null;

    private bool TryShellShortcut(KeyEventArgs e)
    {
        var action = ShortcutAction(e);
        if (action == null || !ShortcutMap.Available(action, current == "home", IsGuestProject, CanFocusEditor))
            return false;
        e.Handled = true;
        if (e.IsRepeat || action == "buildGuest" && !GuestCompileButton.IsEnabled) return true;
        if (action == "getting-started") OpenHelpChapter("SDK");
        else Run(action);
        return true;
    }

    private void EditShortcuts()
    {
        var dialog = new ShortcutDialog(this, settings.Language == "en", settings.Shortcuts);
        if (dialog.ShowDialog() != true) return;
        shortcutMap = dialog.Draft;
        settings.Shortcuts = shortcutMap.Overrides();
        WriteSettings();
        UpdateToolbarLanguage();
        UpdateWorkspaceLabels();
        UpdateNativeSourceControls();
        UpdateEditorFocusButton();
        RefreshWelcomeLanguage();
        UpdateHandbookKeyGuide();
        if (current == "worlds")
        {
            UpdateWorldEditControls();
            if (activeWorld == null && HasDesignedLevel) WorldChooseHint.Text = DesignedLevelPlaytestHint;
        }
        if (current == "scripts") UpdateLuaDebuggerControls();
        if (current == "assets") RefreshJointMap();
        RefreshShortcutLabels();
    }

    private void RefreshShortcutLabels()
    {
        ShortcutSettingsMenu.Header = T("Sneltoetsen…", "Keyboard shortcuts…");
        foreach (var header in ((Menu)FileMenu.Parent).Items.OfType<MenuItem>())
        foreach (var item in header.Items.OfType<MenuItem>())
        {
            var id = item == GettingStartedMenu ? "getting-started" : item.Tag as string;
            // Test labels already include their key and may switch to live view.
            if (id != "playtest" && ShortcutMap.Commands.Any(c => c.Id == id))
                item.InputGestureText = ShortcutKey(id!);
        }
        foreach (var control in new[] { ToolbarNew, ToolbarOpen, SaveProjectButton, ToolbarHome, ProjectOverviewButton,
                     ToolbarAssets, ToolbarScripts, ToolbarShader, ToolbarCommands, ToolbarGuide, FocusEditorButton })
        {
            var action = control == ToolbarGuide ? "getting-started" :
                control == FocusEditorButton ? "focus-editor" : control.Tag as string;
            if (action != null && ShortcutMap.Commands.Any(c => c.Id == action))
                AutomationProperties.SetAcceleratorKey(control, ShortcutKey(action));
        }
        ShortcutLabelsChanged?.Invoke();
    }
}
