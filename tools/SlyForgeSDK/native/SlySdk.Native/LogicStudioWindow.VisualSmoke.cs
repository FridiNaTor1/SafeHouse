using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    // Private UI smoke only. Use local input samples and the editor's handlers
    // without injecting OS keystrokes, opening a popup or taking mouse capture.
    internal async Task CheckVisualGraph(string output, Action<bool,string> require, Action<string> shot)
    {
        var source = PresentationSource.FromVisual(this) ?? throw new InvalidOperationException("No visual source.");
        var width = Width;
        var height = Height;
        var snap = Snap.IsChecked;
        KeyEventArgs KeyInput(Key key) => new(Keyboard.PrimaryDevice,source,Environment.TickCount,key)
            { RoutedEvent = Keyboard.PreviewKeyDownEvent };
        void History(Key key)
        {
            var command = KeyInput(key);
            HandleShortcut(command,ModifierKeys.Control,Board);
            require(command.Handled,"graph handles Ctrl+"+key);
        }
        LogicNode Part(string id) => Document.Nodes.Single(n => n.Id == id);
        TextBox CardField(string id, string input) => Board.Children.OfType<TextBox>()
            .Single(b => AutomationProperties.GetAutomationId(b) == $"{id}.number.{input}");
        TextBox Detail(string id, string input) => Inspector.Children.OfType<TextBox>()
            .Single(b => AutomationProperties.GetAutomationId(b) == $"logic-number.{id}.{input}");
        string Drop(LogicKind kind, int x, int y)
        {
            var button = Shelf.Children.OfType<Button>().Single(b => Equals(b.Tag,kind));
            if (!DropOnBoard(PaletteData("node:"+button.Tag),new Point(x,y)) ||
                ActiveNode is not { } added || added.Kind != kind || added.X != x || added.Y != y)
                throw new InvalidOperationException("Palette drop failed · "+kind);
            return added.Id;
        }
        void Pin(string id)
        {
            var target = Board.Children.OfType<DockPanel>().Single(p => AutomationProperties.GetAutomationId(p) == id);
            var key = KeyInput(Key.Space);
            key.RoutedEvent = Keyboard.KeyDownEvent;
            target.RaiseEvent(key);
        }
        try
        {
            require(edition == null && !Document.Objects.Any() && !Document.Nodes.Any(), "isolated graph starts empty");
            Snap.IsChecked = true;
            Document.Name = T("Springplatform", "Jump platform");
            AddShape("box");
            Document.Objects.Single().Name = "Platform";
            Graph.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            var onPress = Drop(LogicKind.PressCross,48,48);
            var branch = Drop(LogicKind.Branch,348,48);
            var lift = Drop(LogicKind.MoveUp,648,144);
            var held = Drop(LogicKind.HeldL1,48,192);
            var platform = Drop(LogicKind.Object,348,192);
            var product = Drop(LogicKind.Multiply,348,324);
            require(Document.Nodes.Count == 6 && Part(lift).Duration == .8 && Part(product).B == 1 &&
                !DropOnBoard(new DataObject(DataFormats.Text,"node:Start"),new Point(24,24)),
                "palette drops respect positions and defaults and reject foreign text");
            Pin(onPress+".next"); Pin(branch+".in");
            Pin(held+".value"); Pin(branch+".condition");
            Pin(branch+".true"); Pin(lift+".in");
            Pin(platform+".object"); Pin(lift+".object");
            Pin(product+".value"); Pin(lift+".value");

            // A free numeric input accepts a Number source. Create the node and
            // connection as one user action and exercise the real menu command.
            var before = Revision(Document);
            Pin(product+".a");
            var point = new Point(48+NodeWidth,324+DotY);
            MovePointer(point,MouseButtonState.Pressed);
            require(port is { Type:LogicType.Number, Output:false } &&
                guide is System.Windows.Shapes.Path { Data:not null }, "drag shows a numeric wire");
            var menu = CreateNodeMenu(point,port) ?? throw new InvalidOperationException("Missing connection menu.");
            var choices = menu.Items.OfType<MenuItem>().SelectMany(g => g.Items.OfType<MenuItem>()).ToArray();
            require(!choices.Any(i => Equals(i.Header,KindName(LogicKind.True))), "numeric menu excludes Boolean sources");
            choices.Single(i => Equals(i.Header,KindName(LogicKind.Number))).RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            var literal = Document.Nodes.Single(n => n.Kind == LogicKind.Number).Id;
            require(Document.Wires.Count == 6 && Document.Wires.Contains(new(literal,"value",product,"a")) &&
                !Board.Children.OfType<TextBox>().Any(f => AutomationProperties.GetAutomationId(f) == product+".number.a") &&
                Valid(), "typed menu command creates and connects a source, replacing the free value");
            History(Key.Z);
            require(Revision(Document) == before && CardField(product,"a").IsEnabled, "one undo restores the free parameter");
            History(Key.Y);

            SelectCard(Part(literal));
            var field = CardField(literal,"value");
            int edits = history.Count;
            field.Text = "12";
            var localUndo = KeyInput(Key.Z);
            HandleShortcut(localUndo,ModifierKeys.Control,field);
            require(!localUndo.Handled && history.Count == edits && Part(literal).Value == 1,
                "Ctrl+Z belongs to the text editor while the number is incomplete");
            field.Text = "125";
            field.RaiseEvent(KeyInput(Key.Enter));
            require(history.Count == edits+1 && Part(literal).Value == 125 && Detail(literal,"value").Text == N(125),
                "Enter commits a single edit and updates Properties");
            History(Key.Z);
            require(Part(literal).Value == 1, "Ctrl+Z undoes the entire number");
            History(Key.Y);
            require(Part(literal).Value == 125, "Ctrl+Y restores the entire number");
            SelectCard(Part(product));
            var factor = CardField(product,"b");
            Detail(product,"b").Text = nl ? "1,2" : "1.2";
            require(ReferenceEquals(CardField(product,"b"),factor) && factor.Text == N(1.2) && Part(product).B == 1.2,
                "Properties updates the existing card field in place");

            SelectCard(Part(lift));
            var duration = CardField(lift,"duration");
            before = Revision(Document);
            duration.Text = "12";
            duration.Text = "125";
            RaiseEvent(KeyInput(Key.F5));
            require(Notice.Text == NumberWarning && duration.Text == "125" && HostPanel.IsEnabled,
                "invalid card duration blocks F5 before runtime lookup");
            var target = Path.Combine(output, nl ? "nl-invalid-card.sly3mod" : "en-invalid-card.sly3mod");
            await ExecuteOutput(target);
            require(!File.Exists(target) && Notice.Text == NumberWarning && Revision(Document) == before,
                "invalid card duration blocks export without saving the prefix");
            duration.RaiseEvent(KeyInput(Key.Escape));
            require(duration.Text == N(.8) && Valid(), "Escape restores the original card duration");

            var moving = Part(lift);
            var down = new Point(moving.X+32,moving.Y+15);
            drag = new(down,lift,true,moving.X,moving.Y,Document,"xy");
            MovePointer(down+new Vector(48,24),MouseButtonState.Pressed);
            require(moving.X == 696 && Canvas.GetLeft(cards[lift].Body) == moving.X, "moving a card updates its visual position");
            RaiseEvent(KeyInput(Key.Escape));
            require(drag == null && ActiveNode?.Id == lift && Revision(Document) == before && Canvas.GetLeft(cards[lift].Body) == 648,
                "Escape restores card, links and selection");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            SetZoom(1.5,0,0);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            pan = new Point(100,100);
            MovePointer(new Point(48,48),MouseButtonState.Released);
            Board.RaiseEvent(new MouseButtonEventArgs(Mouse.PrimaryDevice,Environment.TickCount,MouseButton.Middle)
                { RoutedEvent = Mouse.MouseUpEvent });
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            require(pan == null && Diagram.HorizontalOffset > 0 && Diagram.VerticalOffset > 0 &&
                Revision(Document) == before, "middle-button pan ends without modifying the graph");

            Width = 1512;
            Height = 840;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Fit();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            bool Visible(FrameworkElement element)
            {
                var bounds = element.TransformToAncestor(Diagram).TransformBounds(new Rect(element.RenderSize));
                return bounds.Left >= -2 && bounds.Top >= -2 && bounds.Right <= Diagram.ViewportWidth+2 &&
                    bounds.Bottom <= Diagram.ViewportHeight+2;
            }
            foreach (var card in cards.Values)
            {
                var hits = card.Parts.Where(e => e is DockPanel or TextBox)
                    .Select(e => new Rect(new Point(Canvas.GetLeft(e),Canvas.GetTop(e)),e.RenderSize)).ToArray();
                for (int i = 0; i < hits.Length; ++i)
                    if (hits.Skip(i+1).Any(hits[i].IntersectsWith))
                        throw new InvalidOperationException("Overlapping socket or field · "+AutomationProperties.GetName(card.Body));
            }
            require(cards.Count == 7 && links.Count == 6 && links.Select(l => l.Line.Stroke).Distinct().Count() == 4 &&
                cards.Values.SelectMany(c => c.Parts).All(Visible) && Valid(),
                "all seven cards, four wire types and non-overlapping controls fit the viewport");
            shot("nodes");
            CheckNodeCode(output,literal,require);
            Reset(LogicTriggerSmoke.Alarm(),null);
            SelectNode("send");
            NodeSearch.Text = "ala";
            require(Shelf.Children.OfType<Button>().Count(b => b.Tag is TriggerSuggestion { Key: "alarm" }) == 2,
                "named project triggers are suggested in the palette");
            require(triggerField != null && triggerOptions != null, "signal name inspector");
            triggerField!.Text = "alr";
            require(!Valid(), "typo in a trigger name cannot run");
            SelectNode("send");
            triggerField!.Text = "al";
            require(triggerOptions!.Items.Count == 1 && (string)triggerOptions.Items[0] == "alarm",
                "prefix completes using the other receiver names");
            triggerField.Text = "alarm";
            Refresh(true);
            require(Valid(), "restored alarm matches both receivers");
            UpdateLayout();
            shot("triggers");
        }
        finally
        {
            CancelDrag();
            Width = width;
            Height = height;
            Snap.IsChecked = snap;
            advanced = false;
            Reset(NewDocument(),null);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        }
    }
}
