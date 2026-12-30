using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private void ChooseGameModel(MainWindow studio) => OpenCatalog(studio.LogicCatalog);

    private void OpenCatalog(Func<CancellationToken, Task<LogicCatalogItem[]>> read)
    {
        if (busy || refreshing || drag != null || !NumbersReady()) return;
        var area = MainWindow.ComponentWorkArea(this);
        var dialog = new Window
        {
            Owner = this, ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(890, area.Width * .95), Height = Math.Min(635, area.Height * .94),
            MinWidth = Math.Min(535, area.Width * .95), MinHeight = Math.Min(390, area.Height * .94),
            Title = T("Spelobject toevoegen", "Add game object") + (edition == null ? "" : " · " + edition),
            Background = Ink("WindowBackground"), Foreground = Ink("Text"), FontFamily = FontFamily, FontSize = FontSize
        };
        AutomationProperties.SetAutomationId(dialog, "logic-catalog");
        var dock = new DockPanel { Margin = new Thickness(15) };
        dialog.Content = dock;
        var actions = new WrapPanel { Margin = new Thickness(0, 10, 0, 0), HorizontalAlignment = HorizontalAlignment.Right };
        DockPanel.SetDock(actions, Dock.Bottom);
        dock.Children.Add(actions);
        Btn(actions, T("Annuleren", "Cancel"), () => dialog.DialogResult = false).IsCancel = true;
        var add = Btn(actions, T("Privékopie plaatsen", "Place private copy"), () => dialog.DialogResult = true, primary: true);
        add.IsEnabled = false;
        AutomationProperties.SetAutomationId(add, "logic-catalog-add");
        var content = new Grid { MinHeight = 330 };
        dock.Children.Add(new ScrollViewer { Content = content, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled });
        content.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(42, GridUnitType.Star) });
        content.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(58, GridUnitType.Star) });
        var list = new DockPanel { Margin = new Thickness(0,0,14,0) };
        var right = new DockPanel();
        Grid.SetColumn(right, 1);
        content.Children.Add(list);
        content.Children.Add(right);
        var filter = new StackPanel();
        DockPanel.SetDock(filter, Dock.Top);
        list.Children.Add(filter);
        var heading = Label(filter, T("Zoek op naam of level", "Search by name or level"), true);
        var search = new TextBox { Margin = Gap, MaxLength = 100, MinHeight = 30 };
        AutomationProperties.SetLabeledBy(search, heading);
        AutomationProperties.SetAutomationId(search, "logic-catalog-search");
        filter.Children.Add(search);
        var total = Label(filter, T("Catalogus laden…", "Loading catalog…"));
        var caption = new FrameworkElementFactory(typeof(TextBlock));
        caption.SetValue(TextBlock.TextWrappingProperty, TextWrapping.Wrap);
        caption.SetBinding(TextBlock.TextProperty, new Binding(nameof(LogicCatalogItem.Caption)));
        var rows = new ListBox { ItemTemplate = new DataTemplate { VisualTree = caption }, MinHeight = 155,
            HorizontalContentAlignment = HorizontalAlignment.Stretch };
        // Keep the list virtualized inside the outer scroll viewer on a small display.
        dialog.SizeChanged += (_, _) => rows.Height = Math.Max(155, dialog.ActualHeight - 237);
        VirtualizingPanel.SetVirtualizationMode(rows, VirtualizationMode.Recycling);
        ScrollViewer.SetHorizontalScrollBarVisibility(rows, ScrollBarVisibility.Disabled);
        AutomationProperties.SetAutomationId(rows, "logic-catalog-list");
        AutomationProperties.SetName(rows, dialog.Title);
        list.Children.Add(rows);

        var options = new StackPanel();
        DockPanel.SetDock(options, Dock.Bottom);
        right.Children.Add(options);
        var info = Label(options, "");
        info.Margin = new Thickness(0, 7, 0, 5);
        AutomationProperties.SetLiveSetting(info, AutomationLiveSetting.Polite);
        var textures = new CheckBox { IsChecked = true, Foreground = Ink("Text"), Margin = Gap,
            Content = new TextBlock { Text = T("Beschikbare texturen meenemen", "Include available textures"), TextWrapping = TextWrapping.Wrap } };
        options.Children.Add(textures);
        var title = Label(options, T("Als de speler nadert", "When the player approaches"), true);
        var reaction = new ComboBox { Margin = Gap, ItemTemplate = (DataTemplate)FindResource("LogicPickerText"),
            ItemsSource = new[] { T("Geen actie", "No action"), T("45° draaien", "Turn 45°"),
                T("Omhoog en terug", "Lift and return"), T("Bericht tonen", "Show message") }, SelectedIndex = 1 };
        AutomationProperties.SetLabeledBy(reaction, title);
        AutomationProperties.SetAutomationId(reaction, "logic-catalog-reaction");
        options.Children.Add(reaction);
        Label(options, T("Je kopieert de stilstaande vorm en maakt eigen knopen. Spelcode, animaties en botsingen blijven achter. Houd de kopie en je mod privé.",
            "Copy the static shape and create your own nodes. Game code, animations and collisions stay behind. Keep the copy and mod private."));
        var preview = new Viewport3D { ClipToBounds = true, MinHeight = 145 };
        var panel = new Border { Background = Ink("Viewport"), Child = preview, Cursor = Cursors.Hand };
        right.Children.Add(panel);
        var lights = new Model3DGroup();
        lights.Children.Add(new AmbientLight(Color.FromRgb(150,150,166)));
        lights.Children.Add(new DirectionalLight(Colors.White, new Vector3D(-3,-4,-1)));
        lights.Children.Add(new DirectionalLight(Color.FromRgb(122,148,185), new Vector3D(4,-1,3)));
        var shape = new ModelVisual3D();
        preview.Children.Add(new ModelVisual3D { Content = lights });
        preview.Children.Add(shape);
        double yaw = .66, pitch = .32;
        void FrameModel()
        {
            if (shape.Content is not { } model || preview.ActualHeight < 1 || preview.ActualWidth < 1) return;
            var b = model.Bounds;
            var center = new Point3D(b.X + b.SizeX/2, b.Y + b.SizeY/2, b.Z + b.SizeZ/2);
            var eye = new Vector3D(Math.Sin(yaw)*Math.Cos(pitch), Math.Sin(pitch), Math.Cos(yaw)*Math.Cos(pitch));
            var side = new Vector3D(Math.Cos(yaw), 0, -Math.Sin(yaw));
            var up = Vector3D.CrossProduct(eye, side);
            double Span(Vector3D d) => Math.Abs(b.SizeX*d.X) + Math.Abs(b.SizeY*d.Y) + Math.Abs(b.SizeZ*d.Z);
            var width = Math.Max(Span(side), Span(up) * preview.ActualWidth / preview.ActualHeight);
            var distance = b.SizeX + b.SizeY + b.SizeZ;
            preview.Camera = new OrthographicCamera(center + eye*distance, -eye, up, Math.Max(width*1.1, distance*.01))
                { NearPlaneDistance = distance*.01, FarPlaneDistance = distance*3 };
        }
        Point last = default;
        preview.SizeChanged += (_, _) => FrameModel();
        panel.MouseLeftButtonDown += (_, e) => { last = e.GetPosition(panel); panel.CaptureMouse(); };
        panel.MouseLeftButtonUp += (_, _) => panel.ReleaseMouseCapture();
        panel.MouseMove += (_, e) =>
        {
            if (!panel.IsMouseCaptured) return;
            var p = e.GetPosition(panel);
            yaw -= (p.X-last.X)*.012;
            pitch = Math.Clamp(pitch+(p.Y-last.Y)*.012, -1.5, 1.5);
            last = p;
            FrameModel();
        };

        using var lifetime = new CancellationTokenSource();
        var token = lifetime.Token;
        var gate = new SemaphoreSlim(1,1);
        CancellationTokenSource? active = null;
        LogicCatalogItem[] entries = [];
        (ModelBuilderDocument Source, byte[] Glb)? selectedModel = null;
        async void ShowItem()
        {
            active?.Cancel();
            selectedModel = null;
            shape.Content = null;
            add.IsEnabled = false;
            if (token.IsCancellationRequested || rows.SelectedItem is not LogicCatalogItem item) return;
            using var request = CancellationTokenSource.CreateLinkedTokenSource(token);
            active = request;
            var cancel = request.Token;
            var include = textures.IsChecked == true;
            info.Text = T("Voorbeeld laden…", "Loading preview…");
            try
            {
                await Task.Delay(100, cancel);
                await gate.WaitAsync(cancel);
                try
                {
                    var model = await Task.Run(() =>
                    {
                        var source = CopyGeometry(item, include, nl, cancel);
                        cancel.ThrowIfCancellationRequested();
                        var glb = source.BuildGlb();
                        return (source, glb);
                    }, cancel);
                    cancel.ThrowIfCancellationRequested();
                    CheckNewModel(model.glb);
                    shape.Content = MainWindow.LogicCatalogPreview(model.glb);
                    yaw = .66; pitch = .32;
                    FrameModel();
                    selectedModel = model;
                    add.IsEnabled = true;
                    info.Text = $"{model.source.Parts.Length} " + T("delen", "parts") + $" · {(model.glb.Length+1023)/1024} KiB · " +
                        T("Sleep om te draaien", "Drag to rotate");
                }
                finally { gate.Release(); }
            }
            catch (Exception issue) when (issue is not OutOfMemoryException)
            {
                if (!cancel.IsCancellationRequested) info.Text = issue.Message;
            }
            finally { if (active == request) active = null; }
        }
        void Filter()
        {
            string[] words = search.Text.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            var matches = entries.Where(x => words.All(word => x.Caption.Contains(word, StringComparison.OrdinalIgnoreCase))).ToArray();
            rows.ItemsSource = matches;
            total.Text = $"{matches.Length:N0} / {entries.Length:N0}";
            if (matches.Length > 0) rows.SelectedIndex = 0;
            else info.Text = T("Geen resultaten.", "No results.");
        }
        rows.SelectionChanged += (_, _) => ShowItem();
        textures.Click += (_, _) => ShowItem();
        dialog.Closed += (_, _) => lifetime.Cancel();
        dialog.Loaded += async (_, _) =>
        {
            search.Focus();
            try
            {
                entries = await read(token);
                if (token.IsCancellationRequested) return;
                search.TextChanged += (_, _) => Filter();
                Filter();
                if (entries.Length == 0) info.Text = T("Geen gekoppelde modelbestanden. Controleer je spelgegevens en lokale meshexports in Studio.",
                    "No linked model files. Check your game data and local mesh exports in Studio.");
            }
            catch (Exception issue) when (issue is not OutOfMemoryException)
            {
                if (!token.IsCancellationRequested) total.Text = issue.Message;
            }
        };
        if (dialog.ShowDialog() == true && selectedModel is { } result)
            AddAuthoredModel(result.Source, result.Glb, true, (Reaction)reaction.SelectedIndex);
    }
}
