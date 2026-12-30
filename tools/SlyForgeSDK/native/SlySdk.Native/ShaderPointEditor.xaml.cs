using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class ShaderPointEditor : Window
{
    internal sealed record Point(int Id, int World, int X, int Y, int Z, int Radius, int Red, int Green, int Blue, int Power)
    {
        internal int[] Values => [Id, World, X, Y, Z, Radius, Red, Green, Blue, Power];
        internal static Point Read(int[] v) => new(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]);
        internal Brush Tint => new SolidColorBrush(Color.FromRgb((byte)Red, (byte)Green, (byte)Blue));
    }

    private sealed record Row(string Name, string Detail, Brush Swatch);
    private readonly JsonObject pipeline;
    private readonly double? shaderStrength;
    private readonly int bomBytes;
    private readonly bool dutch;
    private readonly bool dormant;
    private readonly int targetWorld;
    private readonly TextBox?[] cells;
    private readonly string[] labels;
    private readonly Point[] original;
    private readonly List<Point> rows;
    private bool loading, creating, accepted;
    private int selected = -1;
    private Point? candidate;
    private bool pending;
    private bool Changed => !rows.SequenceEqual(original);
    internal bool SmokeProbe { get; init; }
    internal Func<string, bool>? ApplyEdits { get; init; }

    internal ShaderPointEditor(ProjectArchive source, IReadOnlyList<SafeHouseInstallations.World> worlds,
        int? current, bool nl)
    {
        pipeline = GuestShaderPipeline.Parse(source.ReadText(GuestShaders.Pipeline));
        shaderStrength = ShaderStrength.Read(source.ReadText(GuestWorkspace.Manifest))?.Value;
        bomBytes = source.Entries[GuestShaders.Pipeline].AsSpan().StartsWith(Encoding.UTF8.Preamble) ? 3 : 0;
        dormant = pipeline["technique"]!.GetValue<string>() == "raster" ||
            !pipeline["passes"]!.AsArray().Any(item => item!.GetValue<string>() == "lights");
        original = pipeline["points"]?.AsArray().Select(entry => Point.Read(
            entry!.AsArray().Select(n => n!.GetValue<int>()).ToArray())).ToArray() ?? [];
        rows = [..original];
        dutch = nl;
        targetWorld = current is >= 0 and <= 39 ? current.Value : -1;
        InitializeComponent();
        Title = T("Puntlichten", "Point lights") + " · Shader Studio";
        Explanation.Text = T(
            "Controleer je verlichting met F5 in de gekozen wereld. Afstand, zicht en het lichtbudget bepalen welke lampen meedoen.",
            "Check lighting with F5 in the selected world. Distance, visibility and the light budget determine which lights are used.");

        WorldCaption.Text = T("Spelwereld · 0–39", "Game world · 0–39");
        PositionCaption.Text = T("Positie in cm · Z omhoog", "Position in cm · Z up");
        RadiusCaption.Text = T("Straal · 10–1200 cm", "Radius · 10–1200 cm");
        PowerCaption.Text = T("Vermogen · 1–200%", "Power · 1–200%");
        ColourCaption.Text = T("Lichtkleur · sRGB 0–255", "Light colour · sRGB 0–255");
        DeletePoint.Content = T("Verwijderen", "Remove");
        AddPoint.Content = T("Nieuw", "New");
        RevertPoint.Content = T("Terugzetten", "Revert");
        Cancel.Content = T("Annuleren", "Cancel");
        Apply.Content = T("Toepassen", "Apply");
        labels = ["ID", T("Spelwereld", "World"), "X", "Y", "Z", T("Straal", "Radius"),
            T("Rood", "Red"), T("Groen", "Green"), T("Blauw", "Blue"), T("Vermogen", "Power")];
        cells = [Identifier, null, XValue, YValue, ZValue, Radius, Red, Green, Blue, Power];
        AutomationProperties.SetName(PointList, Title);
        for (int i = 0; i < cells.Length; ++i)
            if (cells[i] is { } field)
            {
                AutomationProperties.SetName(field, labels[i]);
                field.TextChanged += (_, _) => { if (!loading) ValidatePoint(); };
            }
        for (int id = 0; id <= 39; ++id)
        {
            string? name = worlds.FirstOrDefault(world => world.Record == id)?.Code;
            string label = name == null ? id.ToString(CultureInfo.InvariantCulture) : $"{id} · {name}";
            World.Items.Add(new ComboBoxItem { Content = label, ToolTip = label });
        }
        World.SelectionChanged += (_, _) => { if (!loading) ValidatePoint(); };
        Reload(rows.Count == 0 ? -1 : 0);
        Loaded += (_, _) =>
        {
            if (selected == -1) AddPoint.Focus();
            else PointList.Focus();
        };
        Closing += (_, args) =>
        {
            if (!accepted && !SmokeProbe && (Changed || pending))
                args.Cancel = MessageBox.Show(this, T("Niet-toegepaste lichtpunten verwerpen?", "Discard unapplied point edits?"),
                    Title, MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes;
        };
    }

    private string T(string nl, string en) => dutch ? nl : en;

    private void Reload(int index)
    {
        loading = true;
        try
        {
            CountLabel.Text = T($"Puntlichten · {rows.Count}/128", $"Point lights · {rows.Count}/128");
            EmptyList.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
            PointList.Visibility = rows.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
            PointList.ItemsSource = rows.Select(p => new Row(T($"#{p.Id} · Wereld {p.World}", $"#{p.Id} · World {p.World}"),
                $"{p.Radius} cm  ·  {p.Power}%", p.Tint)).ToList();
            PointList.SelectedIndex = index;
            if (PointList.SelectedItem != null) PointList.ScrollIntoView(PointList.SelectedItem);
        }
        finally { loading = false; }
        selected = index;
        Fill(false);
    }

    private void ChoosePoint(object sender, SelectionChangedEventArgs e)
    {
        if (loading || PointList.SelectedIndex < 0) return;
        selected = PointList.SelectedIndex;
        Fill(false);
    }

    private void Fill(bool add)
    {
        creating = add;
        loading = true;
        try
        {
            var light = ShaderSurfacePicker.Optics.Default;
            int[]? values = add ? [Enumerable.Range(1, rows.Count + 1).First(id => rows.All(p => p.Id != id)),
                targetWorld, 0, 0, 0, light.Radius, light.Red, light.Green, light.Blue, light.Power]
                : selected < 0 ? null : rows[selected].Values;
            Fields.IsEnabled = values != null;
            DescribeSurfaceAction();
            EditHeading.Text = add ? T("Nieuw puntlicht", "New point light")
                : selected < 0 ? T("Nog geen selectie", "No selection") : T("Puntlicht ", "Point light ") + "#" + rows[selected].Id;
            for (int i = 0; i < cells.Length; ++i)
                if (cells[i] is { } box)
                    box.Text = values == null || add && i is >= 2 and <= 4 ? "" :
                        values[i].ToString(CultureInfo.InvariantCulture);
            World.SelectedIndex = values?[1] ?? -1;
            CommitPoint.Content = add ? T("Toevoegen aan lijst", "Add to list") : T("Lijst bijwerken", "Update list");
        }
        finally { loading = false; }
        ValidatePoint();
    }

    internal static bool Number(string raw, int index, out int value)
    {
        var bounds = GuestShaderPipeline.PointBounds(index);
        return int.TryParse(raw, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out value)
            && value.ToString(CultureInfo.InvariantCulture) == raw && value >= bounds.Min && value <= bounds.Max;
    }

    private Point? ReadFields(out string? error)
    {
        error = null;
        if (!Fields.IsEnabled) return null;
        var values = new int[cells.Length];
        for (int i = 0; i < cells.Length; ++i)
        {
            string text = cells[i]?.Text ?? World.SelectedIndex.ToString(CultureInfo.InvariantCulture);
            if (Number(text, i, out values[i])) continue;
            var bounds = GuestShaderPipeline.PointBounds(i);
            error = i == 1 ? T("Kies de spelwereld waarin dit licht hoort.", "Choose the game world for this light.")
                : T($"{labels[i]} · geheel getal van {bounds.Min} t/m {bounds.Max}.",
                    $"{labels[i]} · enter a whole number from {bounds.Min} to {bounds.Max}.");
            return null;
        }
        var point = Point.Read(values);
        if (rows.Where((_, i) => creating || i != selected).Any(item => item.Id == point.Id))
            error = T("Deze ID is al in gebruik. Kies een andere.", "This ID is in use. Choose another.");
        else if (point.Red + point.Green + point.Blue == 0)
            error = T("Geef minstens één kleurkanaal een waarde boven nul.", "Set at least one colour channel above zero.");
        return error == null ? point : null;
    }

    private void ValidatePoint()
    {
        candidate = ReadFields(out string? error);
        pending = creating || selected >= 0 && rows[selected] != candidate;
        if (rows.Count == 0)
            EmptyList.Text = creating
                ? T("Je maakt je eerste licht. Voeg het toe aan de lijst of kies Toepassen.",
                    "Your first light is a draft. Add it to the list or choose Apply.")
                : T("Kies een positie uit een opname of voer met Nieuw zelf coördinaten in.",
                    "Pick a position from a game capture or choose New to enter coordinates.");
        PointList.IsEnabled = !pending && rows.Count != 0;
        AddPoint.IsEnabled = !pending && rows.Count < 128;
        DeletePoint.IsEnabled = !pending && selected >= 0;
        RevertPoint.IsEnabled = pending;
        CommitPoint.IsEnabled = pending && candidate != null;
        Apply.IsEnabled = candidate != null && pending || Changed && !pending;
        PreviewTint.Background = candidate?.Tint ?? Brushes.Transparent;
        PreviewTint.ToolTip = candidate == null ? null : $"#{candidate.Red:X2}{candidate.Green:X2}{candidate.Blue:X2}";
        Hint.Foreground = (Brush)FindResource(error == null ? "Muted" : "Warning");
        Hint.Text = error ?? (pending
            ? T("Werk de lijst bij of pas alle wijzigingen meteen toe.", "Update the list or apply all edits now.")
            : T("Het licht geldt alleen voor de gekozen wereld.",
                "The light applies only to the selected world."));
        Feedback.Foreground = (Brush)FindResource(dormant ? "Warning" : "Muted");
        Feedback.Text = dormant ? T("Inactief. Kies een techniek met diepte en schakel Lokale lichten in.",
            "Inactive. Choose a technique with depth and enable Local lights.")
            : T("Een recente v2-host is vereist. Ctrl+Z na toepassen herstelt alle wijzigingen.",
                "A recent v2 host is required. After applying, Ctrl+Z restores all edits.");
    }

    private void NewPoint(object sender, RoutedEventArgs e)
    {
        if (!AddPoint.IsEnabled) return;
        Fill(true);
        if (World.SelectedIndex < 0) World.Focus();
        else XValue.Focus();
    }

    private void AcceptRow(object sender, RoutedEventArgs e)
    {
        if (!CommitPoint.IsEnabled || candidate == null) return;
        if (creating)
        {
            if (rows.Count >= 128) return;
            rows.Add(candidate);
            selected = rows.Count - 1;
        }
        else rows[selected] = candidate;
        Reload(selected);
        if (AddPoint.IsEnabled) AddPoint.Focus();
        else PointList.Focus();
    }

    private void DiscardRow(object sender, RoutedEventArgs e)
    {
        Fill(false);
        if (PointList.IsEnabled) PointList.Focus();
        else AddPoint.Focus();
    }

    private void RemovePoint(object sender, RoutedEventArgs e)
    {
        if (!DeletePoint.IsEnabled || selected < 0) return;
        if (!SmokeProbe && MessageBox.Show(this, T($"Puntlicht #{rows[selected].Id} uit de lijst verwijderen?",
            $"Remove point light #{rows[selected].Id} from the list?"), Title, MessageBoxButton.YesNo,
            MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return;
        rows.RemoveAt(selected);
        Reload(Math.Min(selected, rows.Count - 1));
    }

    private void ApplyPoints(object sender, RoutedEventArgs e)
    {
        if (pending)
        {
            if (candidate == null) return;
            AcceptRow(sender, e);
        }
        if (!Changed) return;
        try
        {
            var copy = (JsonObject)pipeline.DeepClone();
            if (rows.Count == 0) copy.Remove("points");
            else
            {
                var values = new JsonArray();
                foreach (var point in rows)
                {
                    var row = new JsonArray();
                    foreach (int value in point.Values) row.Add(value);
                    values.Add(row);
                }
                copy["points"] = values;
            }
            string text = GuestShaderPipeline.Encode(copy);
            if (Encoding.UTF8.GetByteCount(text) + bomBytes > GuestShaders.MaxFileBytes)
                throw new InvalidDataException("pipeline.json · 16 KiB UTF-8");
            if (ApplyEdits?.Invoke(text) != true) return;
            accepted = true;
            DialogResult = true;
        }
        catch (Exception issue) when (issue is InvalidDataException or ArgumentException or InvalidOperationException or IOException)
        {
            Feedback.Foreground = (Brush)FindResource("Warning");
            Feedback.Text = issue.Message;
        }
    }
}
