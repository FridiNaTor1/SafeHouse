using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    internal Task<ProjectArchive.MotionPackage> BuildMotionSet(CancellationToken token)
    {
        Stop();
        ResolvePendingPose();
        return BuildMotionSet(EditedMotions(), token);
    }

    private Task<ProjectArchive.MotionPackage> BuildMotionSet((int Index, int Ordinal)[] choices, CancellationToken token)
    {
        if (levelSource?.Mod is not { } source || choices.Length < 2)
            throw new InvalidDataException(T("Wijzig ten minste twee clips voor een bundel.",
                "Edit at least two clips to create a bundle."));
        var revision = doc;
        return Task.Run(() => source.CreateSetAsync(revision, choices, english, token), token);
    }

    private (int Index, int Ordinal)[] SelectMotionSet()
    {
        var choices = EditedMotions();
        if (choices.Length < 2) throw new InvalidDataException(T(
            "Bewerk een tweede clip met Ctrl+F of exporteer de huidige clip met Ctrl+E.",
            "Edit a second clip using Ctrl+F or export the current clip with Ctrl+E."));
        var view = new Window
        {
            Owner = this, Icon = Icon, Title = T("Animaties bundelen", "Bundle animations"),
            FontFamily = FontFamily, FontSize = Math.Clamp(FontSize, 13, 16),
            Width = Math.Min(630, SystemParameters.WorkArea.Width - 24),
            Height = Math.Min(510, SystemParameters.WorkArea.Height - 24),
            Background = (Brush)FindResource("WindowBackground"), Foreground = Foreground,
            ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.CenterOwner
        };
        view.MinWidth = Math.Min(430, view.Width);
        view.MinHeight = Math.Min(350, view.Height);
        var body = new DockPanel { Margin = new Thickness(18) };
        var info = new TextBlock
        {
            Text = T($"Kies 2–64 gewijzigde clips van dit personage in {levelSource!.Mod!.World}. Een bundel van maximaal 1 MiB vereist Motion Overlay v2. Varianten en afwijkende nummers per editie vereisen v3.",
                $"Choose 2–64 edited clips for this character in {levelSource!.Mod!.World}. A bundle of up to 1 MiB requires Motion Overlay v2. Variants and different regional IDs require v3."),
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0,0,0,12)
        };
        DockPanel.SetDock(info, Dock.Top);
        body.Children.Add(info);
        var actions = new DockPanel { Margin = new Thickness(0, 12, 0, 0) };
        var save = new Button { Style = (Style)FindResource("Primary"), IsDefault = true, Content = T("Bundel opslaan…","Save bundle…") };
        var cancel = new Button { Style = (Style)FindResource("Quiet"), IsCancel = true, Content = T("Annuleren","Cancel") };
        var count = new TextBlock { VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap };
        DockPanel.SetDock(save, Dock.Right);
        DockPanel.SetDock(cancel, Dock.Right);
        actions.Children.Add(save);
        actions.Children.Add(cancel);
        actions.Children.Add(count);
        DockPanel.SetDock(actions, Dock.Bottom);
        body.Children.Add(actions);
        var list = new StackPanel();
        var boxes = choices.Select((item, index) =>
        {
            var source = levelSource!.Mod!.Source(item.Ordinal)!;
            var variant = levelSource.Mod.NeedsVariant(item.Ordinal) ? $" · @{source.Offset} · v3" : "";
            return new CheckBox
            {
                Content = new TextBlock { TextWrapping = TextWrapping.Wrap, Text =
                    $"ASEG {source.Id}{variant}  ·  {doc.Animation.Clips[item.Index].Duration:0.###} s" },
                Margin = new Thickness(5, 6, 4, 6), IsChecked = index < ProjectArchive.MotionPackage.MaxMotions
            };
        }).ToArray();
        foreach (var box in boxes)
        {
            list.Children.Add(box);
            box.Click += (_, _) => Update();
        }
        body.Children.Add(new ScrollViewer { Content = list, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        view.Content = body;
        Update();
        save.Click += (_, _) => view.DialogResult = true;
        return view.ShowDialog() == true ? choices.Where((_, i) => boxes[i].IsChecked == true).ToArray() : [];

        void Update()
        {
            var n = boxes.Count(box => box.IsChecked == true);
            save.IsEnabled = n is >= 2 and <= ProjectArchive.MotionPackage.MaxMotions;
            count.Text = $"{n} / {boxes.Length}";
        }
    }
}
