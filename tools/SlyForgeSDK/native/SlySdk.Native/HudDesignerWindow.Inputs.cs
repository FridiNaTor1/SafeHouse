using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class HudDesignerWindow
{
    private void ConfigureInputPicker()
    {
        LabelText.MaxLength = HudLayout.MaxLabelCharacters;
        InsertInput.Content = T("Insert", "Invoegen");
        InputTitle.Text = T("Active device button", "Knop van actief apparaat");
        InputChoice.ItemsSource = HudLayout.InputButtons;
        InputChoice.SelectedItem = "Cross";
        InputChoice.SelectionChanged += (_, _) => UpdateInputPicker();
        LabelText.TextChanged += (_, _) => UpdateInputPicker();
        LabelText.SelectionChanged += (_, _) => UpdateInputPicker();
    }

    private void UpdateInputPicker()
    {
        if (InputChoice.SelectedItem is not string button) return;
        var token = PickerToken(button);
        int room = LabelText.MaxLength - LabelText.Text.Length + LabelText.SelectionLength;
        int used = LabelText.Text.Length;
        if (LogicMode)
        {
            string candidate = LabelText.Text.Remove(LabelText.SelectionStart, LabelText.SelectionLength).Insert(LabelText.SelectionStart, token);
            room -= LogicHud.LabelLength(candidate) - candidate.Length;
            used = LogicHud.LabelLength(LabelText.Text);
        }
        LabelCount.Text = $"{used}/{LabelText.MaxLength}";
        InsertInput.IsEnabled = room >= token.Length;
        LabelCount.Foreground = Ink(InsertInput.IsEnabled ? "Muted" : "Warning");
        InputChoice.ToolTip = token == LogicHud.Score ? T("The graph variable score.", "De variabele score uit het schema.")
            : token + T(" · In the game the symbol follows the active device. Preview shows ",
            " · In het spel volgt het symbool het actieve apparaat. Voorbeeld toont ") + $"[{button}].";
        InsertInput.ToolTip = InsertInput.IsEnabled
            ? T("Insert at cursor or replace selected text", "Invoegen op de cursor of de selectie vervangen") + " · " + token
            : T($"Select or remove {token.Length - room} more characters to fit {token}.",
                $"Selecteer of verwijder nog {token.Length - room} tekens voor {token}.");
    }

    // Treat the text box, picker and insert action as a single field. This also lets a label
    // be temporarily empty while the designer is choosing a button-only prompt.
    private void LabelFocusChanged(object sender, KeyboardFocusChangedEventArgs e)
    {
        if (syncing || LabelRow.IsKeyboardFocusWithin || InputChoice.IsDropDownOpen) return;
        CommitPendingLabel();
    }

    private void CommitPendingLabel()
    {
        if (selected is { Kind: HudKind.Label } item && LabelText.Text != item.Text)
            Commit(LabelText);
    }

    private void InsertInputClick(object sender, RoutedEventArgs e)
    {
        if (selected is not { Kind: HudKind.Label } || InputChoice.SelectedItem is not string button) return;
        var token = PickerToken(button);
        var start = LabelText.SelectionStart;
        var text = LabelText.Text.Remove(start, LabelText.SelectionLength).Insert(start, token);
        if (text.Length > LabelText.MaxLength)
        {
            UpdateInputPicker();
            Help(InsertInput.ToolTip.ToString());
            return;
        }
        LabelText.Text = text;
        Commit(LabelText);
        LabelText.Focus();
        LabelText.Select(Math.Min(start + token.Length, LabelText.Text.Length), 0);
    }
}
