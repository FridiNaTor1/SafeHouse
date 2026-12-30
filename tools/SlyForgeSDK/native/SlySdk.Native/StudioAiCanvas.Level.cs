using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

internal sealed partial class StudioAiCanvas
{
    private static readonly Brush SpawnInk = Ink(0xFFD76C), NpcInk = Ink(0xFF8186), RouteInk = Ink(0xE6DFFF);

    private Page? LevelPage(ProjectArchive snapshot, string operation)
    {
        if (!snapshot.Entries.TryGetValue(LevelDesign.Entry, out var bytes))
            return operation == "level.environment" ? EnvironmentPage(snapshot) : null;

        var level = LevelDesign.Read(bytes, dutch);
        var profile = LevelAtmosphere.Read(snapshot);
        if (level.Spawn == null && profile == null && level.Base == "empty") return null;
        var weather = LevelAtmosphere.Draft(profile, level.Base == "water");
        var terrain = LevelDesignWindow.TerrainBrush(level, false, profile: profile);
        int land = level.CountLand(), crates = level.Land.Sum(row => row.Count(c => c == 'X'));
        var tiles = land == 1 ? T("1 landvak", "1 tile") : T($"{land} landvakken", $"{land} tiles");
        var info = tiles + " · " + (crates == 1 ? T("1 kist", "1 crate") : T($"{crates} kisten", $"{crates} crates"));
        return new Page(T("Levelkaart", "Level map"), info, () =>
        {
            var map = new Map(terrain, level);
            var legend = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            if (level.Spawn is { } start)
                legend.Children.Add(LegendItem(SpawnInk, T("Start", "Spawn") + $"  {start.X}, {start.Y}", diamond: true));
            int guards = level.Npcs.Count, points = level.Npcs.Sum(n => n.Route.Count);
            legend.Children.Add(LegendItem(NpcInk, guards + (guards == 1 ? " NPC" : T(" NPC’s", " NPCs")), round: true));
            legend.Children.Add(LegendItem(RouteInk, points + (points == 1 ? T(" routepunt", " waypoint") : T(" routepunten", " waypoints"))));
            legend.Children.Add(WaterKey(weather));
            if (profile != null && LevelAtmosphere.Flag(weather, "sky"))
                legend.Children.Add(LegendItem(AtmosphereSample.Sky(weather), T("Lucht", "Sky")));

            var details = new StackPanel();
            foreach (var npc in level.Npcs)
            {
                var row = Label($"#{npc.Id} · {npc.Kind}  ({npc.X}, {npc.Y})", 12, true);
                row.Margin = new(0,8,0,2);
                row.TextWrapping = TextWrapping.Wrap;
                details.Children.Add(row);
                var route = Label(npc.Route.Count == 0 ? T("Stilstaand", "Stationary") :
                    string.Join(" → ", npc.Route.Select(p => $"{p.X},{p.Y}")));
                route.TextWrapping = TextWrapping.Wrap;
                details.Children.Add(route);
            }
            var list = Scroll(details);
            list.Visibility = Visibility.Collapsed;
            var sidebar = new Grid { Width = 104, Margin = new(8,0,0,0) };
            sidebar.RowDefinitions.Add(new RowDefinition());
            sidebar.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var key = new Viewbox { Child = legend, StretchDirection = StretchDirection.DownOnly,
                HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Center };
            sidebar.Children.Add(key);
            SetRow(list, 1);
            sidebar.Children.Add(list);
            var panel = new DockPanel();
            DockPanel.SetDock(sidebar, Dock.Right);
            panel.Children.Add(sidebar);
            panel.Children.Add(map);
            panel.SizeChanged += (_, _) =>
            {
                bool full = panel.ActualWidth >= 570 && panel.ActualHeight >= 320 && guards > 0;
                sidebar.Width = full ? 184 : 104;
                if (full == (list.Visibility == Visibility.Visible)) return;
                sidebar.RowDefinitions[0].Height = full ? GridLength.Auto : new GridLength(1, GridUnitType.Star);
                sidebar.RowDefinitions[1].Height = full ? new GridLength(1, GridUnitType.Star) : GridLength.Auto;
                list.Visibility = full ? Visibility.Visible : Visibility.Collapsed;
            };
            AutomationProperties.SetName(map, info + " · " + string.Join(" · ", details.Children.OfType<TextBlock>().Select(t => t.Text)));
            return panel;
        });
    }

    private FrameworkElement WaterKey(JsonObject p)
    {
        if (!LevelAtmosphere.Flag(p, "water")) return LegendItem(Ink(0x30405C), T("Water uit", "Water off"));
        var tint = LevelAtmosphere.Tint(p, "waterColor", Color.FromRgb(5,89,122));
        string height = p["waterAreas"] is JsonArray { Count: > 0 } areas
            ? T($"{areas.Count/5} vlakken", $"{areas.Count/5} planes")
            : $"{p["waterCenter"]?[2]?.GetValue<double>() ?? 0:0.##} cm";
        var key = LegendItem(new SolidColorBrush(tint), "Water  " + height);
        key.ToolTip = T("Waterkleur", "Water colour") + $"  #{tint.R:X2}{tint.G:X2}{tint.B:X2}  ·  {height}";
        return key;
    }

