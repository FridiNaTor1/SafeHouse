using Microsoft.Win32;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Threading;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using AO = SlySdk.Native.AnimationOther;
using InputKey = System.Windows.Input.Key;
using Path = System.IO.Path;

namespace SlySdk.Native;

internal static partial class AnimationOther
{
    internal static Task Browse(Window owner, Game game, bool english)
    {
        new AnimationOtherWindow(game, english) { Owner = owner }.ShowDialog();
        return Task.CompletedTask;
    }
}

public partial class AnimationOtherWindow : Window
{
    private readonly Game game;
    private readonly bool english;
    private readonly CancellationTokenSource stop = new();
    private readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromMilliseconds(33) };
    private readonly Stopwatch clock = new();
    private readonly Stack<Edit> undo = new(), redo = new();
    private readonly int[] kinds = [130, 132, 9, 138, 5, 10, 11, 12, 13];
    private readonly Dictionary<AO.Field, float> saved = [];
    private sealed record Delta(AO.Field Field, float Before, float After);
    private sealed record Edit(AO.Entry Source, int Track, int Key, Delta[] Changes);
    private AO.Index? index;
    private AO.Entry? SourceEntry => Records.SelectedItem as AO.Entry;
    private AO.Lane? CurrentLane => Track.SelectedItem as AO.Lane;
    private AO.Field? Current => CurrentLane?.Values.ElementAtOrDefault((int)Key.Value);
    private bool suspended, saving, pending;
    private double origin;

    private string T(string nl, string en) => english ? en : nl;
    private Brush Ink(string name) => (Brush)FindResource(name);

    internal AnimationOtherWindow(Game game, bool english)
    {
        this.game = game;
        this.english = english;
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        MinWidth = Math.Min(Width, 705);
        MinHeight = Math.Min(Height, 540);
        // Keep list virtualization and word wrapping bounded even when the
        // work area is smaller than the minimum useful two-column layout.
        Viewport.SizeChanged += (_, _) =>
        {
            Layout.Width = Math.Max(Layout.MinWidth, Viewport.ActualWidth - (Viewport.ActualHeight < 510 ? 52 : 34));
            Layout.Height = Math.Max(Layout.MinHeight, Viewport.ActualHeight - (Viewport.ActualWidth < 692 ? 52 : 34));
        };

        Title = Heading.Text = T("Levelanimaties en beweging", "Level animation and motion");
        Edition.Text = game.Region;
        Intro.Text = T("Bewaar alle wijzigingen als een apart project of als mod voor deze editie. Je installatie en het geopende project blijven intact.",
            "Save your edits as a separate project or a mod for this edition. The game and open project stay unchanged.");
        FindLabel.Text = T("Zoek op level, groep of objectnummer", "Find a level, group or object number");
        Search.ToolTip = FindLabel.Text;
        Clear.Content = T("Wis filters", "Clear filters");
        EditedOnly.Content = T("Alleen wijzigingen", "Edited only");
        World.ToolTip = T("Level", "Level");
        Type.ToolTip = T("Soort bron", "Source type");
        Technical.Header = T("Bronbestand", "Source file");
        Apply.Content = T("Toepassen", "Apply");
        CancelInput.ToolTip = T("Invoer annuleren (Esc)", "Cancel entry (Esc)");
        Previous.ToolTip = T("Vorige waarde", "Previous value");
        Next.ToolTip = T("Volgende waarde", "Next value");
        Undo.Content = T("Ongedaan maken", "Undo");
        Redo.Content = T("Opnieuw", "Redo");
        ResetKey.Content = T("Herstel waarde", "Reset value");
        ResetEntry.Content = T("Herstel bron", "Reset source");
        SaveCopy.Content = T("Nieuw project opslaan…", "Save new project…");
        Open.Content = T("Bewegingsproject openen…", "Open motion project…");
        Export.Content = T("Mod exporteren…", "Export mod…");
        Exit.Content = T("Sluiten", "Close");
        Play.Content = T("Speel spoor", "Play track");
        World.Items.Add(T("Alle levels", "All levels"));
        foreach (var world in game.Worlds) World.Items.Add(world.Code);
        Type.Items.Add(T("Alle soorten", "All types"));
        foreach (int kind in kinds) Type.Items.Add(AO.TypeName(kind, english));
        World.SelectedIndex = Type.SelectedIndex = 0;
        Library.IsEnabled = SaveCopy.IsEnabled = Export.IsEnabled = Open.IsEnabled = false;
        Technical.Visibility = Visibility.Collapsed;

        Loaded += LoadIndex;
        Closing += OnClosing;
        Closed += (_, _) => { stop.Cancel(); timer.Stop(); };
        Search.TextChanged += (_, _) => Filter();
        World.SelectionChanged += (_, _) => { World.ToolTip = World.SelectedItem; Filter(); };
        Type.SelectionChanged += (_, _) => { Type.ToolTip = Type.SelectedItem; Filter(); };
        EditedOnly.Click += (_, _) => Filter();
        Clear.Click += (_, _) => Reveal(null);
        Records.SelectionChanged += (_, _) => { if (!suspended) ShowRecord(); };
        Track.SelectionChanged += (_, _) => { if (!suspended) ShowLane(); };
        Previous.Click += (_, _) => { StopPlay(); Key.Value--; };
        Next.Click += (_, _) => { StopPlay(); Key.Value++; };
        Key.PreviewMouseDown += (_, _) => StopPlay();
        Key.PreviewKeyDown += (_, _) => StopPlay();
        Key.ValueChanged += (_, _) => { if (!suspended) ShowValue(); };
        Plot.SizeChanged += (_, _) => Draw();
        Plot.MouseLeftButtonDown += (_, e) =>
        {
            if (pending || CurrentLane == null) return;
            StopPlay();
            double at = Math.Clamp((e.GetPosition(Plot).X - 6) / Math.Max(1, Plot.ActualWidth - 12), 0, 1);
            Key.Value = Enumerable.Range(0, CurrentLane.Values.Count).MinBy(i => Math.Abs(X(i) - at));
        };
        ValueBox.TextChanged += (_, _) =>
        {
            if (suspended || Current == null) return;
            StopPlay();
            SetPending(ValueBox.Text != Format(Current.Value));
        };
        ValueBox.PreviewKeyDown += (_, e) =>
        {
            if (e.Key == InputKey.Enter) { ApplyInput(); e.Handled = true; }
            if (e.Key == InputKey.Escape) { ShowValue(); e.Handled = true; }
        };
        Apply.Click += (_, _) => ApplyInput();
        CancelInput.Click += (_, _) => ShowValue();
        Undo.Click += (_, _) => Restore(undo, redo, false);
        Redo.Click += (_, _) => Restore(redo, undo, true);
        ResetKey.Click += (_, _) => { if (Current is { } f) Commit([new(f, f.Value, f.Original)]); };
        ResetEntry.Click += (_, _) =>
        {
            if (SourceEntry is { } entry)
                Commit(entry.Fields.Where(f => f.Changed).Select(f => new Delta(f, f.Value, f.Original)).ToArray());
        };
        Open.Click += async (_, _) => await LoadProject();
        SaveCopy.Click += async (_, _) => await Save(false);
        Export.Click += async (_, _) => await Save(true);
        Exit.Click += (_, _) => Close();
        Problems.Click += (_, _) => MessageBox.Show(this, string.Join("\n", index!.Issues.Take(10)), Title,
            MessageBoxButton.OK, MessageBoxImage.Warning);
        Play.Click += (_, _) => TogglePlay();
        timer.Tick += (_, _) => Tick();
    }

    private async void LoadIndex(object sender, RoutedEventArgs args)
    {
        Loaded -= LoadIndex;
        var token = stop.Token;
        void ProgressText(int n) => Status.Text = T($"Levels lezen…  {n} / {game.Worlds.Count}", $"Reading levels…  {n} / {game.Worlds.Count}");
        ProgressText(0);
        var progress = new Progress<int>(n => { if (index == null && !token.IsCancellationRequested) ProgressText(n); });
        try
        {
            var result = await Task.Run(() => AO.Scan(game, english, token, progress), token);
            if (token.IsCancellationRequested) return;
            index = result;
            if (index.Issues.Count != 0)
            {
                Problems.Visibility = Visibility.Visible;
                Problems.Content = T($"Overgeslagen ({index.Issues.Count})", $"Skipped ({index.Issues.Count})");
            }
            Library.IsEnabled = Open.IsEnabled = index.Entries.Count > 0;
            Filter();
            Summary();
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) { Failed(issue); }
    }

    private void Filter(AO.Entry? target = null)
    {
        if (suspended || index == null) return;
        StopPlay();
        var query = Search.Text.Trim();
        var world = World.SelectedIndex > 0 ? game.Worlds[World.SelectedIndex - 1].Record : -1;
        var kind = Type.SelectedIndex > 0 ? kinds[Type.SelectedIndex - 1] : -1;
        var shown = index.Entries.Where(e => (world < 0 || e.Part.World.Record == world)
            && (kind < 0 || e.Cid == kind) && (EditedOnly.IsChecked != true || e.Changed)
            && (query.Length == 0 || (e.Title + " " + e.Detail + " " + e.Location)
                .Contains(query, StringComparison.OrdinalIgnoreCase)))
            .OrderBy(e => Array.IndexOf(kinds, e.Cid)).ThenBy(e => e.Part.World.Record).ThenBy(e => e.Group)
            .ThenBy(e => e.Oid).ToArray();
        target ??= SourceEntry;
        suspended = true;
        Records.ItemsSource = shown;
        Records.SelectedItem = target != null && shown.Contains(target) ? target : shown.FirstOrDefault();
        suspended = false;
        Count.Text = T($"{shown.Length:N0} van {index.Entries.Count:N0} bronnen   ·   {index.WorldsRead} levels",
            $"{shown.Length:N0} of {index.Entries.Count:N0} sources   ·   {index.WorldsRead} levels");
        if (SourceEntry is { } selected) Records.ScrollIntoView(selected);
        ShowRecord();
    }

    private void Reveal(AO.Entry? entry)
    {
        suspended = true;
        Search.Text = "";
        World.SelectedIndex = Type.SelectedIndex = 0;
        EditedOnly.IsChecked = false;
        suspended = false;
        Filter(entry);
    }

    private void ShowRecord()
    {
        StopPlay();
        var e = SourceEntry;
        Related.Children.Clear();
        Technical.Visibility = e == null ? Visibility.Collapsed : Visibility.Visible;
        if (e == null)
        {
            NameLine.Text = T("Geen passende bronnen", "No matching sources");
            KindLine.Text = "";
            Explanation.Text = T("Wis de filters of kies een ander level.", "Clear the filters or choose another level.");
            EditPane.Visibility = Visibility.Collapsed;
            return;
        }
        NameLine.Text = e.Title;
        KindLine.Text = e.Detail;
        Source.Text = e.Location + $"\nCID 0x{e.Cid:X2}   ·   {e.Part.WorldHash}";
        Explanation.Text = e.Cid switch
        {
            130 => T($"{e.Frames / 60d:F2} s bij 60 fps · {e.Events} gebeurtenissen. Je ziet bronwaarden per spoor. De verbindingslijn is een leeshulp.",
                      $"{e.Frames / 60d:F2} s at 60 fps · {e.Events} events. Each track shows its keys. Connecting lines are a guide."),
            132 => T($"{e.Nodes} toestanden en {e.Edges} overgangen. Open de gekoppelde animatie om de beweging te bewerken. De logica blijft behouden.",
                      $"{e.Nodes} states and {e.Edges} transitions. Open a linked animation to edit its motion. The logic stays intact."),
            138 => T("Stel elke fase in seconden in. De kleuren gebruiken vier kanalen van 0 tot 255.",
                      "Set phase lengths in seconds. Colours use four channels from 0 to 255."),
            5 => T("Vast camerapunt. Wijzig de lokale positie in cm. Scripts kunnen de camera later verplaatsen.",
                    "Fixed camera anchor. Change its local position in cm. Scripts may move the camera later."),
            _ => (e.Closed ? T("Gesloten pad. ", "Closed path. ") : T("Open pad. ", "Open path. ")) +
                T("Lokale punten in cm. De lijn verbindt bronwaarden op volgorde. Het spel bepaalt de snelheid.",
                  "Local points in cm. The line connects source values in order. The game sets the speed.")
        };
        if (e.Parent.HasValue || e.Cid == 132)
        {
            foreach (var other in index!.Entries.Where(x => x.Part == e.Part &&
                (e.Cid == 132 ? x.Parent == e.Oid : x.Cid == 132 && x.Oid == e.Parent)))
            {
                var button = new Button { Content = other.Detail.Split("   ·")[0], Margin = new Thickness(0, 0, 5, 4) };
                button.Click += (_, _) => Reveal(other);
                Related.Children.Add(button);
            }
        }
        if (e.Lanes.Count == 0 && e.Cid != 132)
            Explanation.Text += T(" Deze bron bevat alleen vaste gebeurtenissen. Kies een animatie met bewerkbare waarden.",
                                  " This source contains fixed events only. Select an animation with editable values.");
        EditPane.Visibility = e.Lanes.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        TrackLabel.Text = T($"Spoor kiezen ({e.Lanes.Count})", $"Choose track ({e.Lanes.Count})");
        suspended = true;
        Track.ItemsSource = e.Lanes;
        Track.SelectedIndex = e.Lanes.FindIndex(lane => lane.Values.Count > 1);
        if (Track.SelectedIndex == -1 && e.Lanes.Count > 0) Track.SelectedIndex = 0;
        suspended = false;
        ShowLane();
    }

    private void ShowLane()
    {
        StopPlay();
        if (CurrentLane is not { } lane) return;
        suspended = true;
        Key.Maximum = lane.Values.Count - 1;
        Key.Value = 0;
        suspended = false;
        Navigation.Visibility = lane.Values.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        Play.Visibility = Timed ? Visibility.Visible : Visibility.Collapsed;
        ShowValue();
    }

    private static string Format(float value) => value.ToString("R", CultureInfo.CurrentCulture);
    private bool Timed => SourceEntry?.Cid == 130 && CurrentLane?.Values.Count > 1 && Current?.Encoding != AO.Storage.Frame;

    private void ShowValue()
    {
        if (Current is not { } f || CurrentLane is not { } lane || SourceEntry is not { } e) return;
        suspended = true;
        ValueBox.Text = Format(f.Value);
        suspended = false;
        SetPending(false);
        ValueLabel.Text = T($"Waarde   ·   origineel {Format(f.Original)}", $"Value   ·   original {Format(f.Original)}");
        ValueHint.Foreground = Ink("Muted");
        ValueHint.Text = f.Encoding switch
        {
            AO.Storage.Fixed16 or AO.Storage.Fixed1024 =>
                T($"Afronding op 1/{f.Scale}. Het resultaat verschijnt na toepassen.",
                  $"Rounded to 1/{f.Scale}. Apply to see the stored value."),
            AO.Storage.Frame => T($"Frame 0–{e.Frames}. Behoud de volgorde van de gebeurtenissen.",
                                  $"Frame 0–{e.Frames}. Keep the events in order."),
            AO.Storage.Seconds => T("Duur in seconden, van 0 tot 600.", "Duration in seconds, from 0 to 600."),
            AO.Storage.Byte => T("Geheel getal van 0 tot 255.", "Whole number from 0 to 255."),
            _ => T("Voer een getal in. Bevestig met Enter of annuleer met Esc.", "Type a number. Press Enter to apply or Esc to cancel.")
        };
        int i = (int)Key.Value;
        Previous.IsEnabled = i > 0;
        Next.IsEnabled = i + 1 < lane.Values.Count;
        var label = e.Cid == 138 ? f.Encoding == AO.Storage.Seconds
            ? new[] { T("In", "In"), T("Vasthouden", "Hold"), T("Uit", "Out") }[i]
            : new[] { T("Begin", "Start"), T("Midden", "Middle"), T("Einde", "End") }[i]
            : Timed ? $"Frame {f.Key}   ·   {f.Key / 60d:F3} s" : $"{i + 1} / {lane.Values.Count}";
        Position.Text = $"{label}     {Format(f.Value)}";
        PlotLabel.Text = Timed ? T("Bronwaarden per frame", "Values by frame") :
            f.Encoding == AO.Storage.Frame ? T("Frame per gebeurtenis", "Frame per event") :
            e.Cid == 138 ? T("Verloop per fase", "Values by phase") :
            e.Cid == 5 ? T("Vaste positie", "Fixed position") : T("Bronwaarden op volgorde", "Source values in order");
        Draw();
    }

    private double X(int i)
    {
        var values = CurrentLane!.Values;
        if (values.Count == 1) return .5;
        return Timed ? (double)values[i].Key / Math.Max(1, SourceEntry!.Frames) : (double)i / (values.Count - 1);
    }

    private void Draw()
    {
        Plot.Children.Clear();
        if (CurrentLane is not { } lane || Current == null || SourceEntry == null || Plot.ActualWidth < 14) return;
        var values = lane.Values;
        double min = values.Min(f => Math.Min(f.Original, f.Value)), max = values.Max(f => Math.Max(f.Original, f.Value));
        double w = Plot.ActualWidth - 12, h = Plot.Height - 12;
        double Y(float value) => 6 + h * (max == min ? .5 : (max - value) / (max - min));
        void PathLine(bool before)
        {
            var points = new PointCollection(values.Count);
            for (int i = 0; i < values.Count; i++)
                points.Add(new Point(6 + w * X(i), Y(before ? values[i].Original : values[i].Value)));
            Plot.Children.Add(new Polyline { Points = points, Stroke = Ink(before ? "Muted" : "AccentHover"),
                Opacity = before ? .58 : 1, StrokeThickness = before ? 1 : 2 });
        }
        if (values.Any(f => f.Changed)) PathLine(true);
        PathLine(false);
        for (int i = 0; i < values.Count; i++)
        {
            bool current = i == (int)Key.Value;
            if (!current && values.Count > 140) continue;
            int radius = current ? 5 : 2;
            var dot = new Ellipse { Width = radius * 2, Height = radius * 2, Fill = Ink(current ? "Good" : "AccentHover") };
            Canvas.SetLeft(dot, 6 + w * X(i) - radius);
            Canvas.SetTop(dot, Y(values[i].Value) - radius);
            Plot.Children.Add(dot);
        }
    }

    private void StopPlay()
    {
        timer.Stop();
        Play.Content = T("Speel spoor", "Play track");
    }

    private void TogglePlay()
    {
        if (timer.IsEnabled) { StopPlay(); return; }
        if (!Timed || Current == null) return;
        origin = Key.Value == Key.Maximum ? 0 : Current.Key;
        clock.Restart();
        timer.Start();
        Play.Content = T("Pauze", "Pause");
        Tick();
    }

    private void Tick()
    {
        if (CurrentLane is not { } lane || !Timed || pending) { StopPlay(); return; }
        double frame = origin + clock.Elapsed.TotalSeconds * 60;
        int i = lane.Values.FindLastIndex(f => f.Key <= frame);
        Key.Value = Math.Max(0, i);
        if (i == lane.Values.Count - 1) StopPlay();
    }

    private void SetPending(bool value)
    {
        pending = value;
        CancelInput.IsEnabled = Apply.IsEnabled = value;
        Library.IsEnabled = Navigation.IsEnabled = Track.IsEnabled = Related.IsEnabled = Open.IsEnabled = !value;
        Undo.IsEnabled = !value && undo.Count > 0;
        Redo.IsEnabled = !value && redo.Count > 0;
        ResetKey.IsEnabled = !value && Current?.Changed == true;
        ResetEntry.IsEnabled = !value && SourceEntry?.Changed == true;
        Export.IsEnabled = SaveCopy.IsEnabled = !value && changedCount > 0;
        if (value) ValueHint.Text = T("Enter om toe te passen. Esc om te annuleren.", "Press Enter to apply or Esc to cancel.");
    }

    private void ApplyInput()
    {
        if (!pending || Current is not { } f || SourceEntry == null || CurrentLane == null) return;
        if (!float.TryParse(ValueBox.Text.Trim().Replace(',', '.'), NumberStyles.Float, CultureInfo.InvariantCulture, out var input)
            || !f.TryValue(input, out float value)
            || f.Encoding == AO.Storage.Frame && !AO.ValidFrame(SourceEntry, CurrentLane, (int)Key.Value, value))
        {
            ValueHint.Foreground = Ink("Warning");
            ValueHint.Text = T("Buiten bereik of verkeerde volgorde. Corrigeer de waarde of druk op Esc.",
                               "Out of range or out of sequence. Correct the value or press Esc.");
            ValueBox.Focus();
            return;
        }
        if (value == f.Value) { ShowValue(); return; }
        Commit([new(f, f.Value, value)]);
    }

    private void Commit(Delta[] changes)
    {
        if (changes.Length == 0 || SourceEntry is not { } entry) return;
        StopPlay();
        undo.Push(new Edit(entry, Track.SelectedIndex, (int)Key.Value, changes));
        redo.Clear();
        foreach (var d in changes) d.Field.Value = d.After;
        Summary();
        ShowValue();
        if (EditedOnly.IsChecked == true && !entry.Changed) Filter();
    }

    private void Restore(Stack<Edit> from, Stack<Edit> to, bool forward)
    {
        if (!from.TryPop(out var edit)) return;
        to.Push(edit);
        StopPlay();
        foreach (var d in edit.Changes) d.Field.Value = forward ? d.After : d.Before;
        Summary();
        if (SourceEntry != edit.Source || EditedOnly.IsChecked == true && !edit.Source.Changed) Reveal(edit.Source);
        Track.SelectedIndex = edit.Track;
        Key.Value = edit.Key;
        ShowValue();
    }

    private int changedCount;
    private void Summary()
    {
        changedCount = index!.Entries.Count(e => e.Changed);
        Undo.IsEnabled = !pending && undo.Count > 0;
        Redo.IsEnabled = !pending && redo.Count > 0;
        Status.ToolTip = null;
        Status.Foreground = Ink("Muted");
        Status.Text = changedCount == 0 ? T("Kies een bron en bewerk een waarde. Alleen aangepaste levelbestanden worden bewaard.",
            "Select a source and edit a value. Only changed level files will be saved.") :
            T($"{changedCount} gewijzigde bronnen. Mods die hetzelfde levelbestand vervangen kunnen botsen.",
              $"{changedCount} changed sources. Mods replacing the same level file may conflict.");
        SaveCopy.IsEnabled = Export.IsEnabled = changedCount > 0 && !pending;
    }

    private bool CanDiscard()
    {
        if (!pending && (index == null || !index.Entries.SelectMany(e => e.Fields)
                .Any(f => f.Value != saved.GetValueOrDefault(f, f.Original)))) return true;
        return MessageBox.Show(this, T("Niet-opgeslagen wijzigingen verwerpen?", "Discard unsaved changes?"),
            Title, MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) == MessageBoxResult.Yes;
    }
    private void OnClosing(object? sender, CancelEventArgs e)
    {
        StopPlay();
        e.Cancel = saving || !CanDiscard();
    }

    private void Failed(Exception issue)
    {
        Status.Foreground = Ink("Warning");
        Status.Text = T("Bewerking gestopt. Controleer het bronbestand en de gekozen editie.",
            "Operation stopped. Check the source file and selected edition.");
        MessageBox.Show(this, Status.Text + "\n\n" + issue.Message, Title, MessageBoxButton.OK, MessageBoxImage.Warning);
    }

    private async Task LoadProject()
    {
        if (index == null || saving) return;
        StopPlay();
        var picker = new OpenFileDialog { Filter = "SlyForge Studio|*.slyn", Title = (string)Open.Content };
        if (picker.ShowDialog(this) != true || !CanDiscard()) return;
        Layout.IsEnabled = false;
        saving = true;
        try
        {
            var file = picker.FileName;
            var values = await Task.Run(() => AO.Reopen(game, index, file));
            saved.Clear();
            foreach (var f in index.Entries.SelectMany(e => e.Fields))
            {
                f.Value = values.GetValueOrDefault(f, f.Original);
                if (f.Changed) saved[f] = f.Value;
            }
            undo.Clear();
            redo.Clear();
            Reveal(index.Entries.First(e => e.Changed));
            EditedOnly.IsChecked = true;
            Filter();
            Summary();
        }
        catch (Exception issue) { Failed(issue); }
        finally { Layout.IsEnabled = true; saving = false; }
    }

    private async Task Save(bool package)
    {
        if (index == null || pending || saving) return;
        StopPlay();
        var ext = package ? ".sly3mod" : ".slyn";
        var picker = new SaveFileDialog { Filter = "SlyForge Studio|*" + ext, DefaultExt = ext, AddExtension = true,
            Title = (string)(package ? Export.Content : SaveCopy.Content), OverwritePrompt = false,
            FileName = T("Levelbeweging ", "Level motion ") + game.Region };
        while (picker.ShowDialog(this) == true)
        {
            var file = picker.FileName;
            if (Path.Exists(file) || !Path.GetExtension(file).Equals(ext, StringComparison.OrdinalIgnoreCase))
            {
                MessageBox.Show(this, T($"Kies een nieuwe bestandsnaam met {ext}.", $"Choose a new file name ending in {ext}."),
                    Title, MessageBoxButton.OK, MessageBoxImage.Information);
                continue;
            }
            saving = true;
            Layout.IsEnabled = false;
            Status.Text = T("Bronnen controleren en kopie opslaan…", "Checking sources and saving a copy…");
            try
            {
                await Task.Run(() => AO.Save(game, index, file, package));
                if (!package)
                {
                    saved.Clear();
                    foreach (var f in index.Entries.SelectMany(e => e.Fields).Where(f => f.Changed)) saved[f] = f.Value;
                }
                Status.Foreground = Ink("Good");
                Status.Text = (package ? T("Mod geëxporteerd. Bewaar ook het bewerkbare project.", "Mod exported. Save the editable project too.")
                    : T("Project opgeslagen.", "Project saved.")) + "   " + Path.GetFileName(file);
                Status.ToolTip = file;
            }
            catch (Exception issue) { Failed(issue); }
            finally { Layout.IsEnabled = true; saving = false; }
            return;
        }
    }
}
