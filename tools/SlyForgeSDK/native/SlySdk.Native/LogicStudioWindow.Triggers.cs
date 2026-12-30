using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using K = SlySdk.Native.LogicKind;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private sealed record TriggerSuggestion(string Key);
    private string triggerRevision = "";
    private TextBox? triggerField;
    private ListBox? triggerOptions;
    private Action? showTriggerNames;

    private string[] ProjectSignals(LogicNode? except = null) =>
        Document.Nodes.Where(n => n != except && LogicGraph.IsSignal(n.Kind) && LogicGraph.ValidSignal(n.Text))
            .Select(n => n.Text).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();

    private bool CompleteTrigger(KeyEventArgs e)
    {
        if (triggerField is not { IsKeyboardFocusWithin: true } field || triggerOptions is not { } list)
            return false;
        if (e.Key == Key.Space && Keyboard.Modifiers == ModifierKeys.Control)
        {
            showTriggerNames?.Invoke();
            return true;
        }
        if (Keyboard.Modifiers != ModifierKeys.None || list.Visibility != Visibility.Visible) return false;
        if (e.Key == Key.Escape) { list.Visibility = Visibility.Collapsed; return true; }
        if (list.Items.Count == 0) return false;
        if (e.Key is Key.Down or Key.Up)
        {
            list.SelectedIndex = Math.Clamp(list.SelectedIndex + (e.Key == Key.Down ? 1 : -1), 0, list.Items.Count-1);
            list.ScrollIntoView(list.SelectedItem);
            return true;
        }
        if ((e.Key is Key.Enter or Key.Tab) && list.SelectedItem is string name)
        {
            field.Text = name;
            field.CaretIndex = name.Length;
            list.Visibility = Visibility.Collapsed;
            return true;
        }
        return false;
    }

    private void TriggerPicker(LogicNode selectedNode)
    {
        var field = Input(T("Triggernaam", "Trigger name"), selectedNode.Text, text => selectedNode.Text = text, 24);
        triggerField = field;
        AutomationProperties.SetAutomationId(field, "logic-trigger." + selectedNode.Id);
        var otherNames = ProjectSignals(selectedNode);
        var list = new ListBox { Visibility = Visibility.Collapsed, MaxHeight = 114, Margin = Gap,
            ItemTemplate = (DataTemplate)FindResource("LogicPickerText") };
        triggerOptions = list;
        AutomationProperties.SetName(list, T("Triggers in dit project", "Triggers in this project"));
        Inspector.Children.Add(list);
        var details = new StackPanel();
        Inspector.Children.Add(details);
        void Fill(bool all)
        {
            list.ItemsSource = otherNames.Where(x => all || (x != field.Text &&
                x.Contains(field.Text, StringComparison.OrdinalIgnoreCase)))
                .OrderBy(x => x.StartsWith(field.Text, StringComparison.OrdinalIgnoreCase) ? 0 : 1).ToArray();
            list.SelectedIndex = -1;
            list.Visibility = V(list.Items.Count != 0);
        }
        showTriggerNames = () => Fill(true);
        list.PreviewMouseLeftButtonUp += (_, e) =>
        {
            if (list.SelectedItem is not string name || e.OriginalSource is not DependencyObject source ||
                ItemsControl.ContainerFromElement(list,source) is not ListBoxItem) return;
            field.Text = name;
            field.Focus();
            field.CaretIndex = field.Text.Length;
            list.Visibility = Visibility.Collapsed;
            e.Handled = true;
        };
        void Describe()
        {
            details.Children.Clear();
            if (!LogicGraph.ValidSignal(field.Text))
            {
                Label(details,T("Begin met a–z. Gebruik a–z, 0–9 en een enkele _.",
                    "Start with a–z. Use a–z, 0–9 and single underscores.")).Foreground = Ink("Warning");
                return;
            }
            var matches = Document.Nodes.Where(n => LogicGraph.IsSignal(n.Kind) && n.Text == field.Text).ToArray();
            var receiving = selectedNode.Kind == K.OnSignal;
            var peer = receiving ? K.SendSignal : K.OnSignal;
            var others = matches.Where(n => n.Kind == peer).ToArray();
            var codeName = "trigger_" + field.Text + "()";
            var note = Label(details, codeName);
            note.Foreground = GroupBrush(K.OnSignal);
            if (others.Length == 0)
                Label(details, receiving ? T("Nog geen zender.", "No sender yet.") :
                    T("Nog geen ontvanger.", "No receiver yet.")).Foreground = Ink("Warning");
            else
            {
                Label(details, receiving ? T("Verstuurd door", "Sent by") : T("Ontvangen door", "Received by"),true);
                foreach (var other in others)
                    Btn(details,"↗  " + NodeReference(other), () => { if (NumbersReady()) SelectNode(other.Id); },
                        T("Ga naar deze knoop", "Go to this node"));
            }
            var add = Btn(details, receiving ? T("+ Zender toevoegen", "+ Add sender") :
                T("+ Ontvanger toevoegen", "+ Add receiver"), () =>
                    AddNode(peer, new Point(selectedNode.X + (receiving ? -300 : 300),selectedNode.Y), signal: field.Text),
                    primary: others.Length == 0);
            AutomationProperties.SetAutomationId(add, "logic-trigger-peer");
        }
        field.TextChanged += (_,_) => { Fill(false); Describe(); };
        Describe();
        if (otherNames.Length > 0)
            Btn(Inspector, T("Namen tonen · Ctrl+Spatie","Show names · Ctrl+Space"),
                () => { field.Focus(); field.SelectAll(); Fill(true); });
        Label(Inspector, T("Eén naam verbindt de zenders en ontvangers in deze mod. Een trigger kan één uitvoering in de wachtrij hebben.",
            "A name links senders and receivers in this mod. Each trigger can have one queued run."));
    }

    private void TriggerPair(string name)
    {
        if (!NumbersReady() || !LogicGraph.ValidSignal(name)) return;
        Edit(() =>
        {
            CheckRoom(2, 0);
            double y = NextRow();
            foreach (var kind in new[] { K.SendSignal, K.OnSignal })
            {
                var place = FreeNodePosition(kind, new Point(kind == K.SendSignal ? 48 : 348, y));
                var part = new LogicNode { Id = NewId("n"), Kind = kind, X = place.X, Y = place.Y, Text = name };
                Document.Nodes.Add(part);
                if (kind == K.SendSignal) node = part.Id;
            }
            SetNotice(T("Verbind de zender met een gebeurtenis en de ontvanger met een actie.",
                "Connect an event to the sender and an action to the receiver."));
        }, true);
    }

    private int SuggestSignals(string query, int group, int hits)
    {
        bool onlyTriggers = group >= 0 && NodeGroups[group].Key == "Triggers";
        if (!onlyTriggers && (group >= 0 || query.Length == 0)) return 0;
        var names = ProjectSignals();
        var matches = names.Where(x => x.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
        int count = 0;
        if (matches.Length > 0)
        {
            Label(Shelf,T("Dit project", "This project"),true).Foreground = GroupBrush(K.OnSignal);
            foreach (var name in matches)
            {
                foreach (K kind in new[] { K.SendSignal, K.OnSignal })
                {
                    var prefix = kind == K.OnSignal ? T("Bij ","On ") : T("Stuur ","Send ");
                    var button = Btn(Shelf, prefix + name, () => AddNode(kind, signal: name), NodeHint(kind));
                    button.Tag = new TriggerSuggestion(name);
                    AutomationProperties.SetAutomationId(button, "logic-project." + kind + "." + name);
                    count++;
                }
            }
        }
        if ((hits == 0 || onlyTriggers) && LogicGraph.ValidSignal(query) && !names.Contains(query))
        {
            var add = Btn(Shelf, T("+ Maak trigger ‘", "+ Create trigger ‘") + query + "’",
                () => TriggerPair(query), T("Voeg een zender en ontvanger toe.", "Add a sender and a receiver."));
            add.Tag = new TriggerSuggestion(query);
            AutomationProperties.SetAutomationId(add, "logic-create-trigger");
            count++;
        }
        return count;
    }
}
