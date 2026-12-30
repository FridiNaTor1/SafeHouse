using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenRuntimeAssist()
    {
        if (!IsGuestProject || project == null || guestWorkspace == null || guestCancellation != null ||
            !project.Entries.ContainsKey(GuestWorkspace.CppMain))
        {
            LogBuild(T("Open een C++-mod met src/main.cpp en wacht tot de build klaar is.",
                "Open a C++ mod with src/main.cpp and wait for any build to finish."), OutputLevel.Warning);
            return;
        }
        var editor = CreateRuntimeAssist();
        if (editor.ShowDialog() == true) ApplyRuntimeAssist(editor);
    }

    private RuntimeAssistWindow CreateRuntimeAssist()
    {
        var p = project!;
        string Text(string name) => scriptDocuments.TryGetValue(name, out var state)
            ? state.Source.Text : p.ReadText(name);
        string? other = p.Entries.Keys.FirstOrDefault(name => name != GuestWorkspace.CppMain &&
            GuestWorkspace.Source(name) && RuntimeAssistWindow.HasCallback(Text(name)));
        var editor = new RuntimeAssistWindow(this, T, Text(GuestWorkspace.CppMain), other,
            GuestBehavior.Kind(p), GuestBehavior.Extended(p), projectSession, guestRevision);
        editor.Snippet.SyntaxHighlighting = cppHighlighting;
        return editor;
    }

    private void ApplyRuntimeAssist(RuntimeAssistWindow editor)
    {
        bool Current() => editor.Insert.IsEnabled && editor.Session == projectSession &&
            editor.Revision == guestRevision && IsGuestProject && guestCancellation == null &&
            guestWorkspace != null && !diskConflict;
        if (Current()) OpenText(GuestWorkspace.CppMain);
        if (!Current() || current != "scripts" || sourcePath != GuestWorkspace.CppMain ||
            CodeEditor.IsReadOnly || CodeEditor.Text != editor.Original)
            throw new InvalidOperationException(T("Project gewijzigd. Open Events koppelen opnieuw.",
                "Project changed. Reopen Bind events."));
        guestWorkspace!.CheckDisk();
        var doc = CodeEditor.Document;
        using (doc.RunUpdate())
            foreach (var (position, text) in editor.Insertions.OrderByDescending(change => change.Position))
                doc.Insert(position, text);
        CodeEditor.CaretOffset = editor.FocusOffset;
        CodeEditor.ScrollToLine(CodeEditor.TextArea.Caret.Line);
        if (ShowActivated) CodeEditor.Focus();
        LogBuild(T("Events toegevoegd aan src/main.cpp. Bouw de mod en controleer de voorgestelde rechten.",
            "Added events to src/main.cpp. Build the mod and review the suggested permissions."));
    }
}

public partial class RuntimeAssistWindow : Window
{
    private const string Header = "SLY_EVENT(unsigned forgeTopic, unsigned forgeValue, unsigned forgeDetail) {";
    private static readonly string[] Buttons = ["Cross", "Circle", "Square", "Triangle", "L1", "L2", "R1", "R2", "L3", "R3", "Up", "Right", "Down", "Left"];
    private static readonly Regex Callback = new(@"\b(?:SLY_EVENT|sly_mod_event)\b");
    private readonly Func<string, string, string> T;
    private readonly string newline;
    private readonly string? conflict;
    private readonly int update, existing, anonymousTime = -1;
    private readonly string time;
    private readonly bool needsCommands;
    internal int Session { get; }
    internal long Revision { get; }
    internal string Original { get; }
    internal int FocusOffset { get; private set; }
    internal List<(int Position, string Text)> Insertions { get; } = [];

    internal static bool HasCallback(string text)
    {
        if (!Callback.IsMatch(text)) return false;
        var index = new CppBrackets(text);
        return Callback.Matches(text).Any(match => index.InCode(match.Index));
    }

