using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private enum FileDecision { Cancel, Save, Copy, Reopen, Discard, Migrate }

    private FileDecision AskAboutProject(string title, string explanation, string detail,
        FileDecision primary, FileDecision alternative)
    {
        Window dialog = new()
        {
            Owner = this, Title = "SlyForge", Icon = Icon, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(540, Math.Max(360, ActualWidth - 32)), SizeToContent = SizeToContent.Height,
            MaxHeight = Math.Max(280, ActualHeight - 32), ResizeMode = ResizeMode.NoResize, ShowInTaskbar = false,
            Background = (Brush)FindResource("Panel"), Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize
        };
        var body = new StackPanel();
        var footer = new WrapPanel { Margin = new Thickness(0, 14, 0, 0), HorizontalAlignment = HorizontalAlignment.Right };
        var panel = new DockPanel { Margin = new Thickness(18) };
        dialog.Content = panel;
        DockPanel.SetDock(footer, Dock.Bottom);
        panel.Children.Add(footer);
        panel.Children.Add(new ScrollViewer { Content = body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        body.Children.Add(new TextBlock { Text = title, FontSize = FontSize + 6, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
        body.Children.Add(new TextBlock { Text = explanation, Margin = new Thickness(0,8,0,10), TextWrapping = TextWrapping.Wrap });
        body.Children.Add(new TextBlock { Text = detail, Foreground = (Brush)FindResource("Muted"), TextWrapping = TextWrapping.Wrap });

        var result = FileDecision.Cancel;
        foreach (var choice in new[] { alternative, FileDecision.Cancel, primary })
        {
            string label = choice switch
            {
                FileDecision.Save => T("_Opslaan", "_Save"),
                FileDecision.Copy => T("_Kopie opslaan…", "Save a _copy…"),
                FileDecision.Discard => T("_Verwerpen", "_Discard"),
                FileDecision.Reopen => T("_Opnieuw openen", "_Reopen from disk"),
                FileDecision.Migrate => T("Bijwerken en _opslaan", "_Update and save"),
                _ => T("_Annuleren", "C_ancel")
            };
            var button = new Button
            {
                Content = label, IsCancel = choice == FileDecision.Cancel, IsDefault = false, Tag = choice,
                Padding = new Thickness(10, 5, 10, 5), Margin = new Thickness(6,5,0,0), MinHeight = 32
            };
            if (choice == primary) button.Style = (Style)FindResource("Primary");
            if (choice == FileDecision.Discard) button.Foreground = (Brush)FindResource("Failure");
            if (choice == FileDecision.Cancel) dialog.ContentRendered += (_, _) => button.Focus();
            AutomationProperties.SetAutomationId(button, "Project" + choice);
            button.Click += (_, _) => { result = choice; if (dialog.IsVisible) dialog.Close(); };
            footer.Children.Add(button);
        }
        dialog.ShowDialog();
        return result;
    }

    private bool ApproveMigration(string file)
    {
        var overview = T(
            "SlyForge bewaart eerst het huidige .slyn-bestand als reservekopie. Daarna krijgt het project vaste bestands-ID’s, revisies en de naam van het actieve bronbestand in editor/session.json. De modversie blijft gelijk.",
            "SlyForge backs up the current .slyn first. It then records stable file IDs, revisions and the last open source tab in editor/session.json. Your mod version stays the same.");
        if (IsGuestProject)
            overview += T(" Opslaan werkt ook de bewerkte losse bestanden bij.", " Saving also updates the loose files you edited.");
        var answer = AskAboutProject(T("Projectgegevens bijwerken?", "Update project information?"), overview,
            file + Environment.NewLine + T("Reservekopie naast het project · ", "Backup beside the project · ") +
            System.IO.Path.GetFileName(file) + ".pre-v2-….bak", FileDecision.Migrate, FileDecision.Copy);
        if (answer == FileDecision.Copy) SaveProjectCopy();
        return answer == FileDecision.Migrate;
    }

    private bool ConfirmUnsavedProject()
    {
        var answer = AskAboutProject(T("Wijzigingen opslaan?", "Save your changes?"),
            T("Verwerpen verwijdert ook de herstelkopie van deze sessie.", "Discard also removes the recovery copy from this session."),
            projectPath ?? project?.Name ?? "SlyForge", FileDecision.Save, FileDecision.Discard);
        if (answer == FileDecision.Save) Try(() => Save(false));
        return answer == FileDecision.Discard || !modified;
    }
}
