using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Animation;

namespace SlySdk.Native;

// A page owns only detached display data. Opening a second view neither reads
// the live editor nor reruns a plan step or an asset decoder.
internal sealed partial class StudioAiCanvas : Grid, IDisposable
{
    private sealed record Page(string Title, string Detail, Func<FrameworkElement> Draw);
    private readonly bool dutch;
    private Page? page;
    private Window? review;
    private bool disposed;

    internal StudioAiCanvas(bool dutch)
    {
        this.dutch = dutch;
        Visibility = Visibility.Collapsed;
        Unloaded += (_, _) => review?.Close();
    }

    private string T(string nl, string en) => dutch ? nl : en;

    internal void ShowStep(ProjectArchive snapshot, string operation)
    {
        if (disposed) return;
        Children.Clear();
        page = null;
        try
        {
            page = operation switch
            {
                "level.generate" or "level.paint" or "level.spawn" or "level.npc" or
                "level.route" or "level.environment" => LevelPage(snapshot, operation),
                "model.create" or "model.variant" or "scene.transform" or "scene.place" or
                "scene.duplicate" => MeshPage(snapshot, operation is "model.create" or "model.variant"),
                "hud.menu" or "hud.add" or "hud.edit" or "hud.remove" => HudPage(snapshot),
                "shader.look" or "shader.pipeline" or "shader.point" or
                "shader.removePoint" => ShaderPage(snapshot, operation),
                _ => null
            };
            if (page != null)
            {
                Children.Add(View(page, false));
                Visibility = Visibility.Visible;
                if (review != null) review.Content = View(page, true);
                return;
            }
        }
        catch (Exception ex) when (ex is InvalidDataException or IOException or JsonException or
            InvalidOperationException or ArgumentException or FormatException or OverflowException or
            KeyNotFoundException or IndexOutOfRangeException or NotSupportedException)
        {
            // A missing or unreadable preview must not leave the previous step
            // on screen or interfere with the caller's separate validation.
        }
        ClearPage();
    }

    private FrameworkElement View(Page current, bool large)
    {
        var grid = new Grid();
        grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        grid.RowDefinitions.Add(new RowDefinition());
        var header = new DockPanel { Margin = new(0, 0, 0, 6) };
        if (!large)
        {
            var label = T("Voorbeeld vergroten", "Enlarge preview");
            var expand = new Button
            {
                Width = 28, Height = 26, Padding = new(0), ToolTip = label, Margin = new(6,0,0,0),
                Content = new System.Windows.Shapes.Path
                {
                    Stroke = Ink(0xB3C1FF), StrokeThickness = 1.6,
                    Data = Geometry.Parse("M0,5 V0 H5 M9,0 H14 V5 M14,9 V14 H9 M5,14 H0 V9")
                }
            };
            AutomationProperties.SetName(expand, label);
            expand.Click += (_, _) => Enlarge();
            DockPanel.SetDock(expand, Dock.Right);
            header.Children.Add(expand);
        }
        var title = Label(current.Title, large ? 17 : 13, true);
        title.Margin = new(0, 0, 10, 0);
        header.Children.Add(title);
        var detail = Label(current.Detail, large ? 14 : 11.5);
        detail.TextAlignment = TextAlignment.Right;
        detail.TextWrapping = TextWrapping.Wrap;
        header.Children.Add(detail);
        grid.Children.Add(header);
        var body = current.Draw();
        SetRow(body, 1);
        grid.Children.Add(body);
        if (SystemParameters.ClientAreaAnimation && !SystemParameters.HighContrast)
            body.BeginAnimation(OpacityProperty, new DoubleAnimation(.72, 1, TimeSpan.FromMilliseconds(155))
                { FillBehavior = FillBehavior.Stop });
        var frame = new Border
        {
            Background = Ink(0x0C1424), BorderBrush = Ink(0x30405C), BorderThickness = new(1),
            CornerRadius = new(6), Padding = new(large ? 16 : 8), Child = grid
        };
        AutomationProperties.SetName(frame, current.Title + " · " + current.Detail);
        return frame;
    }

    private void Enlarge()
    {
        if (disposed || page == null || !IsVisible || Window.GetWindow(this) is not { IsVisible:true } owner) return;
        if (review != null) { review.Activate(); return; }
        var area = SystemParameters.WorkArea;
        var dialog = new Window
        {
            Owner = owner, Title = T("Projectvoorbeeld", "Project preview") + " · SlyForge Studio",
            ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(960, area.Width * .86), Height = Math.Min(740, area.Height * .84),
            MinWidth = 350, MinHeight = 280, Background = Ink(0x0C1424), Content = View(page, true)
        };
        dialog.KeyDown += (_, e) => { if (e.Key == Key.Escape) { e.Handled = true; dialog.Close(); } };
        dialog.Closed += (_, _) => { dialog.Content = null; review = null; };
        review = dialog;
        dialog.Show();
    }

    private static SolidColorBrush Ink(uint rgb)
    {
        var brush = new SolidColorBrush(Color.FromRgb((byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb));
        brush.Freeze();
        return brush;
    }

    private static TextBlock Label(string text, double size = 12, bool emphasis = false) => new()
    {
        Text = text, FontSize = size, VerticalAlignment = VerticalAlignment.Center,
        Foreground = Ink(emphasis ? 0xEDF2FFu : 0xBAC9E1u),
        FontWeight = emphasis ? FontWeights.SemiBold : FontWeights.Normal
    };

    private void ClearPage()
    {
        page = null;
        review?.Close();
        Children.Clear();
        Visibility = Visibility.Collapsed;
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        ClearPage();
    }
}