    internal RuntimeAssistWindow(Window owner, Func<string, string, string> translate, string original,
        string? other, string? kind, bool extended, int session, long revision)
    {
        (T, Original, Session, Revision) = (translate, original, session, revision);
        InitializeComponent();
        Owner = owner;
        ShowActivated = owner.ShowActivated;
        Width = Math.Min(Width, owner.ActualWidth);
        Height = Math.Min(Height, owner.ActualHeight);
        Title = Heading.Text = T("Events koppelen", "Bind events");
        PreviewHeading.Text = T("C++ om in te voegen", "C++ to insert");
        AutomationProperties.SetName(Snippet, PreviewHeading.Text);
        UndoHint.Text = T("Ongedaan maken met Ctrl+Z. Het manifest blijft ongewijzigd.",
            "Undo with Ctrl+Z. The manifest stays unchanged.");
        Insert.Content = T("Code invoegen", "Insert code");
        Cancel.Content = T("Annuleren", "Cancel");
        GrantsLabel.Text = T("Benodigde rechten", "Required permissions");
        World.Content = T("Levelwissel", "Level change");
        World.ToolTip = "SLY_WORLD_LOADED · SLY_WORLD_UNLOADING";
        WorldInfo.Text = T("Meld wanneer het level geladen is. Wis de lokale status bij het afsluiten.",
            "Report when the level loads. Reset local state on unload.");
        TickInfo.Text = T("Controleer elke spelstap op een knopdruk of geef af en toe een melding.",
            "Check for a button press each step or report periodically.");
        GadgetInfo.Text = T("Volg de beschikbaarheid van je eigen gadget.", "Track availability of your own gadget.");
        VehicleInfo.Text = T("Meld of je in je eigen voertuig rijdt.", "Report whether you’re driving your own vehicle.");
        HudLabel.Text = T("HUD-meldingen", "HUD messages");
        Hud.Visibility = kind == null ? Visibility.Visible : Visibility.Collapsed;
        Gadget.Visibility = GadgetInfo.Visibility = kind == "jetpack" && extended ? Visibility.Visible : Visibility.Collapsed;
        Vehicle.Visibility = VehicleInfo.Visibility = kind == "coupe" && extended ? Visibility.Visible : Visibility.Collapsed;
        AutomationProperties.SetName(Trigger, T("Actie tijdens Tick", "Action on Tick"));
        Trigger.Items.Add(T("Elke 120 frames", "Every 120 frames"));
        foreach (var key in Buttons) Trigger.Items.Add(T("Knop ", "Button ") + key);
        Trigger.SelectedIndex = 0;

        newline = original.Contains("\r\n") ? "\r\n" : "\n";
        var index = new CppBrackets(original);
        var chars = original.ToCharArray();
        for (int i = 0; i < chars.Length; ++i)
            if (!index.InCode(i) && chars[i] is not ('\r' or '\n')) chars[i] = ' ';
        var code = new string(chars);
        var matches = Regex.Matches(code,
            @"\bvoid\s+sly_mod_update\s*\(\s*(?<type>(?:const\s+)?float(?:\s+const)?)(?:\s+(?<time>[a-zA-Z_]\w*))?\s*\)\s*\{");
        update = matches.Count == 1 ? matches[0].Index + matches[0].Length : -1;
        time = update < 0 ? "seconds" : matches[0].Groups["time"].Value;
        if (update >= 0 && time.Length == 0)
        {
            var type = matches[0].Groups["type"];
            anonymousTime = type.Index + type.Length;
            time = "forgeDeltaSeconds";
            for (int n = 2; code.Contains(time, StringComparison.Ordinal); ++n) time = "forgeDeltaSeconds" + n;
        }
        needsCommands = !Regex.IsMatch(code, @"(?m)^[ \t]*#[ \t]*include[ \t]*<sly/commands\.h>");
        existing = code.IndexOf(Header, StringComparison.Ordinal);
        if (other != null)
            conflict = T("Er staat al een eventfunctie in ", "An event handler already exists in ") + other;
        else if (Callback.Matches(code).Count != (existing < 0 ? 0 : 1))
            conflict = T("Je hebt al een eigen eventfunctie. Neem de gewenste regels handmatig over.",
                "Your project already has a custom event handler. Copy the desired lines manually.");
        else if (index.Errors.Count != 0 || !index.InCode(original.Length) && !original.EndsWith('\n'))
            conflict = T("Controleer eerst de haakjes, opmerkingen en tekenreeksen in src/main.cpp.",
                "Check the brackets, comments and strings in src/main.cpp first.");

        CheckBox[] options = [World, Tick, Gadget, Vehicle];
        Configure(World, "SLY_WORLD_LOADED", "SLY_WORLD_UNLOADING");
        Configure(Tick, "sly::guest::Tick");
        Configure(Gadget, "sly::guest::GadgetChanged");
        Configure(Vehicle, "sly::guest::VehicleChanged");
        var first = options.FirstOrDefault(box => box.IsEnabled && box.Visibility == Visibility.Visible);
        if (first != null) first.IsChecked = true;
        foreach (var option in options.Append(Hud))
        {
            option.Checked += Refresh;
            option.Unchecked += Refresh;
        }
        Trigger.SelectionChanged += Refresh;
        Preview();

        void Configure(CheckBox box, params string[] topics)
        {
            if (existing < 0 || !topics.Any(topic => code.Contains("forgeTopic == " + topic))) return;
            box.IsEnabled = false;
            box.ToolTip = T("Al gekoppeld in src/main.cpp", "Already bound in src/main.cpp");
            ToolTipService.SetShowOnDisabled(box, true);
            box.Content += " ✓";
        }
    }

