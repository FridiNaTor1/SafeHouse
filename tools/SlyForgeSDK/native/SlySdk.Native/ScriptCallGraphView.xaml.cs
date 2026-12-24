using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class ScriptCallGraphView : UserControl
{
    private CancellationTokenSource? analysis;
    private LuaCallGraph? graph;
    private LuaCallGraph.Function? presentedFunction;
    private VirtualizingStackPanel? callPanel;
    private string? documentPath, documentSource, analysisError;
    private int selectedLine = 1;
    private bool english;
    private int zoom;
    private (double Width, double Height) linkSize;
    private double[] callEndpoints = [];

    public event Action<int>? JumpRequested;
    public event Action<int>? ActiveFunctionChanged;

    public ScriptCallGraphView()
    {
        InitializeComponent();
        GraphBody.LayoutUpdated += (_, _) => DrawLinks();
        Unloaded += (_, _) => SetDocument(null, null);
        SetLanguage(false);
    }

    public void SetDocument(string? path, string? source)
    {
        if (path is null || !path.EndsWith(".lua", StringComparison.OrdinalIgnoreCase))
            (path, source) = (null, null);
        if (path == documentPath && source == documentSource) return;

        analysis?.Cancel();
        analysis = null;
        graph = null;
        analysisError = null;
        documentPath = path;
        documentSource = source;
        if (source is not null)
        {
            var request = new CancellationTokenSource();
            analysis = request;
            _ = ReadGraphAsync(source, request);
        }
        PresentGraph(force: true);
    }

    public void SelectLine(int line)
    {
        selectedLine = Math.Max(1, line);
        PresentGraph(force: false);
    }

    public void SetLanguage(bool useEnglish)
    {
        english = useEnglish;
        ZoomOut.ToolTip = Text("Zoom uit", "Zoom out");
        ZoomIn.ToolTip = Text("Zoom in", "Zoom in");
        AutomationProperties.SetName(ZoomOut, (string)ZoomOut.ToolTip);
        AutomationProperties.SetName(ZoomIn, (string)ZoomIn.ToolTip);
        PresentGraph(force: true);
    }

    private async Task ReadGraphAsync(string source, CancellationTokenSource request)
    {
        try
        {
            var token = request.Token;
            var parsed = await Task.Run(() => LuaCallGraph.Parse(source, token), token);
            if (analysis == request) graph = parsed;
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { }
        catch (Exception issue)
        {
            if (analysis == request) analysisError = issue.Message;
        }
        finally
        {
            if (analysis == request)
            {
                analysis = null;
                PresentGraph(force: true);
            }
            request.Dispose();
        }
    }

    private void PresentGraph(bool force)
    {
        var function = graph?.AtLine(selectedLine);
        var differentFunction = !ReferenceEquals(function, presentedFunction);
        if (!force && !differentFunction) return;
        presentedFunction = function;
        GraphTitle.Text = Text("Oproepgrafiek", "Call Graph");
        if (documentPath is { } path) GraphTitle.Text += " · " + Path.GetFileName(path);
        var navigationHint = Text("Klik op een knooppunt om naar de bronregel te gaan. De grafiek toont aanroepen met een naam in de bron.",
            "Click a node to jump to its source line. The graph shows named calls in the source.");
        GraphTitle.ToolTip = documentPath is null ? navigationHint : $"{documentPath}\n{navigationHint}";

        GraphBody.Visibility = function is null ? Visibility.Collapsed : Visibility.Visible;
        EmptyMessage.Visibility = function is null ? Visibility.Visible : Visibility.Collapsed;
        EmptyMessage.ToolTip = analysisError;
        UpdateZoomControls();
        if (function is null)
        {
            CallList.ItemsSource = null;
            EmptyMessage.Text = analysis is not null ? Text("Lua-bron wordt gelezen…", "Reading Lua source…")
                : analysisError is not null ? Text("Oproepgrafiek kan niet worden opgebouwd.", "Call graph could not be built.")
                : Text("Selecteer een Lua-bestand.", "Select a Lua file.");
            return;
        }

        var label = function.Name is { } name ? name + "()"
            : ReferenceEquals(function, graph!.FileScope) ? Text("Bestandsniveau", "File scope") : Text("Naamloze functie", "Anonymous function");
        ActiveNodeText.Text = WrapMemberNames(label);
        ActiveNode.Tag = function.Line;
        ActiveNode.ToolTip = Hint(label, function.Line);
        AutomationProperties.SetName(ActiveNode, (string)ActiveNode.ToolTip);
        var calls = function.Calls.Select(call =>
        {
            string signature = call.Name + "()";
            return new CallNode(WrapMemberNames(signature), call.Line, Hint(signature, call.Line));
        }).ToArray();
        CallList.ItemsSource = calls;
        CallList.Visibility = calls.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        NoCalls.Visibility = calls.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        NoCalls.Text = Text("Geen directe aanroepen met een naam.", "No direct named calls.");
        if (calls.Length != 0) CallList.ScrollIntoView(calls[0]);
        if (differentFunction && function.Name is not null) ActiveFunctionChanged?.Invoke(function.Line);
    }

    private void JumpToCall(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: int line }) JumpRequested?.Invoke(line);
    }

    private void ChangeZoom(object sender, RoutedEventArgs e)
    {
        zoom = Math.Clamp(zoom + (ReferenceEquals(sender, ZoomIn) ? 1 : -1), -2, 3);
        ApplyZoom();
        UpdateZoomControls();
    }

    protected override void OnPropertyChanged(DependencyPropertyChangedEventArgs e)
    {
        base.OnPropertyChanged(e);
        if (e.Property == FontSizeProperty && GraphBody is not null) ApplyZoom();
    }

    private void ApplyZoom()
    {
        if (zoom == 0) GraphBody.ClearValue(TextElement.FontSizeProperty);
        else GraphBody.SetValue(TextElement.FontSizeProperty, FontSize * (1 + zoom * .12));
    }

    private void UpdateZoomControls()
    {
        ZoomOut.IsEnabled = presentedFunction is not null && zoom > -2;
        ZoomIn.IsEnabled = presentedFunction is not null && zoom < 3;
    }

    private void DrawLinks()
    {
        if (!GraphBody.IsVisible || LinkCanvas.ActualHeight <= 0 || !CallList.IsVisible)
        {
            if (Links.Data is not null) Links.Data = null;
            callEndpoints = [];
            return;
        }

        callPanel ??= FindCallPanel(CallList);
        if (callPanel is null) return;
        var size = (Width: LinkCanvas.ActualWidth, Height: LinkCanvas.ActualHeight);
        var endpoints = callPanel.Children.OfType<ListBoxItem>()
            .Select(item => item.TranslatePoint(new Point(0, item.ActualHeight / 2), LinkCanvas).Y)
            .Where(y => y >= 0 && y <= size.Height).ToArray();
        if (size == linkSize && endpoints.SequenceEqual(callEndpoints)) return;
        linkSize = size;
        callEndpoints = endpoints;

        var geometry = new StreamGeometry();
        using (var edges = geometry.Open())
        {
            var origin = new Point(0, size.Height / 2);
            foreach (double y in endpoints)
            {
                edges.BeginFigure(origin, isFilled: false, isClosed: false);
                edges.BezierTo(new Point(size.Width * .45, origin.Y), new Point(size.Width * .55, y),
                    new Point(size.Width - 1, y), isStroked: true, isSmoothJoin: true);
                edges.BeginFigure(new Point(size.Width - 5, y - 3), isFilled: false, isClosed: false);
                edges.LineTo(new Point(size.Width - 1, y), isStroked: true, isSmoothJoin: false);
                edges.LineTo(new Point(size.Width - 5, y + 3), isStroked: true, isSmoothJoin: false);
            }
        }
        geometry.Freeze();
        Links.Data = geometry;
    }

    private static VirtualizingStackPanel? FindCallPanel(DependencyObject parent)
    {
        if (parent is VirtualizingStackPanel panel) return panel;
        for (int index = 0; index < VisualTreeHelper.GetChildrenCount(parent); index++)
            if (FindCallPanel(VisualTreeHelper.GetChild(parent, index)) is { } child) return child;
        return null;
    }

    private string Hint(string label, int line) => $"{label} · {Text("regel", "line")} {line}";
    private string Text(string dutch, string translation) => english ? translation : dutch;
    private static string WrapMemberNames(string name) => name.Replace(".", ".\u200b").Replace(":", ":\u200b");

    private sealed record CallNode(string Label, int Line, string Hint);
}
