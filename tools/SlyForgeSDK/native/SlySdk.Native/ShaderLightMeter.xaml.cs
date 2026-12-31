using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class ShaderLightMeter : UserControl
{
    private bool dutch, expected, invalid, running, recorded;
    private ShaderLightSnapshot? sample;
    private string? lampId;
    private static readonly Brush[] Scale = [Tone(31, 44, 64), Tone(49, 91, 135), Tone(63, 165, 190),
        Tone(125, 219, 180), Tone(247, 215, 121), Tone(248, 145, 75), Tone(253, 85, 95)];

    private static Brush Tone(byte r, byte g, byte b)
    {
        var brush = new SolidColorBrush(Color.FromRgb(r, g, b));
        brush.Freeze();
        return brush;
    }

    private static Brush Paint(int count) => Scale[count switch { 0 => 0, <= 2 => 1, <= 8 => 2,
        <= 16 => 3, <= 32 => 4, <= 64 => 5, _ => 6 }];
    private string T(string nl, string en) => dutch ? nl : en;

    public ShaderLightMeter()
    {
        InitializeComponent();
        Section.Expanded += (_, _) => RenderMeasurement();
        Section.SizeChanged += (_, e) =>
        {
            if (e.WidthChanged) Heading.MaxWidth = Math.Max(20, e.NewSize.Width - 38);
        };
        Section.IsVisibleChanged += (_, _) => { if (Section.IsVisible) RenderMeasurement(); };
    }

    internal void ConfigureLanguage(bool nl, bool hasPipeline)
    {
        expected = hasPipeline;
        dutch = nl;
        RenderMeasurement();
    }

    internal void Begin(bool live)
    {
        sample = null;
        invalid = false;
        running = live;
        recorded = false;
        lampId = null;
        RenderMeasurement();
    }

    internal void End()
    {
        running = false;
        RenderMeasurement();
    }

    internal void Receive(ShaderLightSnapshot? snapshot, bool replay = false)
    {
        recorded = replay;
        invalid = snapshot == null;
        sample = snapshot;
        RenderMeasurement();
    }

    private void RenderMeasurement()
    {
        Visibility = expected || sample != null || invalid ? Visibility.Visible : Visibility.Collapsed;
        Heading.Text = T("Lichten in de game", "Game lights") +
            (sample is { } data ? $" · {data.Submitted}/{data.Capacity}" : "");
        if (!Section.IsExpanded || !Section.IsVisible) return;
        Measurements.Visibility = sample == null ? Visibility.Collapsed : Visibility.Visible;
        if (sample is not { } s)
        {
            Report.Text = invalid ? T("Ongeldige meting. Wacht op een nieuw beeld.", "Invalid measurement. Waiting for a fresh frame.")
                : T("Geen meting van de renderer. Een foto bevat geen spellichten.", "No renderer measurement. A photograph has no game light records.");
            return;
        }
        Report.Text = (recorded ? T("Eerdere hostmeting.", "Recorded host measurement.") :
            running ? T("Laatste spelbeeld.", "Latest game sample.") : T("Laatste F5-test.", "Last F5 test.")) + " " +
            T("De aantallen meten ingediende lichten. De bijdrage per pixel kan verschillen.",
              "Counts show submitted lights. Their contribution varies per pixel.");
        Requested.Text = T($"Gevraagd {s.Requested} · actief maximum {s.Capacity}",
            $"Requested {s.Requested} · active cap {s.Capacity}");
        Counters.Text = T($"Verzameld {s.Collected} · geldig {s.Eligible}\nWeggefilterd {s.Culled}\nIngediend {s.Submitted} · overloop {s.Overflow}",
            $"Collected {s.Collected} · eligible {s.Eligible}\nCulled {s.Culled}\nSubmitted {s.Submitted} · overflow {s.Overflow}");
        Counters.Text += T($"\nOngeldig {s.Invalid} · pixelbijdrage ", $"\nInvalid {s.Invalid} · contributing lights ") +
            (s.Shaded?.ToString() ?? T("onbekend", "unknown"));
        Fallback.Text = s.Fallback switch
        {
            "quality" => T("Lichtlimiet verlaagd door de kwaliteit.", "Quality setting limits the light count."),
            "off" => T("Lokale lichten uit.", "Local lights off."),
            _ => T("Lichtlimiet · ", "Light budget · ") + s.Fallback
        };
        Fallback.Visibility = s.Fallback.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        ShadowCount.Text = s.Shadowed is { } reported
            ? T($"Gemelde lampschaduwen · {reported}", $"Reported lamp shadows · {reported}")
            : T("Lampschaduwen · onbekend", "Lamp shadows · unknown");
        ShadowPlan.Text = s.Shadows is { } plan
            ? $"{plan.Selection(dutch)}\n{plan.Route(dutch)} {plan.Fallback(dutch)}\n" +
              T("Geen pixelmeting voor schaduwen.", "No per-pixel shadow measurement.")
            : T($"Contactkandidaten · {s.Contact}", $"Contact candidates · {s.Contact}");
        TileCaption.Text = T("Per tegel · maximum ", "Per tile · maximum ") + s.MaxTile;
        while (Tiles.Children.Count < s.Tiles.Length)
            Tiles.Children.Add(new Border { Margin = new Thickness(.6), CornerRadius = new CornerRadius(.8) });
        for (int i = 0; i < s.Tiles.Length; i++)
        {
            int x = i % ShaderLightSnapshot.Columns;
            int y = i / ShaderLightSnapshot.Columns;
            int index = (ShaderLightSnapshot.Rows - y - 1) * ShaderLightSnapshot.Columns + x;
            var tile = (Border)Tiles.Children[index];
            tile.Background = Paint(s.Tiles[i]);
            tile.ToolTip = T($"Tegel ({x}, {y}) · {s.Tiles[i]}", $"Tile ({x}, {y}) · {s.Tiles[i]}");
        }
        TileDetails.Text = T("16 × 9 · donker 0 · groen 9–16 · rood 65+", "16 × 9 · dark 0 · green 9–16 · red 65+");
        LampCaption.Text = T("Geselecteerde lichtbron", "Selected light");
        var ids = s.Lamps.Select(l => l.Id).ToArray();
        if (!ids.SequenceEqual(Lamp.Items.Cast<string>()))
        {
            var selected = lampId;
            Lamp.ItemsSource = ids;
            Lamp.SelectedItem = ids.FirstOrDefault(id => id == selected) ?? ids.FirstOrDefault();
        }
        Lamp.Visibility = LampCaption.Visibility = ids.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        ShowLamp();
    }

    private void ChooseLight(object sender, SelectionChangedEventArgs e)
    {
        lampId = Lamp.SelectedItem as string;
        ShowLamp();
    }

    private void ShowLamp()
    {
        // WPF can reuse the same ItemsSource and SelectedIndex when a new
        // run reports the same ids. No SelectionChanged event fires then.
        // Resolve against this run's record, retaining the id for reordering.
        var index = Lamp.SelectedIndex;
        var lamp = sample is { } current && (uint)index < (uint)current.Lamps.Length
            && Lamp.SelectedItem is string id && current.Lamps[index].Id == id ? current.Lamps[index] : null;
        if (lamp != null) lampId = lamp.Id;
        LampDetails.Text = lamp == null ? T("Geen lampgegevens.", "No lamp records.") :
            T("Straal ", "Radius ") + $"{lamp.Radius:0.##} cm\nXYZ · {lamp.X:0.#} · {lamp.Y:0.#} · {lamp.Z:0.#} cm";
        if (lamp != null && sample?.Shadows is { } plan)
        {
            int rank = Array.IndexOf(plan.Slots, Lamp.SelectedIndex);
            LampDetails.Text += "\n" + (rank < 0
                ? T("Buiten de schaduwselectie.", "Outside shadow selection.")
                : T($"Schaduwkandidaat · rang {rank+1}", $"Shadow candidate · rank {rank+1}"));
        }
    }
}
