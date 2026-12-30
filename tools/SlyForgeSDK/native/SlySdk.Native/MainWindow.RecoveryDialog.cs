using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private RecoveryAction ShowRecoveryDialog(RecoveryChoice choice)
    {
        var result = RecoveryAction.Later;
        CreateRecoveryDialog(choice, action => result = action).ShowDialog();
        return result;
    }

    private Window CreateRecoveryDialog(RecoveryChoice choice, Action<RecoveryAction> decide)
    {
        Brush Ink(string key) => (Brush)FindResource(key);
        double width = Math.Clamp(ActualWidth - 24, 380, 600);
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = T("SlyForge · Projectherstel", "SlyForge · Project recovery"),
            WindowStartupLocation = WindowStartupLocation.CenterOwner, ShowInTaskbar = false,
            Width = width, MinWidth = Math.Min(width, 488), MinHeight = 250,
            MaxHeight = Math.Clamp(ActualHeight - 24, 250, 660), SizeToContent = SizeToContent.Height,
            FontFamily = FontFamily, FontSize = Math.Clamp(FontSize, 13, 16), UseLayoutRounding = true,
            Background = Ink("WindowBackground"), Foreground = Ink("Text")
        };
        TextOptions.SetTextFormattingMode(dialog, TextFormattingMode.Display);
        NameScope.SetNameScope(dialog, new NameScope());
        var result = RecoveryAction.Later;
        dialog.Closed += (_, _) => decide(result);
        dialog.PreviewKeyDown += (_, e) =>
        {
            if (e.Key != Key.Escape) return;
            e.Handled = true;
            dialog.Close();
        };

        TextBlock Line(string text, string color = "Text") => new()
        {
            Text = text, Foreground = Ink(color), TextWrapping = TextWrapping.Wrap
        };
        var body = new StackPanel { Margin = new Thickness(18, 15, 18, 0) };
        var scroll = new ScrollViewer
        {
            Content = body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled
        };
        var header = new DockPanel();
        var symbol = new System.Windows.Shapes.Path
        {
            Style = (Style)FindResource("Glyph"), Width = 21, Height = 21, Margin = new Thickness(0, 0, 10, 0),
            Data = Geometry.Parse("M4 10 A9 9 0 1 1 5 17 M4 4 V10 H10 M13 7 V13 L17 15")
        };
        var heading = Line("");
        heading.FontWeight = FontWeights.SemiBold;
        heading.FontSize = dialog.FontSize + 6;
        header.Children.Add(symbol);
        header.Children.Add(heading);
        body.Children.Add(header);
        var explanation = Line("");
        explanation.Margin = new Thickness(0, 7, 0, 12);
        body.Children.Add(explanation);

        var details = new StackPanel();
        body.Children.Add(new Border { Style = (Style)FindResource("Dock"), Padding = new Thickness(12), Child = details });
        var project = Line(string.IsNullOrWhiteSpace(choice.ProjectName)
            ? T("Naamloos project", "Untitled project") : choice.ProjectName);
        project.FontWeight = FontWeights.SemiBold;
        project.FontSize = dialog.FontSize + 1;
        details.Children.Add(project);
        var local = DateTime.SpecifyKind(choice.SavedUtc, DateTimeKind.Utc).ToLocalTime();
        string stamp = local.ToString("d MMM yyyy HH:mm", CultureInfo.GetCultureInfo(T("nl-BE", "en-GB")));
        string type = choice.IsGuest ? "C++ · WebAssembly" : T("SlyForge-project", "SlyForge project");
        var metadata = Line(type + "    ·    " + T("Herstelversie van ", "Recovery copy from ") + stamp, "Muted");
        metadata.Margin = new Thickness(0, 3, 0, 8);
        details.Children.Add(metadata);
        if (!string.IsNullOrWhiteSpace(choice.OriginalFile))
        {
            var path = new TextBox
            {
                Text = choice.OriginalFile, IsReadOnly = true, TextWrapping = TextWrapping.Wrap,
                Foreground = Ink("Text"), Background = Ink("Panel"), BorderThickness = new Thickness(0),
                Padding = new Thickness(0), MinHeight = 0, FontSize = dialog.FontSize - 1
            };
            AutomationProperties.SetName(path, T("Oorspronkelijk bestand", "Original file"));
            dialog.RegisterName("RecoveryPath", path);
            details.Children.Add(path);
        }
        else details.Children.Add(Line(T("Nog niet opgeslagen", "Not yet saved")));

        var actions = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right };
        var confirmation = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right };
        var footer = new Grid { Margin = new Thickness(10, 6, 18, 15) };
        footer.Children.Add(actions);
        footer.Children.Add(confirmation);
        DockPanel.SetDock(footer, Dock.Bottom);
        var root = new DockPanel { Background = dialog.Background };
        root.Children.Add(footer);
        root.Children.Add(scroll);
        dialog.Content = root;

        Button Add(WrapPanel panel, string name, string label, string hint, RecoveryAction? action = null)
        {
            var button = new Button
            {
                Name = name, Content = label, ToolTip = hint, Margin = new Thickness(8, 6, 0, 0),
                MinHeight = 30, Padding = new Thickness(11, 5, 11, 5), Tag = action
            };
            dialog.RegisterName(name, button);
            AutomationProperties.SetAutomationId(button, name);
            AutomationProperties.SetName(button, label.Replace("_", ""));
            if (action is { } selected)
                button.Click += (_, _) =>
                {
                    if (!button.IsVisible) return;
                    result = selected;
                    dialog.Close();
                };
            panel.Children.Add(button);
            return button;
        }

        var discard = Add(actions, "RecoveryDiscard", T("_Verwijderen…", "_Discard…"),
            T("Je bevestigt het verwijderen van de herstelversie in de volgende stap.", "Review before deleting the recovery copy."));
        discard.Style = (Style)FindResource("Quiet");
        discard.Foreground = Ink("Failure");
        var later = Add(actions, "RecoveryLater", "_Later",
            T("Bewaar de herstelversie voor later.", "Keep the recovery copy for later."), RecoveryAction.Later);
        var copy = Add(actions, "RecoverySaveCopy", T("_Kopie opslaan…", "_Save a copy…"),
            T("Kies een nieuwe map voor het herstelde project.", "Choose a new folder for the recovered project."),
            RecoveryAction.SaveCopy);
        var primary = choice.Conflict ? copy : Add(actions, "RecoveryRestore", T("_Herstellen", "_Restore"),
            T("Open de wijzigingen in de editor.", "Open the changes in the editor."), RecoveryAction.Restore);
        primary.Style = (Style)FindResource("Primary");

        var back = Add(confirmation, "RecoveryBack", T("_Terug", "_Back"),
            T("Terug naar de herstelopties.", "Return to recovery options."));
        var confirm = Add(confirmation, "RecoveryConfirmDiscard", T("_Herstelversie verwijderen", "Discard recovery _copy"),
            T("Verwijder deze herstelversie definitief.", "Permanently delete this recovery copy."), RecoveryAction.Discard);
        confirm.BorderBrush = confirm.Foreground = Ink("Failure");

        void ShowConfirmation(bool deleting)
        {
            actions.Visibility = deleting ? Visibility.Collapsed : Visibility.Visible;
            confirmation.Visibility = deleting ? Visibility.Visible : Visibility.Collapsed;
            symbol.Stroke = Ink(deleting ? "Failure" : choice.Conflict ? "Warning" : "AccentHover");
            heading.Text = deleting ? T("Herstelversie verwijderen?", "Discard recovery copy?")
                : choice.Conflict ? T("Herstellen als kopie", "Recover as a copy")
                : T("Wijzigingen herstellen?", "Restore changes?");
            explanation.Text = deleting
                ? T("Je verliest de wijzigingen die alleen in deze herstelversie staan. Bestaande projectbestanden blijven ongewijzigd.",
                    "Changes saved only in this recovery copy will be lost. Existing project files will stay unchanged.")
                : choice.Conflict
                ? T("De oorspronkelijke bestanden zijn gewijzigd of niet beschikbaar. Kies een nieuwe map om de herstelversie apart op te slaan.",
                    "The original files have changed or are unavailable. Choose a new folder to save the recovered project separately.")
                : string.IsNullOrWhiteSpace(choice.OriginalFile)
                ? T("Open de herstelversie in de editor of sla een kopie op in een nieuwe map.",
                    "Open the recovered project in the editor or save a copy in a new folder.")
                : T("Herstellen opent je wijzigingen in de editor. De oorspronkelijke bestanden veranderen pas als je opslaat.",
                    "Restore opens your changes in the editor. The original files change only when you save.");
            scroll.ScrollToHome();
            if (dialog.IsLoaded) (deleting ? back : later).Focus();
        }
        discard.Click += (_, _) => ShowConfirmation(true);
        back.Click += (_, _) => ShowConfirmation(false);
        dialog.Loaded += (_, _) => later.Focus();
        ShowConfirmation(false);
        return dialog;
    }
}
