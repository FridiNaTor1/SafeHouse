using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

internal partial class CampaignStudioWindow
{
    enum BrushTool { Start, Goal, Exit, Raise, Lower }
    BrushTool tool = BrushTool.Goal;
    readonly Button[,] actions = new Button[3,4];
    readonly Button[] tiles = new Button[36], tools = new Button[5], colors = new Button[CampaignDocument.Colors.Length];
    static Brush Shade(uint rgb) => new SolidColorBrush(Color.FromRgb((byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb));

    Button ActionButton(Panel panel, string label, string hint, Action click)
    {
        var b = new Button { Style = (Style)FindResource("Compact"), Content = label, ToolTip = hint };
        AutomationProperties.SetName(b, hint);
        ToolTipService.SetShowOnDisabled(b, true);
        b.Click += (_, _) => click();
        panel.Children.Add(b);
        return b;
    }

    void PrepareActions()
    {
        var parents = new[] { ChapterActions, MissionActions, GoalActions };
        string[] labels = [T("hoofdstuk", "chapter"), T("missie", "mission"), T("doel", "objective")];
        for (int i = 0; i < parents.Length; ++i)
        {
            int k = i;
            actions[i, 0] = ActionButton(parents[i], T("+ Nieuw", "+ Add"),
                T(labels[i] + " toevoegen", "Add " + labels[i]), () => Add(k));
            actions[i, 1] = ActionButton(parents[i], "↑", T("Naar boven", "Move up"), () => Move(k, -1));
            actions[i, 2] = ActionButton(parents[i], "↓", T("Naar beneden", "Move down"), () => Move(k, 1));
            actions[i, 3] = ActionButton(parents[i], T("Wis", "Delete"), T("Verwijder selectie", "Remove selection"), () => Remove(k));
        }
    }

    int Count(int k) => k switch { 0 => Document.Chapters.Count, 1 => Chapter?.Missions.Count ?? 0, _ => Mission?.Goals.Count ?? 0 };
    int Index(int k) => k == 0 ? c : k == 1 ? m : g;
    void Choose(int k, int next)
    {
        if (k == 0) { c = next; m = g = 0; }
        else if (k == 1) { m = next; g = 0; }
        else g = next;
    }

    void UpdateActions()
    {
        int[] limits = [CampaignDocument.MaxChapters, CampaignDocument.MaxMissions, CampaignDocument.MaxGoals];
        for (int k = 0; k < 3; ++k)
        {
            actions[k, 0].IsEnabled = Count(k) < limits[k] && (k == 0 || (k == 1 ? Chapter != null : Mission != null));
            actions[k, 1].IsEnabled = Index(k) > 0;
            actions[k, 2].IsEnabled = Index(k) + 1 < Count(k);
            actions[k, 3].IsEnabled = Count(k) > 0;
        }
    }

    int FreeTile()
    {
        var occupied = Chapter!.Missions.SelectMany(x => x.Goals).Select(x => x.Cell)
            .Append(Chapter.Start).Append(Chapter.Exit).ToHashSet();
        // Prefer an unused inner cell, then the rim. A tile may be revisited
        // later in another mission, but never by two consecutive objectives.
        var candidates = Enumerable.Range(0, 36).OrderBy(n => n % 6 is 0 or 5 || n / 6 is 0 or 5).ToArray();
        int excluded = Mission?.Goals.LastOrDefault()?.Cell ?? -1;
        return candidates.FirstOrDefault(n => !occupied.Contains(n), candidates.First(n => n != Chapter.Start && n != Chapter.Exit && n != excluded));
    }

    void Add(int k) => Change(() =>
    {
        int index = Count(k);
        if (k == 0) Document.Chapters.Add(CampaignDocument.AddLevel(nl, index));
        else if (k == 1)
        {
            var next = CampaignDocument.AddMission(nl, index);
            next.Goals[0].Cell = FreeTile();
            Chapter!.Missions.Add(next);
        }
        else Mission!.Goals.Add(new() { Label = T("Bereik het baken", "Reach the beacon"), Cell = FreeTile(), Seconds = 0 });
        Choose(k, index);
        tool = BrushTool.Goal;
    });

    void Move(int k, int direction) => Change(() =>
    {
        int a = Index(k), b = a + direction;
        if (b < 0 || b >= Count(k)) return;
        if (k == 0) { Swap(Document.Chapters); c = b; }
        else if (k == 1) { Swap(Chapter!.Missions); m = b; }
        else { Swap(Mission!.Goals); g = b; }
        void Swap<T>(List<T> list) => (list[a], list[b]) = (list[b], list[a]);
    });

    void Remove(int k) => Change(() =>
    {
        int index = Index(k);
        if (k == 0) Document.Chapters.RemoveAt(index);
        else if (k == 1) Chapter!.Missions.RemoveAt(index);
        else Mission!.Goals.RemoveAt(index);
        Choose(k, Math.Max(0, Math.Min(index, Count(k)-1)));
    });

    void PrepareMap()
    {
        string[] captions = ["Start", T("Doel", "Objective"), T("Uitgang", "Exit"), "+12 cm", "−12 cm"];
        string[] hints = [T("Spelerstart plaatsen", "Place player start"), T("Gekozen doel verplaatsen", "Move selected objective"),
            T("Uitgang plaatsen", "Place exit"), T("Verhoog een vak", "Raise a tile"), T("Verlaag een vak", "Lower a tile")];
        for (int i = 0; i < tools.Length; ++i)
        {
            int k = i;
            tools[i] = ActionButton(MapTools, captions[i], hints[i], () => { tool = (BrushTool)k; DrawMap(); });
        }
        for (int display = 0; display < 36; ++display)
        {
            int cell = (5 - display/6)*6 + display%6;
            var button = new Button { Padding = new Thickness(0), Margin = new Thickness(1.5),
                VerticalContentAlignment = VerticalAlignment.Center, HorizontalContentAlignment = HorizontalAlignment.Center };
            button.Click += (_, _) => Paint(cell);
            Map.Children.Add(button);
            tiles[cell] = button;
        }
        string[] shades = ["Jade", T("Lila", "Lilac"), T("Koper", "Copper"), T("Mos", "Moss"), T("Leisteen", "Slate")];
        for (int i = 0; i < colors.Length; ++i)
        {
            int k = i;
            var b = colors[i] = ActionButton(ColorTools, "", shades[i], () => Change(() => Chapter!.Color = k));
            b.Width = 44;
            b.Background = Shade(CampaignDocument.Colors[i]);
        }
    }

    void Paint(int cell)
    {
        if (Chapter is not { } level) return;
        Change(() =>
        {
            switch (tool)
            {
                case BrushTool.Start: level.Start = cell; break;
                case BrushTool.Exit: level.Exit = cell; break;
                case BrushTool.Goal: if (Goal != null) Goal.Cell = cell; break;
                case BrushTool.Raise: level.Height[cell] = Math.Min(3, level.Height[cell]+1); break;
                case BrushTool.Lower: level.Height[cell] = Math.Max(0, level.Height[cell]-1); break;
            }
        });
    }

    void DrawMap()
    {
        if (Chapter is not { } level) return;
        if (tool == BrushTool.Goal && Goal == null) tool = BrushTool.Start;
        tools[1].IsEnabled = Goal != null;
        for (int i = 0; i < tools.Length; ++i)
            tools[i].Background = (Brush)FindResource(i == (int)tool ? "Selected" : "Raised");
        for (int i = 0; i < colors.Length; ++i)
        {
            colors[i].BorderBrush = (Brush)FindResource(i == level.Color ? "Text" : "Line");
            colors[i].BorderThickness = new Thickness(i == level.Color ? 2 : 1);
            colors[i].Content = i == level.Color ? "✓" : "";
        }
        var mark = (string)tools[(int)tool].Content;
        MapHint.Text = T($"Kies een vak voor {mark}. Elk vak is 5 × 5 m.", $"Click a tile for {mark}. Each tile is 5 × 5 m.");
        PortalHint.Text = CampaignDocument.Tile(level.Exit) + "   →   " +
            (c+1 < Document.Chapters.Count ? Document.Chapters[c+1].Name + "  ·  " + CampaignDocument.Tile(Document.Chapters[c+1].Start)
                : T("Einde en terugkeer", "Ending and return"));
        for (int i = 0; i < 36; ++i)
        {
            Button tile = tiles[i];
            string id = CampaignDocument.Tile(i);
            int h = level.Height[i]*12;
            bool start = i == level.Start, exit = i == level.Exit;
            int local = Mission?.Goals.FindIndex(x => x.Cell == i) ?? -1;
            var targets = level.Missions.SelectMany(job => job.Goals).Where(x => x.Cell == i).Select(x => x.Label).ToArray();
            string symbol = start ? "S" : exit ? "→" : local >= 0 ? (local+1).ToString() : targets.Length > 0 ? "•" : "";
            string location = start ? "Start" : exit ? T("Uitgang", "Exit") : string.Join(" / ", targets);
            uint tone = CampaignDocument.Colors[level.Color];
            if (((i+i/6)&1) == 0) tone = (tone & 0xfefefeu) >> 1;
            tile.Background = Shade(start ? 0x52abea : exit ? 0x39e9a1 : local >= 0 ? 0xfbb840 : targets.Length > 0 ? 0xcc9855 : tone);
            tile.BorderBrush = (Brush)FindResource(Goal?.Cell == i ? "Text" : "Input");
            tile.BorderThickness = new Thickness(Goal?.Cell == i ? 3 : 1);
            tile.Content = new TextBlock { Text = $"{id} {symbol}\n{h} cm", TextAlignment = TextAlignment.Center,
                FontSize = 12, FontWeight = FontWeights.SemiBold,
                Foreground = (Brush)FindResource(symbol.Length != 0 ? "Input" : "Text") };
            string detail = $"{id} · {h} cm" + (location.Length > 0 ? " · " + location : "");
            tile.ToolTip = detail;
            AutomationProperties.SetName(tile, detail);
        }
    }
}
