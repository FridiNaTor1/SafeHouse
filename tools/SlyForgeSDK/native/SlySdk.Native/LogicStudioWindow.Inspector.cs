using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private static readonly Thickness Gap = new(0, 0, 0, 6);
    private Button Btn(Panel parent, string label, Action click, string? tip = null, bool primary = false)
    {
        var b = new Button
        {
            Style = (Style)FindResource(primary ? "Primary" : "Tool"),
            HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalContentAlignment = VerticalAlignment.Center,
            Padding = new Thickness(8,5,8,5), Margin = new Thickness(0,0,3,5),
            Content = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center },
            ToolTip = tip ?? label
        };
        System.Windows.Automation.AutomationProperties.SetName(b, label);
        b.Click += (_, _) => { try { click(); } catch (Exception ex) { SetNotice(ex.Message, true); } };
        parent.Children.Add(b);
        return b;
    }

    private TextBlock Label(Panel parent, string text, bool heading = false)
    {
        var label = new TextBlock { Text = text, TextWrapping = TextWrapping.Wrap, Margin = Gap };
        if (heading) label.Style = (Style)FindResource("Section");
        else label.Foreground = Ink("Muted");
        parent.Children.Add(label);
        return label;
    }

    // Keep an invalid numeric edit visible across focus changes. Never build,
    // save or test an accepted prefix (e.g. 12 when the user types 125 seconds).
    private readonly HashSet<TextBox> invalidNumbers = [];
    private string NumberWarning => T("Vul een getal binnen het bereik in. Esc herstelt de beginwaarde.",
        "Enter a number in range. Esc restores the original value.");

    private readonly Dictionary<(string Node, string Port), Action<string>> inspectorNumbers = [];

    private void SyncInspectorNumber(LogicNode n, string input)
    {
        if (inspectorNumbers.TryGetValue((n.Id,input), out var sync))
            sync(N(LogicGraph.Number(n,input)));
    }

    private bool NumbersReady()
    {
        if (!InlineNumbersReady()) return false;
        if (invalidNumbers.FirstOrDefault() is not { } field) return true;
        SetNotice(NumberWarning, true);
        field.BringIntoView();
        field.Focus();
        return false;
    }

    private TextBox Input(string name, string value, Action<string> change, int length,
        Func<string,bool>? accept = null, (string Node,string Port)? parameter = null)
    {
        Label(Inspector, name);
        var field = new TextBox { Text = value, MaxLength = length, Margin = Gap,
            TextWrapping = length >= 32 ? TextWrapping.Wrap : TextWrapping.NoWrap,
            Height = double.NaN, MinHeight = 30 };
        field.SetBinding(ToolTipProperty, new System.Windows.Data.Binding("Text") { Source = field });
        System.Windows.Automation.AutomationProperties.SetName(field, name);
        Inspector.Children.Add(field);
        string previous = value, original = value;
        bool syncing = false;
        if (parameter is { } key)
        {
            field.Tag = key;
            AutomationProperties.SetAutomationId(field, $"logic-number.{key.Node}.{key.Port}");
            inspectorNumbers[key] = text =>
            {
                // A card edit already owns its undo record. Updating its inspector
                // must not rebuild the board or replace the focused card editor.
                syncing = true;
                try
                {
                    if (grouping == field) grouping = null;
                    if (invalidNumbers.Remove(field) && invalidNumbers.Count == 0 && Notice.Text == NumberWarning)
                        SetNotice(Hint.Text);
                    field.ClearValue(Control.BorderBrushProperty);
                    previous = original = field.Text = text;
                }
                finally { syncing = false; }
            };
        }
        void Apply(string next)
        {
            if (next == previous) return;
            if (grouping != field)
            {
                original = previous;
                Remember(Document.Clone());
            }
            grouping = field;
            previous = next;
            change(previous);
            UpdateCommandState();
            // Keep other uncommitted card fields and the scroll position intact.
            if (page == Page.Network && parameter is { } socket && SyncCardNumber(socket.Node, socket.Port)) return;
            DrawBoard();
            RenderShelf();
        }
        field.TextChanged += (_, _) =>
        {
            if (refreshing || syncing) return;
            if (accept != null && !accept(field.Text))
            {
                // Undo the partial preview but keep the user's raw input in view.
                if (grouping == field) Apply(original);
                invalidNumbers.Add(field);
                field.BorderBrush = Ink("Warning");
                SetNotice(NumberWarning, true);
                return;
            }
            if (invalidNumbers.Remove(field))
            {
                field.ClearValue(Control.BorderBrushProperty);
                if (invalidNumbers.Count == 0) SetNotice(Hint.Text);
            }
            Apply(field.Text);
        };
        field.LostKeyboardFocus += (_, _) => grouping = null;
        field.PreviewKeyDown += (_, e) =>
        {
            if (invalidNumbers.Contains(field) && e.Key is Key.Escape or Key.Enter)
            {
                e.Handled = true;
                if (e.Key == Key.Escape) field.Text = previous;
                else SetNotice(NumberWarning, true);
                return;
            }
            if (e.Key != Key.Enter) return;
            e.Handled = true;
            field.MoveFocus(new TraversalRequest(FocusNavigationDirection.Next));
        };
        return field;
    }

    private static string N(double value) => value.ToString("R", CultureInfo.CurrentCulture);
    private void Number(string name, double value, Action<double> change, double min, double max,
        (string Node,string Port)? parameter = null)
    {
        static double Parse(string text) => double.TryParse(text.Trim().Replace(',', '.'), NumberStyles.Float,
            CultureInfo.InvariantCulture, out var d) ? d : double.NaN;
        Input(name + "   " + N(min) + " … " + N(max), N(value), s => change(Parse(s)), 24,
            s => Parse(s) is var x && double.IsFinite(x) && x >= min && x <= max, parameter);
    }

    private string DefaultText => T("Je hebt het baken gevonden!", "You found the beacon!");
    private string NewObjectName(string name)
    {
        var used = Document.Objects.Select(x=>x.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        for (int i = 1; ; ++i)
        {
            string label = i == 1 ? name : name + " " + i.ToString(CultureInfo.InvariantCulture);
            if (!used.Contains(label)) return label;
        }
    }

    private void RenderShelf()
    {
        if (page == Page.Network)
        {
            RenderNodeShelf();
            return;
        }

        if (paletteVisible)
        {
            paletteVisible = false;
            NodeFilters.Visibility = Visibility.Collapsed;
            PaletteScroll.ScrollToTop();
        }
        Shelf.Children.Clear();
        ShelfTitle.Text = T("Object plaatsen", "Place object");
        AddDrag(Btn(Shelf, T("+  Blok", "+  Box"), () => AddShape("box")), "shape:box");
        AddDrag(Btn(Shelf, T("+  Cilinder", "+  Cylinder"), () => AddShape("cylinder")), "shape:cylinder");
        AddDrag(Btn(Shelf, T("+  Baken", "+  Beacon"), () => AddShape("beacon")), "shape:beacon");
        if (Owner is MainWindow studio)
        {
            var catalog = Btn(Shelf, T("Spelobject…", "Game object…"), () => ChooseGameModel(studio),
                T("Kies een lokaal spelmodel en koppel je eigen logica.",
                    "Choose a local game model and add your own logic."), true);
            AutomationProperties.SetAutomationId(catalog, "logic-game-model");
            var donor = Btn(Shelf, T("Spelvoertuig…", "Game vehicle…"), () => studio.OpenLogicDonor(this),
                T("Maak een aparte voertuigvariant met SDK-besturing.",
                    "Create a separate vehicle variant with SDK controls."));
            AutomationProperties.SetAutomationId(donor, "logic-donor-open");
        }
        Btn(Shelf, T("Eigen GLB…", "Import GLB…"), ImportModel);
        Btn(Shelf, T("Model bouwen…", "Model Builder…"), () =>
        {
            if (NumbersReady() && builder() is { } model) AddAuthoredModel(model.Source, model.Glb, false, Reaction.None);
        });
        if (Document.Assets.Count > 0)
        {
            Label(Shelf,T("Projectmodellen","Project models"),true);
            foreach (var pair in Document.Assets)
            {
                var asset = pair.Key;
                string name = Document.Objects.FirstOrDefault(x=>x.Asset == asset)?.Name ?? Path.GetFileNameWithoutExtension(asset);
                AddDrag(Btn(Shelf, "+  " + name, () => AddInstance(asset, name), asset), "asset:" + asset);
            }
        }
        Label(Shelf,T("In de scène","In this scene") + $"  ·  {Document.Objects.Count}",true);
        foreach (var item in Document.Objects)
        {
            var row = Btn(Shelf, item.Name.Length==0 ? T("Naamloos","Untitled") : item.Name,
                () => SelectObject(item.Id), $"{item.Name}\n{N(item.X)}, {N(item.Y)}, {N(item.Z)} cm");
            if (item.Id == selected) { row.Background = Ink("Selected"); row.BorderBrush = Ink("AccentHover"); }
        }
    }

    private void SelectObject(string id)
    {
        selected = id; node = null;
        if (page == Page.Network) page = Page.Plan;
        Refresh();
        if (Thing != null && page == Page.Plan) Reveal(Position(Thing));
        else if (page == Page.Model) RevealModel(id);
    }

    private void RenderInspector()
    {
        invalidNumbers.Clear();
        inspectorNumbers.Clear();
        triggerField = null; triggerOptions = null; showTriggerNames = null;
        Inspector.Children.Clear();
        InspectorScroll.ScrollToTop();
        InspectorAccent.Visibility = Visibility.Collapsed;
        if (page == Page.Network && ActiveNode is { } n)
        {
            InspectorAccent.Background = GroupBrush(n.Kind);
            InspectorAccent.Visibility = Visibility.Visible;
            InspectorTitle.Text = KindName(n.Kind);
            RenderNodeInspector(n);
            return;
        }
        if (page != Page.Network && Thing is { } item)
        {
            InspectorTitle.Text = T("Plaatsing", "Placement");
            Input(T("Naam", "Name"), item.Name, v=>item.Name=v, 38);
            if (Document.Assets.ContainsKey(item.Asset))
            {
                var button = Btn(Inspector, T("Model bewerken…", "Edit model…"), () => EditPlacement(item),
                    T("Pas alleen deze plaatsing aan. Kopieën blijven behouden.",
                      "Edit this placement only. Copies stay unchanged."));
                AutomationProperties.SetAutomationId(button, "logic-edit-model");
                if (Document.FromGame(item.Asset))
                    Label(Inspector, T("Privékopie · eigen logica", "Private copy · custom logic"));
            }
            if (!advanced) RenderReaction(item);
            Label(Inspector, Document.Nodes.Any(n => n.Kind is LogicKind.EnterRadius or LogicKind.LeaveRadius && ResolveObject(n) == item.Id)
                ? T("Positie in cm vanaf de start. De cirkel toont het bereik op starthoogte.",
                    "Position in cm from the start. The circle shows the range at the player's starting height.")
                : T("Positie in cm vanaf het startpunt van de speler.", "Position in cm from the player's starting point."));
            Number("X", item.X, v=>item.X=v, -Limit,Limit);
            Number("Y", item.Y, v=>item.Y=v, -Limit,Limit);
            Number(T("Hoogte Z", "Height Z"), item.Z, v=>item.Z=v, -Limit,Limit);
            Number(T("Draaiing (°)", "Yaw (°)"), item.Yaw, v=>item.Yaw=v, -360,360);
            var spins = new WrapPanel();
            Inspector.Children.Add(spins);
            foreach (int d in new[] {-45,45}) Btn(spins, d < 0 ? "−45°" : "+45°", () => Edit(()=> item.Yaw=(item.Yaw+d)%360));
            Btn(spins, T("Herstel", "Reset"), () => Edit(()=>item.Yaw=0));
            Operations();
            if (advanced)
            {
                RenderReaction(item);
                Label(Inspector,T("Modelbestand","Model file"), true);
                Label(Inspector,item.Asset);
                Btn(Inspector,T("Selectie als knoop","Add object node"),()=> AddNode(LogicKind.Object));
            }
            return;
        }
        InspectorTitle.Text = T("Project", "Project");
        Input(T("Modnaam", "Mod name"),Document.Name, v=>Document.Name=v, 48);
        Input(T("Maker", "Author"), Document.Author, v=>Document.Author=v, 40);
        if (advanced)
        {
            Input(T("Pakket-ID","Package ID"),Document.PackageId,v=>Document.PackageId=v,64);
            Input(T("Versie","Version"),Document.Version,v=>Document.Version=v,21);
        }
        Label(Inspector, T("Speeltest", "Playtest"),true);
        Label(Inspector, T("F5 gebruikt een tijdelijke testwereld. Exporteer één .sly3mod voor PAL en USA met ondersteuning voor WASM van de SDK.",
            "F5 uses a temporary Test World. Export one .sly3mod for PAL and USA on a host that supports SDK WebAssembly."));
        Label(Inspector, T("Gevraagde rechten","Requested permissions"),true);
        Label(Inspector,string.Join("\n", LogicSource.Permissions(Document)));
        if (page != Page.Network)
            Label(Inspector, T("Selecteer een object om er een actie aan te koppelen.", "Select an object to add a nearby action."));
    }

    private void RenderReaction(LogicObject item)
    {
        var trigger = Document.Nodes.FirstOrDefault(n=>n.Kind==LogicKind.EnterRadius && ResolveObject(n)==item.Id);
        Label(Inspector,T("Als de speler nadert", "When the player approaches"),true);
        if (trigger is null)
        {
            Btn(Inspector,T("+  Bericht tonen","+  Show message"),()=>Edit(()=>AddRule(item,false)),primary:true);
            Btn(Inspector,T("+  Object draaien","+  Rotate object"),()=>Edit(()=>AddRule(item,true)));
            Btn(Inspector,T("+  Omhoog en terug","+  Lift and return"),()=>Edit(()=>AddLift(item),true)).Tag = "lift";
        }
        else
        {
            NumberParameter(trigger, "value");
            var next = Document.Wires.FirstOrDefault(w=>w.From == trigger.Id && w.Output=="next");
            var action = Document.Nodes.FirstOrDefault(n=>n.Id==next?.To);
            if (action?.Kind == LogicKind.Message)
                Input(T("Bericht (48 tekens)", "Message (48 characters)"),action.Text,v=>action.Text=v,48);
            if (action != null && LogicGraph.IsMotion(action.Kind))
            {
                if (action.Kind != LogicKind.ResetPose)
                    NumberParameter(action, "value", action.Kind == LogicKind.MoveUp ? T("Verplaatsing Z", "Offset Z") : null);
                NumberParameter(action, "duration");
            }
            Btn(Inspector, T("Open in Logica", "Edit in Logic"),()=>SelectNode(trigger.Id));
        }
    }

    private void Operations()
    {
        var panel = new WrapPanel();
        Inspector.Children.Add(panel);
        Btn(panel,T("Dupliceren","Duplicate"),Duplicate,"Ctrl+D");
        Btn(panel,T("Verwijderen","Delete"),RemoveSelected,"Delete");
    }

    private void RenderNodeInspector(LogicNode n)
    {
        if (n.Kind == LogicKind.Object) TargetPicker(n);
        if (n.Kind == LogicKind.Number) NumberParameter(n, "value");
        if (n.Kind == LogicKind.Message)
            Input(T("Bericht (48 tekens)", "Message (48 characters)"), n.Text, text => n.Text = text, LogicDocument.MaxMessage);
        if (LogicGraph.IsVariable(n.Kind)) VariablePicker(n);
        if (LogicGraph.IsSignal(n.Kind)) TriggerPicker(n);

        foreach (var socket in LogicGraph.Inputs(n.Kind))
        {
            switch (socket.Type)
            {
                case LogicType.Object:
                    TargetPicker(n);
                    break;
                case LogicType.Number:
                    NumberParameter(n, socket.Name);
                    break;
                case LogicType.Bool:
                    var title = ParameterName(n.Kind, socket.Name);
                    if (!ConnectedInput(n, socket.Name, title))
                        Label(Inspector, T($"Verbind {title} met een rode ja-nee-uitgang.",
                            $"Connect {title} to a red Boolean output.")).Foreground = Ink("Warning");
                    break;
            }
        }
        if (n.Kind is LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear)
        {
            string effect = n.FixedArea ? T("Het gebied blijft op de startplaats van het object.",
                "The area stays at the object's starting position.") :
                T("Het gebied beweegt met het object mee.", "The area follows the object as it moves.");
            var pin = new CheckBox { IsChecked = n.FixedArea, Margin = Gap, Content = T("Vast gebied", "Fixed area"), ToolTip = effect };
            AutomationProperties.SetHelpText(pin, effect);
            pin.Click += (_,_) => Edit(() => n.FixedArea = pin.IsChecked == true);
            Inspector.Children.Add(pin);
            Label(Inspector, effect);
        }
        Label(Inspector, NodeHint(n.Kind));
        if (LogicGraph.IsMotion(n.Kind))
            Label(Inspector, T("Met een duur van 0 s verandert de positie of hoek meteen.",
                "A duration of 0 s changes the position or angle immediately."));
        Operations();

        var links = Document.Wires.Where(w => w.From == n.Id || w.To == n.Id).ToArray();
        if (links.Length == 0) return;
        Label(Inspector, T("Verbinding losmaken", "Disconnect"), true);
        foreach (var link in links)
        {
            // Both the ordinal and the socket matter when two nodes share a title.
            var source = Document.Nodes.Find(other => other.Id == link.From);
            var target = Document.Nodes.Find(other => other.Id == link.To);
            string from = source == null ? link.From : NodeReference(source);
            string to = target == null ? link.To : NodeReference(target);
            string input = target == null ? link.Input : ParameterName(target.Kind, link.Input);
            var label = $"{from} · {PortName(link.Output)} → {to} · {input}";
            Btn(Inspector, "×  " + label, () => Edit(() => Document.Wires.Remove(link)), T("Losmaken", "Disconnect") + " · " + label);
        }
    }

    private string NodeReference(LogicNode n) => $"#{Document.Nodes.IndexOf(n)+1}  {KindName(n.Kind)}";

    private bool ConnectedInput(LogicNode n, string input, string label)
    {
        var wire = Document.Wires.FirstOrDefault(e => e.To == n.Id && e.Input == input);
        if (wire == null) return false;
        Label(Inspector, label + T("  ·  Bron", "  ·  Source"));
        if (Document.Nodes.Find(other => other.Id == wire.From) is not { } source)
        {
            Label(Inspector, T("Bron ontbreekt. Maak de verbinding los.", "Source missing. Disconnect this input."))
                .Foreground = Ink("Warning");
            return true;
        }

        string detail = source.Kind switch
        {
            LogicKind.Number => N(source.Value),
            LogicKind.Object => Document.Objects.Find(o => o.Id == source.Target)?.Name ?? T("Kies een object", "Choose an object"),
            _ when LogicGraph.IsVariable(source.Kind) => source.Text,
            _ => PortName(wire.Output)
        };
        string description = NodeReference(source) + " · " + detail;
        var jump = Btn(Inspector, "↗  " + description, () => SelectNode(source.Id),
            T("Ga naar de bron", "Go to source") + " · " + description);
        AutomationProperties.SetAutomationId(jump, $"logic-source.{n.Id}.{input}");
        return true;
    }

    private void NumberParameter(LogicNode n, string input, string? caption = null)
    {
        var limits = LogicGraph.Limits(n.Kind, input);
        string label = caption ?? ParameterName(n.Kind, input);
        if (limits.Unit.Length > 0) label += " (" + limits.Unit + ")";
        if (ConnectedInput(n, input, label)) return;
        Number(label, LogicGraph.Number(n, input), value => LogicGraph.SetNumber(n, input, value),
            limits.Min, limits.Max, (n.Id, input));
        if (input == "value" && LogicGraph.IsMotion(n.Kind))
            Label(Inspector, T("Gebruik minstens 0,001 of hoogstens −0,001.",
                "Use at least 0.001 or at most −0.001."));
    }

    private void VariablePicker(LogicNode n)
    {
        var field = Input(T("Naam variabele", "Variable name"), n.Text, name => n.Text = name, 24);
        AutomationProperties.SetAutomationId(field, $"logic-variable.{n.Id}");
        Label(Inspector, T("Begin met a–z. Gebruik maximaal 24 tekens uit a–z, 0–9 en _.",
            "Start with a–z. Use up to 24 characters from a–z, 0–9 and _."));
        var names = Document.Nodes.Where(other => other != n && LogicGraph.IsVariable(other.Kind))
            .Select(other => other.Text).Where(s => s.Length <= 24 && LogicDocument.ValidId(s) && !s.Contains('-'))
            .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
        if (names.Length == 0) return;
        var picker = new ComboBox { Margin = Gap, MaxDropDownHeight = 210, ItemTemplate = (DataTemplate)FindResource("LogicPickerText") };
        var reuse = T("Naam hergebruiken…", "Reuse a name…");
        AutomationProperties.SetName(picker, reuse);
        picker.Items.Add(reuse);
        foreach (var name in names) picker.Items.Add(name);
        picker.SelectedIndex = 1 + Array.IndexOf(names, field.Text);
        picker.ToolTip = reuse;
        picker.SelectionChanged += (_,_) =>
        {
            if (refreshing || busy || picker.SelectedIndex <= 0) return;
            var selectedName = names[picker.SelectedIndex - 1];
            if (field.Text != selectedName) field.Text = selectedName;
        };
        field.TextChanged += (_,_) => picker.SelectedIndex = 1 + Array.IndexOf(names, field.Text);
        Inspector.Children.Add(picker);
    }

    private void TargetPicker(LogicNode n)
    {
        string title = T("Doelobject","Target object");
        if (ConnectedInput(n, "object", title)) return;
        Label(Inspector, title);
        var chooser = new ComboBox { Margin = Gap, MaxDropDownHeight = 250, ItemTemplate = (DataTemplate)FindResource("LogicPickerText") };
        AutomationProperties.SetName(chooser, title);
        AutomationProperties.SetAutomationId(chooser, "logic-target." + n.Id);
        chooser.Items.Add(T("Selecteer een object…","Choose an object…"));
        for (int i = 0; i < Document.Objects.Count; ++i)
            chooser.Items.Add($"#{i+1}  {Document.Objects[i].Name}");
        chooser.SelectedIndex = 1 + Document.Objects.FindIndex(o => o.Id == n.Target);
        chooser.ToolTip = chooser.SelectedItem;
        chooser.SelectionChanged += (_,_) =>
        {
            // Preserve focus on the picker when navigating the list with arrows.
            if (refreshing || busy || chooser.SelectedIndex < 0 || !Document.Nodes.Contains(n)) return;
            string target = Document.Objects.ElementAtOrDefault(chooser.SelectedIndex-1)?.Id ?? "";
            if (target == n.Target) return;
            Remember(Document.Clone());
            n.Target = target;
            chooser.ToolTip = chooser.SelectedItem;
            UpdateCommandState();
            DrawBoard();
        };
        Inspector.Children.Add(chooser);
        if (Document.Objects.Count == 0)
            Btn(Inspector, T("Object plaatsen", "Place object"), () => ChoosePage(TopTab,new RoutedEventArgs()));
    }

    private void ImportModel()
    {
        var dialog = new OpenFileDialog { Filter="GLB|*.glb",CheckFileExists=true };
        if (dialog.ShowDialog(this)!=true) return;
        ImportModelFile(dialog.FileName);
    }

    private void ImportModelFile(string path)
    {
        if (new FileInfo(path).Length>1024*1024)
            throw new InvalidDataException(T("Gebruik een zelfstandig GLB-bestand tot 1 MiB.", "Use a self-contained GLB up to 1 MiB."));
        AddAsset(Path.GetFileNameWithoutExtension(path),File.ReadAllBytes(path));
    }

    internal static byte[] Shape(string name)
    {
        ModelBuilderPart Part(string title, ModelBuilderShape shape, double y, double w, double h, double d, string color)
            => ModelBuilderDocument.Primitive(shape,title,0) with { Translation = new(0,y,0), Scale = new(w,h,d), Hex=color };
        ModelBuilderPart[] parts = name switch
        {
            "beacon" =>
            [
                Part("Foot",ModelBuilderShape.Cylinder,0,1.08,.14,1.08,"#294665"),
                Part("Brass",ModelBuilderShape.Cylinder,.14,.95,.09,.95,"#FBC365"),
                Part("Post",ModelBuilderShape.Cylinder,.23,.49,.87,.49,"#3356A6"),
                Part("Collar",ModelBuilderShape.Cylinder,1.10,.75,.10,.75,"#FBC365"),
                Part("Signal",ModelBuilderShape.Cylinder,1.20,.60,.44,.60,"#5CEACE"),
                Part("Cap",ModelBuilderShape.Cylinder,1.64,.75,.09,.75,"#294665"),
                Part("Pointer",ModelBuilderShape.Wedge,1.73,.65,.26,.56,"#FBC365")
            ],
            "cylinder" => [Part("Cylinder",ModelBuilderShape.Cylinder,0,1,1,1,"#329885")],
            _ => [Part("Box",ModelBuilderShape.Box,0,1,1,1,"#E6A14D")]
        };
        return new ModelBuilderDocument(name,parts).BuildGlb();
    }

    private string ShapeName(string kind) => kind switch
    {
        "beacon"=>T("Baken","Beacon"),"cylinder"=>T("Cilinder","Cylinder"),_=>T("Blok","Box")
    };
    private void AddFirstClick(object sender,RoutedEventArgs e)
    {
        if (page == Page.Network) AddNode(LogicKind.Start); else AddShape("box");
    }

    private void AddShape(string kind, Point? at=null) => AddAsset(ShapeName(kind), Shape(kind), at);
    private void AddAsset(string name, byte[] bytes, Point? at=null)
    {
        if (bytes.Length == 0 || bytes.Length > 1024*1024) throw new InvalidDataException(T("GLB mag maximaal 1 MiB zijn.","GLB must be at most 1 MiB."));
        var same = Document.Assets.FirstOrDefault(p=>p.Value.AsSpan().SequenceEqual(bytes)).Key;
        if (same == null && Document.Assets.Values.Sum(a=>a.Length) + bytes.Length > 8*1024*1024)
            throw new InvalidDataException(T("Gebruik samen maximaal 8 MiB aan modellen.", "Use at most 8 MiB of models in total."));
        var path = same ?? "files/assets/mod/" + NewId("model") + ".glb";
        AddInstance(path,name,at,bytes);
    }

    private void AddInstance(string path, string name, Point? at=null, byte[]? bytes=null) => Edit(() =>
    {
        if (Document.Objects.Count >= 16) throw new InvalidDataException(T("Maximaal 16 objecten.","Up to 16 objects."));
        if (bytes!=null && Document.Assets.TryAdd(path,bytes) && Document.Assets.Count > GuestLibrary.MaxPrivateAssets)
            throw new InvalidDataException(T("Gebruik maximaal 32 modellen.", "Use up to 32 models."));
        var o = new LogicObject { Id=NewId("obj"), Name=NewObjectName(name.Length > 29 ? name[..29] : name), Asset=path };
        o.X = at?.X ?? ((Document.Objects.Count%4)*150-150);
        o.Y = at?.Y ?? (250+(Document.Objects.Count/4)*150);
        Document.Objects.Add(o);
        // Reject unsupported imports and scene budgets before creating undo
        // history. A previewable animated GLB cannot be saved as a static prop.
        LogicAssets.Check(Document, nl);
        selected = o.Id; node = null;
        SetNotice(T("Sleep de plaatsing of koppel rechts een actie.", "Drag this placement or add an action on the right."));
    }, fit: at == null);

    private void Duplicate()
    {
        if (page == Page.Network && ActiveNode is { } n) Edit(()=>
        {
            CheckRoom(1,0);
            var p = FreeNodePosition(n.Kind, new Point(n.X, n.Y + NodeHeight + 36));
            var copy = new LogicNode { Id=NewId("node"), Kind=n.Kind, Target=n.Target, Text=n.Text, Value=n.Value,
                B=n.B, C=n.C, Duration=n.Duration, FixedArea=n.FixedArea, X=p.X, Y=p.Y };
            Document.Nodes.Add(copy);
            node = copy.Id;
        },true);
        else if (page != Page.Network && Thing is { } obj) Edit(()=>
        {
            if (Document.Objects.Count >= 16) throw new InvalidDataException(T("Maximaal 16 objecten.","Up to 16 objects."));
            var copy = new LogicObject { Id=NewId("obj"), Name=NewObjectName(obj.Name),Asset=obj.Asset,
                X=obj.X+(obj.X+125>Limit ? -125:125), Y=obj.Y, Z=obj.Z, Yaw=obj.Yaw };
            Document.Objects.Add(copy);
            LogicAssets.Check(Document, nl);
            selected=copy.Id;
        },true);
    }

    private void RemoveSelected()
    {
        if (page==Page.Network && ActiveNode is { } n) Edit(()=>
        {
            Document.Wires.RemoveAll(w=>w.From==n.Id || w.To==n.Id);
            Document.Nodes.Remove(n);
            node=null;
        });
        else if (page != Page.Network && Thing is { } obj) Edit(()=>
        {
            Document.Objects.Remove(obj);
            Document.DiscardModel(obj.Asset);
            selected=null;
            bool lost = false;
            foreach (var affected in Document.Nodes.Where(n=>n.Target==obj.Id)) { affected.Target=""; lost=true; }
            SetNotice(lost ? T("Selecteer een nieuw doel voor de betrokken knopen of druk op Ctrl+Z.",
                "Select a new target for affected nodes or press Ctrl+Z.") : T("Object verwijderd.", "Object removed."), lost);
        });
    }
}
