using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    internal sealed record LibraryPreview(Model3DGroup Model, int Triangles, ModelBuilderDocument? Editable, int Textured);
    internal sealed record LibraryItem(string Name, string Source, Func<CancellationToken, Task<LibraryPreview>> Load)
    {
        internal LibraryItem(string name, string source, Func<CancellationToken, LibraryPreview> read)
            : this(name, source, token => Task.Run(() => read(token), token)) { }
        public string DisplayName { get; } = $"{Name} · {Source}";
        internal string? Hint { get; init; }
    }

    internal Func<LibraryItem[]>? ReadLibrary { get; set; }

    private void OpenPartLibrary(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var dialog = new ModelLibraryDialog(this);
        if (dialog.ShowDialog() == true && dialog.Selection?.Editable is { } source)
            ImportLibraryDocument(source);
    });

    internal sealed class ModelLibraryDialog : Window
    {
        internal readonly TextBox Search = new();
        internal readonly ListBox Models = new();
        internal readonly Button AddParts = new() { IsEnabled = false };
        internal readonly Viewport3D View = new() { ClipToBounds = true };
        internal Task Pending { get; private set; } = Task.CompletedTask;
        internal LibraryPreview? Selection { get; private set; }

        private readonly ModelBuilderWindow builder;
        private readonly ModelVisual3D shape = new();
        private readonly TextBlock notice = new() { TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12) };
        private readonly TextBlock detail = new() { TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        private readonly TextBlock stats = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 7, 0, 0) };
        private readonly SemaphoreSlim reader = new(1, 1);
        private CancellationTokenSource? active;
        private double yaw, pitch;

        internal ModelLibraryDialog(ModelBuilderWindow owner)
        {
            Owner = builder = owner;
            Title = T("Modelbibliotheek", "Model library");
            Width = 840; Height = 535; MinWidth = 610; MinHeight = 386;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = owner.Background; Foreground = owner.Foreground;
            FontFamily = owner.FontFamily; FontSize = owner.FontSize; UseLayoutRounding = true;
            Brush Ink(string key) => (Brush)owner.FindResource(key);
            var items = owner.ReadLibrary?.Invoke() ?? [];
            var panel = new DockPanel();
            Content = new Border { Background = Background, Padding = new Thickness(14), Child = panel };
            var footer = new DockPanel { Margin = new Thickness(0, 12, 0, 0) };
            DockPanel.SetDock(footer, Dock.Bottom);
            panel.Children.Add(footer);
            var close = new Button { Content = T("Sluiten", "Close"), IsCancel = true, Margin = new Thickness(8, 0, 0, 0) };
            AddParts.Content = T("Neem onderdelen over", "Add parts");
            AddParts.Click += (_, _) => { if (Selection?.Editable != null) DialogResult = true; };
            DockPanel.SetDock(close, Dock.Right);
            DockPanel.SetDock(AddParts, Dock.Right);
            footer.Children.Add(close);
            footer.Children.Add(AddParts);
            detail.Margin = new Thickness(0, 0, 12, 0);
            footer.Children.Add(detail);

            var columns = new Grid();
            columns.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(46, GridUnitType.Star) });
            columns.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(54, GridUnitType.Star) });
            panel.Children.Add(columns);
            var left = new DockPanel { Margin = new Thickness(0, 0, 12, 0) };
            columns.Children.Add(left);
            var searchBox = new Grid { Margin = new Thickness(0, 0, 0, 8) };
            var hint = new TextBlock { Text = T("Zoek op model of bron", "Search by model or source"),
                Foreground = Ink("Muted"), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(11, 0, 0, 0),
                IsHitTestVisible = false };
            AutomationProperties.SetName(Search, hint.Text);
            searchBox.Children.Add(Search);
            searchBox.Children.Add(hint);
            DockPanel.SetDock(searchBox, Dock.Top);
            left.Children.Add(searchBox);
            var caption = new FrameworkElementFactory(typeof(TextBlock));
            caption.SetValue(TextBlock.TextWrappingProperty, TextWrapping.Wrap);
            caption.SetBinding(TextBlock.TextProperty, new Binding(nameof(LibraryItem.DisplayName)));
            Models.ItemTemplate = new DataTemplate { VisualTree = caption };
            VirtualizingPanel.SetVirtualizationMode(Models, VirtualizationMode.Recycling);
            left.Children.Add(Models);

            var right = new DockPanel();
            Grid.SetColumn(right, 1);
            columns.Children.Add(right);
            var name = new TextBlock { Text = T("Voorbeeld", "Preview"),
                FontWeight = FontWeights.SemiBold, FontSize = 14, TextWrapping = TextWrapping.Wrap,
                Margin = new Thickness(0, 3, 0, 10) };
            DockPanel.SetDock(name, Dock.Top);
            right.Children.Add(name);
            stats.Foreground = Ink("Muted");
            DockPanel.SetDock(stats, Dock.Bottom);
            right.Children.Add(stats);
            var area = new Grid { Background = Ink("Viewport"), ClipToBounds = true };
            right.Children.Add(area);
            area.Children.Add(View);
            area.Children.Add(notice);
            var lights = new Model3DGroup();
            lights.Children.Add(new AmbientLight(Color.FromRgb(144, 151, 175)));
            lights.Children.Add(new DirectionalLight(Colors.Wheat, new Vector3D(-3, -5, -4)));
            lights.Children.Add(new DirectionalLight(Color.FromRgb(80, 90, 125), new Vector3D(4, -1, 2)));
            View.Children.Add(new ModelVisual3D { Content = lights });
            View.Children.Add(shape);
            View.SizeChanged += (_, _) => Frame();
            Point last = default;
            area.MouseLeftButtonDown += (_, e) =>
            {
                if (Selection == null) return;
                last = e.GetPosition(area);
                area.CaptureMouse();
            };
            area.MouseLeftButtonUp += (_, _) => area.ReleaseMouseCapture();
            area.MouseMove += (_, e) =>
            {
                if (!area.IsMouseCaptured || e.LeftButton != MouseButtonState.Pressed) return;
                var point = e.GetPosition(area);
                yaw -= (point.X - last.X) * .012;
                pitch = Math.Clamp(pitch + (point.Y - last.Y) * .012, -1.45, 1.45);
                last = point;
                Frame();
            };

            Models.SelectionChanged += (_, _) =>
            {
                var item = Models.SelectedItem as LibraryItem;
                name.Text = item?.DisplayName ?? T("Voorbeeld", "Preview");
                Pending = UpdatePreview(item);
                if (item != null) RevealSelection();
            };
            Models.SizeChanged += (_, _) => RevealSelection();
            Search.TextChanged += (_, _) => Filter();
            Closed += (_, _) => active?.Cancel();
            Loaded += (_, _) => Search.Focus();
            Filter();

            void Filter()
            {
                var term = Search.Text.Trim();
                hint.Visibility = term.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
                Models.ItemsSource = term.Length == 0 ? items :
                    items.Where(x => x.DisplayName.Contains(term, StringComparison.OrdinalIgnoreCase)).ToArray();
                if (Models.Items.Count == 0) Pending = UpdatePreview(null);
                else Models.SelectedIndex = 0;
            }

            // After filtering, the virtualized rows can still have their old positions.
            void RevealSelection() => Dispatcher.InvokeAsync(() =>
            {
                if (Models.IsLoaded && Models.SelectedItem is { } selected) Models.ScrollIntoView(selected);
            }, System.Windows.Threading.DispatcherPriority.Loaded);
        }

        private string T(string nl, string en) => builder.T(nl, en);

        private async Task UpdatePreview(LibraryItem? item)
        {
            active?.Cancel();
            active = null;
            Selection = null;
            shape.Content = null;
            View.Cursor = null;
            AddParts.IsEnabled = false;
            stats.Text = detail.Text = "";
            notice.ToolTip = null;
            if (item == null)
            {
                notice.Text = T("Geen modellen gevonden.", "No matching models.");
                return;
            }
            notice.Text = T("Voorbeeld laden…", "Loading preview…");
            using var request = new CancellationTokenSource();
            active = request;
            var token = request.Token;
            try
            {
                // Debounce keyboard browsing. The synchronous mesh loaders share a single worker slot.
                await Task.Delay(85, token);
                await reader.WaitAsync(token);
                LibraryPreview preview;
                try { preview = await item.Load(token); }
                finally { reader.Release(); }
                token.ThrowIfCancellationRequested();
                var bounds = preview.Model.Bounds;
                double span = bounds.SizeX + bounds.SizeY + bounds.SizeZ;
                if (bounds.IsEmpty || !(span > 0) || !double.IsFinite(span) || preview.Triangles <= 0)
                    throw new System.IO.InvalidDataException(T("Geen zichtbare geometrie.", "No visible geometry."));
                Selection = preview;
                shape.Content = preview.Model;
                yaw = .78; pitch = .38;
                Frame();
                notice.Text = "";
                View.Cursor = Cursors.Hand;
                var surface = preview.Textured == 0 ? T("Basiskleur", "Base color")
                    : preview.Textured == preview.Triangles ? T("Textuur", "Textured") : T("Deels getextureerd", "Partly textured");
                stats.Text = T($"{surface} · {preview.Triangles:N0} driehoeken · Sleep om te draaien",
                    $"{surface} · {preview.Triangles:N0} triangles · Drag to rotate");
                AddParts.IsEnabled = preview.Editable != null;
                detail.Text = item.Hint ?? (preview.Editable switch
                {
                    null => T("Voeg dit model toe als scène-object via Assets.", "Add this model as a scene object from Assets."),
                    { Parts.Length: 1 } => T("1 bewerkbaar onderdeel met materiaal.", "1 editable part with material."),
                    var draft => T($"{draft.Parts.Length} bewerkbare onderdelen met materialen.",
                        $"{draft.Parts.Length} editable parts with materials.")
                });
                AddParts.ToolTip = preview.Editable == null ? null :
                    T("Neem ook de koppelpunten en deuranimaties over.", "Also include mount points and door animations.");
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { }
            catch (Exception issue)
            {
                if (token.IsCancellationRequested) return;
                Selection = null;
                shape.Content = null;
                AddParts.IsEnabled = false;
                notice.Text = T("Geen voorbeeld beschikbaar voor dit model.", "No preview available for this model.");
                notice.ToolTip = issue.Message;
            }
            finally { if (active == request) active = null; }
        }

        private void Frame()
        {
            if (Selection is not { } current || View.ActualWidth <= 0 || View.ActualHeight <= 0) return;
            var b = current.Model.Bounds;
            var center = new Point3D(b.X + b.SizeX / 2, b.Y + b.SizeY / 2, b.Z + b.SizeZ / 2);
            var eye = new Vector3D(Math.Sin(yaw) * Math.Cos(pitch), Math.Sin(pitch), Math.Cos(yaw) * Math.Cos(pitch));
            var right = new Vector3D(Math.Cos(yaw), 0, -Math.Sin(yaw));
            var up = Vector3D.CrossProduct(eye, right);
            // Project the whole bounding box onto the camera axes, also after rotation or resize.
            double Span(Vector3D v) => Math.Abs(b.SizeX * v.X) + Math.Abs(b.SizeY * v.Y) + Math.Abs(b.SizeZ * v.Z);
            var width = Math.Max(Span(right), Span(up) * View.ActualWidth / View.ActualHeight);
            var distance = b.SizeX + b.SizeY + b.SizeZ;
            View.Camera = new OrthographicCamera(center + eye * distance, -eye, up, Math.Max(width * 1.12, distance * .01))
                { NearPlaneDistance = distance * .01, FarPlaneDistance = distance * 3 };
        }
    }

    private void ImportLibraryDocument(ModelBuilderDocument source)
    {
        source.Validate();
        if (parts.Length + source.Parts.Length > PartLimit)
            throw new System.IO.InvalidDataException(T($"Dit model heeft ruimte voor {PartLimit - parts.Length} extra onderdelen.",
                $"This model has space for {PartLimit - parts.Length} additional parts."));
        if (source.Parts.Length == 0) return;

        // Reserve names before committing. A second copy must animate its own door and hinge.
        var names = parts.Select(part => part.Name).Concat(attachmentPoints.Select(point => point.Name))
            .Append(ModelName.Text.Trim()).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var clips = doorMotions.Select(motion => motion.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        static string Reserve(HashSet<string> used, string stem, int limit)
        {
            var name = stem;
            for (int n = 2; !used.Add(name); n++)
            {
                string suffix = "_" + n;
                name = stem[..Math.Min(stem.Length, limit - suffix.Length)] + suffix;
            }
            return name;
        }

        var partNames = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var copied = source.Parts.Select(part =>
        {
            var next = Reserve(names, part.Name, 90);
            partNames[part.Name] = next;
            return part with { Name = next };
        }).ToArray();
        var mountNames = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var mounts = (source.AttachmentPoints ?? []).Select(point =>
        {
            var next = Reserve(names, point.Name, ModelBuilderDocument.MaxAttachmentName);
            mountNames[point.Name] = next;
            return point with { Name = next };
        }).ToArray();
        var motions = (source.DoorMotions ?? []).Select(motion => motion with
        {
            Name = Reserve(clips, motion.Name, ModelBuilderDocument.MaxAttachmentName),
            Part = partNames[motion.Part], Hinge = mountNames[motion.Hinge],
            LinkedParts = motion.LinkedParts?.Select(name => partNames[name]).ToArray()
        }).ToArray();

        Commit([.. parts, .. copied], parts.Length, nextAttachments: [.. attachmentPoints, .. mounts],
            selectedAttachment: mounts.Length > 0 ? attachmentPoints.Length : null,
            nextMotions: [.. doorMotions, .. motions], selectedMotion: motions.Length > 0 ? doorMotions.Length : null,
            separate: PreservePartPivots.IsChecked == true || source.PreservePartPivots);
        IsolatePart.IsChecked = false;
        ApplyIsolation();
        SetMeshTool(MeshEditTool.Move);
        FrameModel();
        BuilderStatus.Text = T($"Toegevoegd · {copied.Length} onderdelen, {mounts.Length} koppelpunten, {motions.Length} deuranimaties.",
            $"Added · {copied.Length} parts, {mounts.Length} mount points, {motions.Length} door animations.");
    }
}
