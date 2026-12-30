using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class PatrolWindow : Window
{
    private sealed record Row(int Number, int X, int Y);
    private sealed record Edit(int Route, int Index, PatrolLoop Snapshot);
    private readonly Stack<Edit> undo = [], redo = [];
    private readonly PatrolLoop[] initial;
    private readonly bool dutch;
    private PatrolPoint[]? rows;
    private bool filling = true, typing, invalid;
    private int route, point;
    internal PatrolLoop[] Loops { get; }
    private PatrolLoop Current => Loops[route];
    private PatrolPoint[] Nodes => Current.Points;
    private string T(string nl, string en) => dutch ? nl : en;

    internal PatrolWindow(MapIsland[] islands, PatrolLoop[] loops, bool nl)
    {
        initial = loops;
        Loops = [.. loops]; // Changes replace an immutable loop; Cancel never touches the source.
        dutch = nl;
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        Heading.Text = T("AI-patrouilles", "AI patrols");
        Title = Heading.Text + " · SlyForge Studio";
        FileInfo.Text = "patrol_routes.hpp   ·   " + loops.Length + (loops.Length == 1 ? " route" : " routes");
        FileInfo.ToolTip = PatrolRoutes.SourcePath;
        Undo.Content = T("Ongedaan maken", "Undo");
        Redo.Content = T("Opnieuw", "Redo");
        Undo.ToolTip = "Ctrl+Z";
        Redo.ToolTip = "Ctrl+Y";
        ZoomOut.ToolTip = T("Uitzoomen", "Zoom out");
        ZoomIn.ToolTip = T("Inzoomen", "Zoom in");
        Fit.Content = T("Alles tonen", "Fit all");
        FocusRoute.Content = T("Route in beeld", "Fit route");
        RouteLegend.Text = T("Gekozen route", "Selected route");
        PointLegend.Text = T("Gekozen punt", "Selected point");
        RangeLegend.Text = T("Activeringsgebied", "Activation area");
        HelpText.Text = T("Dubbelklik op een route om in te zoomen. Sleep een punt of verschuif de zee. Controleer de kust in de zeeproef.",
            "Double-click a route to zoom in. Drag a point or pan the sea. Check coastlines in the sea trial.");
        RouteLabel.Text = "Route";
        PointLabel.Text = T("Punt", "Point");
        InsertPoint.Content = T("Punt invoegen", "Insert point");
        DeletePoint.Content = T("Punt wissen", "Delete point");
        ResetRoute.Content = T("Route herstellen", "Reset route");
        ResetRoute.ToolTip = T("Herstel de route zoals bij het openen.", "Restore this route to its original position.");
        Save.Content = T("Opslaan", "Save");
        Save.ToolTip = "Ctrl+S";
        Cancel.Content = T("Annuleren", "Cancel");
        AutomationProperties.SetName(Routes, RouteLabel.Text);
        AutomationProperties.SetName(Points, T("Routepunten", "Route points"));
        AutomationProperties.SetName(ZoomOut, (string)ZoomOut.ToolTip);
        AutomationProperties.SetName(ZoomIn, (string)ZoomIn.ToolTip);
        AutomationProperties.SetName(Chart, Heading.Text);
        Routes.ItemsSource = loops.Select(l => l.Name).ToArray();
        Chart.Data = islands;
        Chart.AxisCulture = CultureInfo.GetCultureInfo(T("nl-BE", "en-GB"));
        Chart.Routes = Loops;
        Chart.Pick = (r, i) => Select(r, i);
        Chart.Preview = p =>
        {
            if (p == null) { Select(route, point); return; }
            ShowCoordinates(p.Value);
            Feedback(PatrolRoutes.Error(Current.Move(point, p.Value).Points, dutch));
        };
        Chart.Commit = p =>
        {
            var changed = Current.Move(point, p);
            if (PatrolRoutes.Error(changed.Points, dutch) is { } problem)
            {
                Select(route, point);
                Status.Text = problem + T(" Punt teruggezet.", " Point restored.");
                Status.Foreground = (Brush)FindResource("Failure");
            }
            else Apply(changed, point);
        };
        Select(0, 0);
        Loaded += (_, _) => Chart.Fit(null);
    }

    private void Select(int r, int i, bool keepInput = false)
    {
        filling = true;
        route = Chart.Route = Routes.SelectedIndex = r;
        point = Chart.Waypoint = i;
        Routes.ToolTip = Current.Name;
        if (rows != Nodes)
        {
            rows = Nodes;
            Points.ItemsSource = Nodes.Select((p, index) => new Row(index + 1, p.X, p.Y)).ToArray();
        }
        Points.SelectedIndex = point;
        Points.ScrollIntoView(Points.SelectedItem);
        XLabel.Text = $"{PointLabel.Text} {point + 1} · X (m)";
        YLabel.Text = $"{PointLabel.Text} {point + 1} · Y (m)";
        AutomationProperties.SetName(PointX, XLabel.Text);
        AutomationProperties.SetName(PointY, YLabel.Text);
        if (!keepInput)
        {
            typing = false;
            ShowCoordinates(Nodes[point]);
        }
        string distance = (Current.Length / 1000).ToString("0.00", Chart.AxisCulture);
        RouteInfo.Text = T($"{Nodes.Length}/32 punten", $"{Nodes.Length}/32 points") + $"   ·   {distance} km";
        filling = false;
        Feedback(null);
        Chart.InvalidateVisual();
    }

    private void ShowCoordinates(PatrolPoint value)
    {
        bool previous = filling;
        filling = true;
        PointX.Text = value.X.ToString(CultureInfo.InvariantCulture);
        PointY.Text = value.Y.ToString(CultureInfo.InvariantCulture);
        filling = previous;
    }

    private void RouteChanged(object sender, SelectionChangedEventArgs e)
    {
        if (filling || Routes.SelectedIndex < 0) return;
        Select(Routes.SelectedIndex, 0);
        Chart.Fit(route);
    }

    private void PointChanged(object sender, SelectionChangedEventArgs e)
    {
        if (filling || Points.SelectedIndex < 0) return;
        Select(route, Points.SelectedIndex);
        Chart.RevealPoint();
    }

    private void CoordinateChanged(object sender, TextChangedEventArgs e)
    {
        if (filling) return;
        static bool Read(TextBox box, out int n) => int.TryParse(box.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out n);
        if (!Read(PointX, out int x) || !Read(PointY, out int y))
        {
            Feedback(T("Vul X en Y in hele meters in.", "Enter X and Y in whole metres."));
            return;
        }
        var changed = Current.Move(point, new(x, y));
        if (PatrolRoutes.Error(changed.Points, dutch) is { } problem) Feedback(problem);
        else Apply(changed, point, keepInput: true);
    }

    private PatrolLoop Inserted()
    {
        var a = Nodes[point];
        var b = Nodes[(point + 1) % Nodes.Length];
        PatrolPoint middle = new((a.X + b.X) / 2, (a.Y + b.Y) / 2);
        return Current with { Points = [.. Nodes[..(point + 1)], middle, .. Nodes[(point + 1)..]] };
    }

    private PatrolLoop Deleted() => Current with { Points = [.. Nodes[..point], .. Nodes[(point + 1)..]] };

    private void Feedback(string? error)
    {
        bool valid = error == null;
        invalid = !valid;
        Routes.IsEnabled = Points.IsEnabled = Chart.Editable = valid;
        foreach (var box in new[] { PointX, PointY })
            if (valid) box.ClearValue(BorderBrushProperty);
            else box.BorderBrush = (Brush)FindResource("Failure");
        var insertError = PatrolRoutes.Error(Inserted().Points, dutch);
        var deleteError = PatrolRoutes.Error(Deleted().Points, dutch);
        InsertPoint.IsEnabled = valid && insertError == null;
        DeletePoint.IsEnabled = valid && deleteError == null;
        InsertPoint.ToolTip = insertError ?? T("Voeg een punt halverwege het volgende stuk in.", "Split the next segment at its midpoint.");
        DeletePoint.ToolTip = deleteError ?? T("Verbind de twee naburige punten.", "Join the neighbouring points.");
        ToolTipService.SetShowOnDisabled(InsertPoint, true);
        ToolTipService.SetShowOnDisabled(DeletePoint, true);
        Undo.IsEnabled = invalid || undo.Count != 0;
        Redo.IsEnabled = valid && redo.Count != 0;
        bool Changed(int n) => !Loops[n].Points.SequenceEqual(initial[n].Points);
        ResetRoute.IsEnabled = invalid || Changed(route);
        int changes = Enumerable.Range(0, Loops.Length).Count(Changed);
        Save.IsEnabled = valid && changes > 0;
        Status.Foreground = (Brush)FindResource(valid ? "Muted" : "Failure");
        Status.Text = error ?? (changes switch
        {
            0 => T("De route sluit vanzelf. Laat minstens 12 m tussen twee punten.",
                   "The route closes automatically. Leave at least 12 m between points."),
            1 => T("1 route gewijzigd", "1 route changed"),
            _ => T($"{changes} routes gewijzigd", $"{changes} routes changed")
        });
    }

    private void Apply(PatrolLoop changed, int index, bool keepInput = false)
    {
        if (PatrolRoutes.Error(changed.Points, dutch) is { } problem) { Feedback(problem); return; }
        if (!changed.Points.SequenceEqual(Nodes))
        {
            // One undo step per drag or continuous edit of a coordinate pair.
            if (!keepInput || !typing) undo.Push(new(route, point, Current));
            redo.Clear();
            Loops[route] = changed;
            typing = keepInput;
        }
        Select(route, index, keepInput);
        if (keepInput) Chart.RevealPoint();
    }

    private void History(bool forward)
    {
        if (Chart.IsMouseCaptured) return;
        if (invalid)
        {
            if (forward) return;
            // Valid prefixes are shown on the chart as the user types. Discard
            // the entire unfinished coordinate pair, never save or redo a prefix.
            if (typing && undo.TryPop(out var start)) Loops[route] = start.Snapshot;
            Select(route, point);
            Chart.RevealPoint();
            return;
        }
        var (from, to) = forward ? (redo, undo) : (undo, redo);
        if (!from.TryPop(out var edit)) return;
        to.Push(new(edit.Route, edit.Route == route ? point : 0, Loops[edit.Route]));
        Loops[edit.Route] = edit.Snapshot;
        Select(edit.Route, edit.Index);
        Chart.RevealPoint();
    }

    private void HistoryClick(object sender, RoutedEventArgs e) => History(sender == Redo);
    private void ZoomClick(object sender, RoutedEventArgs e) => Chart.Zoom(sender == ZoomIn ? 1.4 : 1 / 1.4);
    private void FitClick(object sender, RoutedEventArgs e) => Chart.Fit(sender == Fit ? null : route);
    private void InsertClick(object sender, RoutedEventArgs e)
    {
        if (!InsertPoint.IsEnabled) return;
        Apply(Inserted(), point + 1);
        Chart.RevealPoint();
    }
    private void DeleteClick(object sender, RoutedEventArgs e)
    {
        if (!DeletePoint.IsEnabled) return;
        Apply(Deleted(), Math.Min(point, Nodes.Length - 2));
        Chart.RevealPoint();
    }
    private void ResetClick(object sender, RoutedEventArgs e)
    {
        Apply(initial[route], 0);
        Chart.Fit(route);
    }
    private void SaveClick(object sender, RoutedEventArgs e)
    {
        if (Save.IsEnabled && !Chart.IsMouseCaptured) DialogResult = true;
    }
    private void KeyPressed(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape && Chart.CancelDrag()) { e.Handled = true; return; }
        if (Keyboard.Modifiers == ModifierKeys.Control)
        {
            if (e.Key == Key.S) SaveClick(sender, e);
            else if (e.Key is Key.Z or Key.Y) History(e.Key == Key.Y);
            else return;
            e.Handled = true;
        }
        else if (e.Key == Key.Enter && (PointX.IsKeyboardFocused || PointY.IsKeyboardFocused))
        {
            if (!invalid) { Select(route, point); Chart.Focus(); Chart.RevealPoint(); }
            e.Handled = true;
        }
    }
}
