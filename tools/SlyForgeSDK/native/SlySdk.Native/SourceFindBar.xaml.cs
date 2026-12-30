using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class SourceFindBar : UserControl
{
    private TextEditor? editor;
    private bool english;
    private StringComparison Comparison => MatchCase.IsChecked == true ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase;

    public SourceFindBar() => InitializeComponent();

    internal void Attach(TextEditor source, bool inEnglish)
    {
        if (editor == null)
        {
            editor = source;
            source.PreviewKeyDown += (_, e) =>
            {
                if (e.Key == Key.H && Keyboard.Modifiers == ModifierKeys.Control) Open();
                else if (e.Key == Key.F3 && Keyboard.Modifiers is ModifierKeys.None or ModifierKeys.Shift)
                {
                    if (FindBox.Text.Length == 0) Open();
                    else Find(Keyboard.Modifiers == ModifierKeys.Shift);
                }
                else if (e.Key == Key.Escape && IsVisible) CloseBar(this, e);
                else return;
                e.Handled = true;
            };
            source.DocumentChanged += (_, _) => Visibility = Visibility.Collapsed;
        }
        english = inEnglish;
        FindHint.Text = english ? "Find in file" : "Zoek in bestand";
        ReplaceHint.Text = english ? "Replace with" : "Vervang door";
        ReplaceOne.Content = english ? "Replace" : "Vervang";
        ReplaceAll.Content = english ? "All" : "Alles";
        AutomationProperties.SetName(FindBox, FindHint.Text);
        AutomationProperties.SetName(ReplaceBox, ReplaceHint.Text);
        void Tip(Control c, string text) { c.ToolTip = text; AutomationProperties.SetName(c, text); }
        Tip(Previous, english ? "Previous · Shift+F3" : "Vorige · Shift+F3");
        Tip(Next, english ? "Next · F3" : "Volgende · F3");
        Tip(MatchCase, english ? "Match case" : "Hoofdlettergevoelig");
        Tip(Dismiss, english ? "Close · Esc" : "Sluiten · Esc");
        Tip(ReplaceAll, english ? "Replace all in this file" : "Vervang alles in dit bestand");
    }

    internal void Open()
    {
        if (editor == null) return;
        Visibility = Visibility.Visible;
        if (editor.SelectedText is { Length: > 0 and <= 256 } selected && selected.IndexOfAny(['\n','\r']) < 0)
            FindBox.Text = selected;
        Refresh();
        FindBox.Focus();
        FindBox.SelectAll();
    }

    private void Refresh()
    {
        FindHint.Visibility = FindBox.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        ReplaceHint.Visibility = ReplaceBox.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        ReplaceBox.IsEnabled = editor?.IsReadOnly == false;
        Next.IsEnabled = Previous.IsEnabled = FindBox.Text.Length > 0;
        ReplaceOne.IsEnabled = ReplaceAll.IsEnabled = Next.IsEnabled && ReplaceBox.IsEnabled;
        FindBox.ClearValue(BorderBrushProperty);
        FindBox.ToolTip = null;
    }

    private void SearchChanged(object sender, RoutedEventArgs e)
    {
        if (editor != null) Refresh();
    }

    private void HandleKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape) CloseBar(sender,e);
        else if (e.Key == Key.Return && ReplaceBox.IsKeyboardFocused) ReplaceCurrent(sender,e);
        else if (e.Key is Key.Return or Key.F3) Find(Keyboard.Modifiers.HasFlag(ModifierKeys.Shift));
        else return;
        e.Handled = true;
    }

    private void CloseBar(object sender, RoutedEventArgs e)
    {
        Visibility = Visibility.Collapsed;
        editor?.Focus();
    }

    private void FindNext(object sender, RoutedEventArgs e) => Find(false);
    private void FindPrevious(object sender, RoutedEventArgs e) => Find(true);

    private bool Find(bool reverse)
    {
        if (editor == null || FindBox.Text.Length == 0) return false;
        var text = editor.Text;
        var query = FindBox.Text;
        var start = editor.SelectionStart;
        var index = reverse ? text[..start].LastIndexOf(query, Comparison)
            : text.IndexOf(query, start + editor.SelectionLength, Comparison);
        if (index < 0) index = reverse ? text.LastIndexOf(query, Comparison) : text.IndexOf(query, Comparison);
        if (index < 0)
        {
            FindBox.BorderBrush = System.Windows.Media.Brushes.Coral;
            FindBox.ToolTip = english ? "No matches" : "Geen resultaten";
            return false;
        }
        Refresh();
        editor.Select(index, query.Length);
        editor.TextArea.Caret.BringCaretToView();
        return true;
    }

    private void ReplaceCurrent(object sender, RoutedEventArgs e)
    {
        if (editor == null || editor.IsReadOnly || FindBox.Text.Length == 0) return;
        if (editor.SelectedText.Equals(FindBox.Text, Comparison)) editor.SelectedText = ReplaceBox.Text;
        Find(false);
    }

    private void ReplaceEvery(object sender, RoutedEventArgs e)
    {
        if (editor == null || editor.IsReadOnly || FindBox.Text.Length == 0) return;
        var text = editor.Text;
        if (!text.Contains(FindBox.Text, Comparison)) { Find(false); return; }
        var result = text.Replace(FindBox.Text, ReplaceBox.Text, Comparison);
        if (result != text) editor.Document.Replace(0, text.Length, result);
        Refresh();
    }
}
