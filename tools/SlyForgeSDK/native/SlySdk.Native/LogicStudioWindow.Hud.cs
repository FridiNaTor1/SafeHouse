using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private void DesignHud()
    {
        if (busy || refreshing || drag != null || !NumbersReady()) return;
        try
        {
            var layout = Document.Hud is { } json ? LogicHud.Read(json, nl) : LogicHud.Starter();
            var dialog = new HudDesignerWindow(layout, nl) { Owner = this, ShowActivated = ShowActivated };
            dialog.UseLogicMode(Document.Name);
            var area = MainWindow.ComponentWorkArea(this);
            dialog.MinWidth = Math.Min(dialog.MinWidth, area.Width * .98);
            dialog.MinHeight = Math.Min(dialog.MinHeight, area.Height * .96);
            dialog.Width = Math.Min(dialog.Width, area.Width * .96);
            dialog.Height = Math.Min(dialog.Height, area.Height * .94);
            if (MainWindow.WithAssistant(dialog) != true) return;
            var next = LogicHud.Encode(dialog.Layout, nl);
            if (next == Document.Hud) return;
            Edit(() => Document.Hud = next);
            if (Document.Hud == next)
                SetNotice(next == null
                    ? T("HUD verwijderd. Ctrl+Z herstelt het ontwerp.", "Removed the HUD. Ctrl+Z restores the layout.")
                    : T("HUD toegepast. Bewaar het project met Ctrl+S.", "HUD applied. Save the project with Ctrl+S."));
        }
        catch (InvalidDataException ex) { SetNotice(ex.Message, true); }
    }
}

public partial class HudDesignerWindow
{
    internal CheckBox? ScoreLink { get; private set; }
    private bool LogicMode => ScoreLink != null;
    private int previewScore = 65;

    internal void UseLogicMode(string project)
    {
        FileName.Text = "Logic Studio · " + project;
        FileName.ToolTip = FileName.Text;
        Interactive.Visibility = Script.Visibility = Visibility.Collapsed;
        ScoreLink = new CheckBox
        {
            Content = T("Follow score", "Volg score"),
            Margin = new Thickness(0, 7, 0, 0),
            ToolTip = T("The graph variable score sets the fill from 0 to 100%.",
                "De variabele score in het schema bepaalt de vulling van 0 tot 100%.")
        };
        AutomationProperties.SetAutomationId(ScoreLink, "LogicHudScore");
        ScoreLink.Click += (_, _) =>
        {
            if (selected is not { Kind: HudKind.Bar } bar) return;
            bar.Text = ScoreLink.IsChecked == true ? LogicHud.Score : "";
            Record();
        };
        ProgressRow.Children.Insert(0, ScoreLink);
        InputTitle.Text = T("Score or button", "Score of knop");
        InputChoice.ItemsSource = new[] { LogicHud.Score }.Concat(HudLayout.InputButtons).ToArray();
        InputChoice.SelectedItem = LogicHud.Score;
        RefreshAll();
    }

    private void RefreshLogicMode()
    {
        SaveLabel.Text = Layout.Items.Count == 0 ? T("Remove HUD", "HUD verwijderen") : T("Apply HUD", "HUD toepassen");
        ActionTitle.Visibility = ActionList.Visibility = VisibleIf(selected?.Kind == HudKind.Button);
        ScoreLink!.IsChecked = selected is { Kind: HudKind.Bar, Text: LogicHud.Score };
        ValueTitle.Text = ScoreLink.IsChecked == true ? T("Preview", "Voorbeeld") : T("Fill", "Vulling");
        AutomationProperties.SetName(Progress, ValueTitle.Text);
        ScriptNote.Text = selected?.Kind switch
        {
            HudKind.Label => T("Insert {score} to show whole points. Each score reserves 10 characters.",
                "Voeg {score} in voor hele punten. Elke score neemt 10 tekens in beslag."),
            HudKind.Bar when ScoreLink.IsChecked == true => T(
                "The slider previews the score. Set score in the graph to change it in the game.",
                "De schuif toont een voorbeeld. Stel score in het schema in om de balk in het spel te wijzigen."),
            HudKind.Button => T("This shows the mapped button. Use input nodes in Logic Studio for actions.",
                "Dit toont de toegewezen knop. Koppel acties aan invoerknopen in Logic Studio."),
            _ => ""
        };
    }

    private bool FollowsScore(HudItem item) => LogicMode && item.Kind == HudKind.Bar && item.Text == LogicHud.Score;
    private int DisplayValue(HudItem item) => FollowsScore(item) ? previewScore : item.Value;
    private string DisplayLabel(string text) => HudLayout.PreviewLabel(LogicMode
        ? text.Replace(LogicHud.Score, previewScore.ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal) : text);
    private string PickerToken(string choice) => LogicMode && choice == LogicHud.Score ? choice : HudLayout.InputToken(choice);

    private void ValidateLayout()
    {
        if (!LogicMode) Layout.Validate();
        else if (Layout.Items.Count != 0) LogicHud.Validate(Layout, dutch);
    }
}