    private void Confirm(object sender, RoutedEventArgs e)
    {
        if (Insert.IsEnabled) DialogResult = true;
    }

    private void Refresh(object sender, RoutedEventArgs e) => Preview();

    private void Preview()
    {
        Insertions.Clear();
        var callbacks = new StringBuilder();
        var subscriptions = new StringBuilder();
        var grants = new List<string> { "runtime.basic" };
        bool hud = Hud.IsChecked == true;
        if (hud) grants.Add("hud.write");
        FeedbackInfo.Text = hud && Tick.IsChecked == true && Trigger.SelectedIndex > 0
            ? T("Voor de knop van het actieve apparaat is een gameversie met ondersteuning voor %{input:…} nodig.",
                "Showing the active device’s button requires a game build that supports %{input:…}.")
            : hud
            ? T("De melding vervangt de vorige HUD-tekst van deze mod.",
                "The message replaces this mod’s previous HUD text.")
            : T("Bekijk meldingen in het logboek van de mod.", "Watch for messages in the mod log.");
        string Notify(string text) => hud ? $"sly::hud::message(\"{text}\");" : $"sly::log(SLY_LOG_INFO, \"{text}\");";
        void Line(string line) => callbacks.Append("    ").Append(line).Append(newline);
        void Subscribe(string topic)
        {
            if (subscriptions.Length == 0) grants.Add("events.subscribe");
            // Staged replacements reject commands during init and zero-time
            // registration. Subscribe once after the new instance takes ownership.
            string flag = "forgeTried" + topic;
            if (flag == time) flag += "Once";
            string message = T("Aanmelden mislukt voor ", "Subscription failed for ") + topic;
            subscriptions.Append("    {").Append(newline)
                .Append($"        static bool {flag} = false;").Append(newline)
                .Append($"        if (!{flag} && {time} > 0.0f) {{").Append(newline)
                .Append($"            {flag} = true;").Append(newline)
                .Append($"            if (sly::guest::onEvent(sly::guest::{topic}) != SLY_OK)").Append(newline)
                .Append($"                sly::log(SLY_LOG_WARNING, \"{message}\");").Append(newline)
                .Append("        }").Append(newline).Append("    }").Append(newline);
            Line($"if (forgeTopic == sly::guest::{topic}) {{");
        }
        if (World.IsChecked == true)
        {
            Line("static bool worldActive = false;");
            Line("if (forgeTopic == SLY_WORLD_LOADED && !worldActive) {");
            Line("    worldActive = true;");
            Line("    " + Notify(T("Level geladen", "Level loaded")));
            Line("}");
            Line("if (forgeTopic == SLY_WORLD_UNLOADING) worldActive = false;");
        }
        if (Tick.IsChecked == true)
        {
            Subscribe("Tick");
            if (Trigger.SelectedIndex > 0)
            {
                grants.Add("input.read");
                string key = Buttons[Trigger.SelectedIndex - 1];
                Line("    sly::input::Value button{};");
                Line($"    if (sly::input::getAction(sly::input::{key}, button) == SLY_OK && button.pressed)");
                string label = hud ? "%{input:" + key + "}" : key;
                Line("        " + Notify(label + T(" ingedrukt", " pressed")));
            }
            else
            {
                Line("    if (forgeValue % 120u == 0)");
                Line("        " + Notify(T("Tick actief", "Tick active")));
            }
            Line("}");
        }
        if (Gadget.IsChecked == true && Gadget.Visibility == Visibility.Visible)
        {
            Subscribe("GadgetChanged");
            grants.Add("equipment.write");
            Line("    sly::gadget::Inventory item{};");
            Line("    if (sly::gadget::inventory(item) == SLY_OK) {");
            Line("        if (item.available) " + Notify(T("Gadget beschikbaar", "Gadget available")));
            Line("        else " + Notify(T("Gadget niet beschikbaar", "Gadget unavailable")));
            Line("    }");
            Line("}");
        }
        if (Vehicle.IsChecked == true && Vehicle.Visibility == Visibility.Visible)
        {
            Subscribe("VehicleChanged");
            grants.Add("vehicle.read");
            Line("    sly::vehicle::State car{};");
            Line("    if (sly::vehicle::getState(car) == SLY_OK) {");
            Line("        if (car.flags & sly::vehicle::Driving) " + Notify(T("Je rijdt", "Driving")));
            Line("        else " + Notify(T("Je rijdt niet", "Not driving")));
            Line("    }");
            Line("}");
        }
        bool any = callbacks.Length != 0;
        Grants.Text = any ? string.Join("  ·  ", grants) : "—";
        var problem = conflict;
        if (subscriptions.Length > 0 && update < 0)
            problem ??= T("Geen unieke definitie van void sly_mod_update(float) in src/main.cpp.",
                "No unique definition of void sly_mod_update(float) in src/main.cpp.");
        if (!any) problem ??= T("Kies een nieuw event. Een vinkje achter de naam betekent dat het al gekoppeld is.",
            "Choose a new event. A check after its name means it is already bound.");
        Notice.Text = problem ?? T("Bouw daarna de mod. Controleer ontbrekende rechten via Build → Rechten en mods.",
            "Build the mod next. Review missing permissions under Build → Permissions and mods.");
        Notice.Foreground = (Brush)FindResource(problem == null ? "Muted" : "Warning");
        Insert.IsEnabled = problem == null;
        var preview = new StringBuilder();
        if (any)
        {
            if (needsCommands)
            {
                string include = "#include <sly/commands.h>" + newline;
                Insertions.Add((Original.StartsWith('\ufeff') ? 1 : 0, include));
                preview.Append(include).Append(newline);
            }
            if (subscriptions.Length > 0)
            {
                if (anonymousTime >= 0)
                {
                    Insertions.Add((anonymousTime, " " + time));
                    preview.Append(T("// Parameter benoemen", "// Name the parameter")).Append(" · float ").Append(time).Append(newline);
                }
                preview.Append(T("// In sly_mod_update", "// Inside sly_mod_update")).Append(newline)
                    .Append(subscriptions).Append(newline);
                if (update >= 0) Insertions.Add((update, newline + subscriptions));
            }
            int position = existing < 0 ? Original.Length : existing + Header.Length;
            string prefix = existing < 0 ? newline + newline + Header + newline : newline;
            string suffix = existing < 0 ? "}" + newline : "";
            FocusOffset = position + prefix.Length +
                Insertions.Where(change => change.Position < position).Sum(change => change.Text.Length);
            Insertions.Add((position, prefix + callbacks + suffix));
            preview.Append(existing < 0 ? Header : "// SLY_EVENT").Append(newline).Append(callbacks).Append(suffix);
        }
        Snippet.Text = preview.ToString();
        Snippet.ScrollToHome();
    }
}