    private static FrameworkElement LegendItem(Brush fill, string description, bool round = false, bool diamond = false)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new(2,4,0,4) };
        row.Children.Add(new Border
        {
            Background = fill, Width = 9, Height = 9, BorderBrush = Ink(0xC0CDE2), BorderThickness = new(.75),
            RenderTransformOrigin = new(.5,.5), RenderTransform = new RotateTransform(diamond ? 45 : 0),
            CornerRadius = new(round ? 5 : 1), Margin = new(0,0,8,0)
        });
        row.Children.Add(Label(description));
        return row;
    }

    // An operation key alone cannot disambiguate multiple campaign worlds.
    private Page? EnvironmentPage(ProjectArchive snapshot)
    {
        const string prefix = "editor/native-atmosphere/";
        var files = snapshot.Entries.Where(k => k.Key.StartsWith(prefix, StringComparison.Ordinal)).Take(2).ToArray();
        if (files.Length != 1 || files[0].Value.Length > GuestAtmosphere.AtmosphereLimit) return null;
        var segments = files[0].Key[prefix.Length..].Split('/');
        if (segments.Length != 2 || segments[0] is not ("Europe" or "USA")) return null;
        if (JsonNode.Parse(files[0].Value) is not JsonObject p) return null;
        if (p["world"]?.GetValue<int>() is not int world || world is < 2 or >= 40 || segments[1] != $"{world}.json") return null;
        GuestAtmosphere.Check(files[0].Value, world, segments[1]);
        var region = segments[0] == "Europe" ? "PAL" : "USA";
        return new Page(T("Omgeving", "Environment"), $"{region} · Level {world}", () =>
        {
            var rows = new System.Windows.Controls.Primitives.UniformGrid { Columns = 1 };
            void Band(Brush brush, string title)
            {
                var row = new DockPanel { Margin = new(0,2,0,2) };
                var label = Label(title);
                label.Width = 108;
                row.Children.Add(label);
                row.Children.Add(new Border { Background = brush, CornerRadius = new(3) });
                rows.Children.Add(row);
            }
            if (LevelAtmosphere.Flag(p, "sky")) Band(AtmosphereSample.Sky(p), T("Lucht", "Sky"));
            if (LevelAtmosphere.Flag(p, "water")) Band(AtmosphereSample.Sea(p), "Water");
            if (LevelAtmosphere.Flag(p, "fog")) Band(new SolidColorBrush(LevelAtmosphere.Tint(p,
                "fogColor", Color.FromRgb(115,143,173))), T("Mist", "Fog"));
            rows.Children.Add(WaterKey(p));
            return rows;
        });
    }

    // Match the level editor's cell centres and downward Y. Fit all painted
    // tiles, including edge spawns, without stretching or closing patrols.
    private sealed class Map(Brush terrain, LevelDesign level) : FrameworkElement
    {
        protected override void OnRender(DrawingContext dc)
        {
            const int size = LevelDesign.Size;
            if (ActualWidth <= 12 || ActualHeight <= 12) return;
            Rect bounds = Rect.Empty;
            for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
                if (level.Land[y][x] != '.') bounds.Union(new Rect(x, y, 1, 1));
            if (bounds.IsEmpty) bounds = new Rect(0, 0, size, size);
            double scale = Math.Min((ActualWidth - 12) / Math.Max(10, Math.Min(size, bounds.Width + 4)),
                (ActualHeight - 12) / Math.Max(10, Math.Min(size, bounds.Height + 4)));
            double width = Math.Min(size * scale, ActualWidth - 12), height = Math.Min(size * scale, ActualHeight - 12);
            var view = new Rect((ActualWidth-width)/2, (ActualHeight-height)/2, width, height);
            double left = view.Left - Math.Clamp((bounds.X + bounds.Width/2)*scale - width/2, 0, size*scale-width);
            double top = view.Top - Math.Clamp((bounds.Y + bounds.Height/2)*scale - height/2, 0, size*scale-height);
            Point At(int x,int y) => new(left+(x+.5)*scale, top+(y+.5)*scale);
            dc.PushClip(new RectangleGeometry(view, 4, 4));
            dc.DrawRectangle(terrain, null, new Rect(left, top, size*scale, size*scale));
            dc.Pop();
            var outline = new Pen(Ink(0x191028), 1.15);
            var outer = new Pen(outline.Brush, 3.2);
            var inner = new Pen(RouteInk, 1.45);
            double radius = Math.Clamp(scale*.43, 2.4, 5);
            foreach (var npc in level.Npcs)
            {
                var from = At(npc.X, npc.Y);
                foreach (var p in npc.Route)
                {
                    var to = At(p.X, p.Y);
                    dc.DrawLine(outer, from, to);
                    dc.DrawLine(inner, from, to);
                    from = to;
                }
            }
            foreach (var npc in level.Npcs)
            foreach (var p in npc.Route)
            {
                var c = At(p.X,p.Y);
                dc.DrawRectangle(RouteInk, outline, new Rect(c.X-radius*.63, c.Y-radius*.63, radius*1.26, radius*1.26));
            }
            foreach (var npc in level.Npcs)
                dc.DrawEllipse(NpcInk, outline, At(npc.X, npc.Y), radius, radius);
            if (level.Spawn is { } start)
            {
                var c = At(start.X, start.Y);
                dc.PushTransform(new RotateTransform(45, c.X, c.Y));
                dc.DrawRectangle(SpawnInk, outline, new Rect(c.X-radius, c.Y-radius, radius*2, radius*2));
                dc.Pop();
            }
        }
    }
}
