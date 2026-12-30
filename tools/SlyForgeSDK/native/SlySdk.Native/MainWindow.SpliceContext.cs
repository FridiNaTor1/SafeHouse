using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Window? spliceComparison;
    private bool CompactSourceSearch => IsGuestProject || IsSpliceDocument;

    private void SetSourceSearchMode()
    {
        bool scripts = current == "scripts";
        GuestSearchButton.Visibility = scripts && CompactSourceSearch ? Visibility.Visible : Visibility.Collapsed;
        if (!scripts || IsGuestProject) return;
        if (IsSpliceDocument) SetGuestSearch(false);
        else if (SpliceContext.Visibility == Visibility.Visible) SetGuestSearch(true);
    }

    private void RefreshSpliceContext()
    {
        bool show = current == "scripts" && IsSpliceDocument && project != null;
        SpliceContext.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        if (!show) return;

        HelpFileLabel.Visibility = Visibility.Collapsed;
        SpliceLevelText.Text = T("Naar level", "Open level");
        SpliceOriginalText.Text = T("Origineel", "Original");
        SpliceScope.Text = T("Splice · Projectkopie", "Splice · Project copy");
        SpliceScope.ToolTip = sourcePath;
        SpliceState.Text = T("Geen origineel gekoppeld. Open het script via het level.",
            "No original linked. Open this script from its level.");
        SpliceLevel.IsEnabled = SpliceOriginal.IsEnabled = false;
        SpliceLevel.ToolTip = SpliceOriginal.ToolTip = SpliceState.Text;
        SpliceLevel.Tag = null;
        try
        {
            var origin = SafeHouseSpliceScripts.Origins(project!).SingleOrDefault(o => o.SourcePath == sourcePath);
            if (origin == null) return;
            var world = MatchingSpliceWorld(origin);
            var edition = origin.Region == "Europe" ? "PAL" : "USA";
            var level = world?.Code ?? $"#{origin.Record}";
            SpliceScope.Text += $"  ·  {edition} / {level}  ·  {T("Groep","Group")} {origin.GroupIndex}";
            SpliceScope.ToolTip = $"{origin.PartPath}\n{sourcePath}";
            bool changed = SafeHouseSpliceScripts.IsChanged(origin, CodeEditor.Text);
            SpliceState.Text = changed
                ? T("Gewijzigd · Na controle gaat de kopie mee in de mod.", "Modified · The copy ships in the mod after validation.")
                : T("Gelijk aan origineel · Alleen wijzigingen gaan mee in de mod.", "Matches original · Only edits are exported with the mod.");
            SpliceLevel.Tag = origin;
            if (world == null)
            {
                SpliceState.Text += T($" Koppel {edition} voor het origineel.", $" Connect {edition} to view the original.");
                SpliceLevel.ToolTip = SpliceOriginal.ToolTip = SpliceState.Text;
                return;
            }
            SpliceLevel.IsEnabled = SpliceOriginal.IsEnabled = true;
            SpliceLevel.ToolTip = T($"Open groep {origin.GroupIndex} in {level}.", $"Open group {origin.GroupIndex} in {level}.");
            SpliceOriginal.ToolTip = T("Bekijk het origineel in een tweede venster vanaf het eerste verschil.",
                "View the read-only original in another window at the first difference.");
        }
        catch (Exception issue) when (issue is InvalidDataException or System.Text.Json.JsonException)
        {
            SpliceScope.ToolTip = issue.Message;
        }
    }

    private SafeHouseInstallations.World? MatchingSpliceWorld(SafeHouseSpliceScripts.Origin origin) =>
        activeInstallation?.Region == origin.Region
            ? activeInstallation.Worlds.FirstOrDefault(world => world.Record == origin.Record) : null;

    private async void JumpSpliceLevel(object sender, RoutedEventArgs e)
    {
        if (SpliceLevel.Tag is not SafeHouseSpliceScripts.Origin origin || MatchingSpliceWorld(origin) is not { } target) return;
        try
        {
            int session = projectSession;
            if (activeWorld != target && !CanCloseNativeWorld()) return;
            Show("worlds");
            if (current != "worlds") return;
            if (activeWorld != target) DisplayWorld(target);
            ShowWorldTab(map: false);
            await worldIndexTask;
            if (session != projectSession || current != "worlds" || activeWorld != target || showingWorldMap || LiveWorldVisible) return;
            var group = openWorld?.Groups.FirstOrDefault(g => g.Index == origin.GroupIndex && g.ScriptsPart == origin.PartPath);
            if (group == null)
            {
                Log(T("De groep hoort niet bij deze levelversie.", "This group does not match the installed level."), true);
                return;
            }
            WorldObjectQuery.Clear();
            WorldGroups.SelectedItem = group;
            WorldGroups.ScrollIntoView(group);
        }
        catch (Exception issue) { Log(issue.Message, true); }
    }

    private void CompareSplice(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (activeInstallation == null || SpliceLevel.Tag is not SafeHouseSpliceScripts.Origin origin
            || MatchingSpliceWorld(origin) is not { } world) return;
        var source = SafeHouseSpliceScripts.VerifiedOriginal(activeInstallation, world, origin);
        var draft = CodeEditor.Text;
        var offset = source.AsSpan().CommonPrefixLength(draft.AsSpan());
        bool same = source == draft;
        if (same) offset = CodeEditor.CaretOffset;
        else
        {
            CodeEditor.CaretOffset = offset;
            CodeEditor.TextArea.Caret.BringCaretToView();
        }
        var editor = new TextEditor
        {
            IsReadOnly = true, Text = source, SyntaxHighlighting = splice, ShowLineNumbers = true,
            FontFamily = CodeEditor.FontFamily, FontSize = CodeEditor.FontSize, WordWrap = CodeEditor.WordWrap,
            Foreground = CodeEditor.Foreground, Background = CodeEditor.Background,
            LineNumbersForeground = CodeEditor.LineNumbersForeground, Padding = new Thickness(5)
        };
        editor.Options.HighlightCurrentLine = true;
        editor.TextArea.TextView.CurrentLineBackground = CodeEditor.TextArea.TextView.CurrentLineBackground;
        editor.TextArea.TextView.CurrentLineBorder = null;
        var line = editor.Document.GetLineByOffset(offset).LineNumber;
        var banner = new TextBlock
        {
            Text = T("Origineel · Alleen-lezen", "Original · Read-only") + $"  ·  {world.Code}  ·  " +
                (same ? T("Identiek", "Identical") : T($"Eerste verschil op regel {line}", $"First difference on line {line}")),
            Foreground = (Brush)FindResource("Text"), Margin = new Thickness(9,7,9,7), TextWrapping = TextWrapping.Wrap
        };
        var body = new DockPanel { Background = (Brush)FindResource("Panel") };
        DockPanel.SetDock(banner, Dock.Top);
        body.Children.Add(banner);
        body.Children.Add(editor);
        var window = new Window
        {
            Title = $"{SpliceOriginalText.Text}  ·  {Path.GetFileName(origin.SourcePath)}", Icon = Icon,
            Owner = this, Content = body, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(820, SystemParameters.WorkArea.Width), Height = Math.Min(630, SystemParameters.WorkArea.Height),
            ShowActivated = ShowActivated, ShowInTaskbar = !IsSmokeTest()
        };
        window.Loaded += (_,_) => { editor.CaretOffset = offset; editor.ScrollToLine(line); editor.Focus(); };
        window.Closed += (_,_) => spliceComparison = null;
        spliceComparison?.Close();
        spliceComparison = window;
        window.Show();
    });
}
