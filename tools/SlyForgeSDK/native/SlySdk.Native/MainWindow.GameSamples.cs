using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using Vehicle = SlySdk.Native.SafeHouseVehicleLibrary.Vehicle;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record GameExample(ExampleCard Card, ObjectSamples.Spec? Sample = null,
        Vehicle? Vehicle = null, GadgetSamples.Sample? Gadget = null, GadgetSamples.FixedGadget? Fixed = null,
        BundledSample? Bundled = null);

    // Read only the published snapshot. A sample's loose files belong to the SDK installation.
    private sealed record BundledSample(string Folder, string Title, string RequestedEdition)
    {
        // Prefer a single editable project. Old SDKs may still contain per-edition snapshots.
        internal bool Unified { get; } = File.Exists(Path.Combine(AppContext.BaseDirectory, "Samples", Folder, Title + ".slyn"));
        internal string Edition => Unified ? "PAL + USA" : RequestedEdition;
        internal string[] Regions => Unified ? ["Europe", "USA"] : [RequestedEdition == "PAL" ? "Europe" : "USA"];
        internal string Id => Folder == "jetpack" ? "outback-survey-jetpack" : Folder;
        internal string Source => Path.Combine(AppContext.BaseDirectory, "Samples", Folder, Unified ? "" : RequestedEdition, Title + ".slyn");
        internal string CopyFolder => Unified ? Title : Title + " - " + RequestedEdition;
        internal string Key => $"mod.{Folder}." + (Unified ? "all" : RequestedEdition);
        internal string Kind => Folder == "pip-vs-cinder" ? "npc-arena" : Folder is "jetpack" or "npc-arena" ? Folder : "coupe";

        internal ProjectArchive Read()
        {
            var snapshot = ProjectArchive.Load(Source);
            if (!GuestWorkspace.IsGuest(snapshot) || !snapshot.Regions.Order(StringComparer.Ordinal).SequenceEqual(Regions) ||
                snapshot.Manifest["id"]?.ToString() != Id || !snapshot.Entries.ContainsKey(GuestWorkspace.CppMain) ||
                (Kind == "npc-arena" ? !snapshot.Entries.ContainsKey("files/assets/mod/pip.glb")
                    || !snapshot.Entries.ContainsKey("files/assets/mod/cinder.glb")
                    || (Folder == "pip-vs-cinder" && !snapshot.Entries.ContainsKey("files/assets/mod/ring.glb")
                        && !snapshot.Entries.ContainsKey("files/assets/mod/sly-arena-v1.glb"))
                    : GuestBehavior.Kind(snapshot) != Kind || !GuestBehavior.Extended(snapshot)))
                throw new InvalidDataException($"Invalid SlyForge sample: {Title} ({Edition}).");
            return snapshot;
        }

        internal string CopyTo(string parent) => GuestWorkspace.CreateRecovered(Read(),
            Path.Combine(parent, CopyFolder, Title + ".slyn"));
    }

    private IEnumerable<(BundledSample Sample, string Description, string Step, string Result)> BundledStarters(string? region) =>
        BundledChoices(region).DistinctBy(entry => entry.Sample.Key).Where(entry => File.Exists(entry.Sample.Source));

    private IEnumerable<(BundledSample Sample, string Description, string Step, string Result)> BundledChoices(string? region)
    {
        foreach (var edition in new[] { "PAL", "USA" })
        {
            if (region != null && region != (edition == "PAL" ? "Europe" : "USA")) continue;
            yield return (new("canal-coupe", "Canal Coupe", edition),
                T("Stel de besturing van de sportwagen af.", "Tune the sports car’s steering."),
                T("Verhoog turnSeconds in src/main.cpp van .16f naar .28f.",
                  "Increase turnSeconds in src/main.cpp from .16f to .28f."),
                T("De wielen draaien geleidelijker naar de maximale stuuruitslag.",
                  "The wheels take longer to reach full steering lock."));
            yield return (new("canal-taxi", "Canal Taxi", edition),
                T("Geef de taxi een eigen plek in de garage.", "Give the taxi its own garage category."),
                T("Wijzig in src/main.cpp bij GarageProfile de categorie ‘Cars’ in ‘Taxi’.",
                  "In src/main.cpp, change ‘Cars’ to ‘Taxi’ under GarageProfile."),
                T("De garage toont de taxi onder ‘Taxi’. Open de garage met L3 + R3.",
                  "Open the garage with L3 + R3 to find the car under ‘Taxi’."));
            yield return (new("npc-arena", "NPC Arena", edition),
                T("Pip vecht automatisch. Pas zijn gedrag en de drie baasfasen aan.",
                  "Pip fights automatically. Edit his behaviour and three boss phases."),
                T("Open src/main.cpp en wijzig de snelheid van companion of een van de drie fasen in phases.",
                  "Open src/main.cpp and edit companion speed or one of the three entries in phases."),
                ShortcutTip("Start met F5. L1 roept Pip terug of stuurt hem weer naar Cinder. Kies Pip vs Cinder om zelf te vechten.",
                  "Start with F5. L1 recalls Pip or sends him back to Cinder. Choose Pip vs Cinder to fight yourself."));
            yield return (new("pip-vs-cinder", "Pip vs Cinder", edition),
                T("Bestuur Pip en win drie rondes tegen Cinder.", "Control Pip and win three rounds against Cinder."),
                T("Verhoog in include/duel.h de eerste wachttijd van 1.05f naar 1.35f.",
                  "Change the first windup in include/duel.h from 1.05f to 1.35f."),
                ShortcutTip("Start met F5. Houd L3 ingedrukt en tik op L1. Ontwijk met R1 en sla met Kruis.",
                  "Start with F5. Hold L3 and tap L1. Dodge with R1 and counter with Cross."));
            yield return (new("jetpack", "Survey Jetpack", edition),
                T("Pas de brandstof en koeling van de jetpack aan.", "Adjust jetpack fuel and cooling."),
                T("Zet refuelInAir in src/main.cpp op true. Bouw de mod en open Testwereld.",
                  "Set refuelInAir to true in src/main.cpp. Build the mod and open Test World."),
                T("Laat L1 tijdens de vlucht los om brandstof bij te vullen.",
                  "Release L1 in flight to refuel."));
        }
    }

    private bool gameExamplesOpen;
    private async void OpenGameSamples(string? sampleKey = null)
    {
        if (gameExamplesOpen) return;
        gameExamplesOpen = true;
        try
        {
            var game = activeInstallation;
            using var cancel = new CancellationTokenSource();
            var view = new GameExamplesView(this, game, cancel.Token);
            var browser = view.Browser;
            if (sampleKey != null) view.SelectStarter(sampleKey);
            browser.Loaded += async (_, _) => await view.Load();
            browser.Closed += (_, _) => cancel.Cancel();
            if (browser.ShowDialog() != true || view.Selected is not { } item) return;
            if (game != activeInstallation) throw new InvalidOperationException(T(
                "De editie is gewijzigd. Open de bibliotheek opnieuw.", "The edition changed. Reopen the library."));
            if (item.Bundled is { } sample)
            {
                var location = new OpenFolderDialog
                {
                    Title = T($"Kies waar SlyForge de map ‘{sample.CopyFolder}’ maakt",
                              $"Choose where to create the ‘{sample.CopyFolder}’ folder")
                };
                if (location.ShowDialog(this) != true) return;
                if (Path.Exists(Path.Combine(location.FolderName, sample.CopyFolder)))
                    throw new IOException(T($"‘{sample.CopyFolder}’ bestaat al. Kies een andere bovenliggende map.",
                        $"‘{sample.CopyFolder}’ already exists. Choose a different parent folder."));
                if (!ConfirmClose() || !LeavePlatformMode()) return;
                Open(sample.CopyTo(location.FolderName));
                return;
            }
            if (view.SeaAi is bool ai)
            {
                await PlaytestAsync(testWorld:true, originalWorld:true, seaTrialAi:ai,
                    seaActor:ai && item.Vehicle?.Oid != 44092 ? item.Vehicle?.Oid : null);
                return;
            }
            if (view.ViewLevel && item.Vehicle is { } source && game != null)
            {
                OpenWorldSelection(game.Worlds.Single(w => w.Record == source.WorldRecord && w.Code == source.World), preferEditor:true);
                return;
            }
            if (view.Observer && game != null)
            {
                var observer = ObserverProject(item,game.Region);
                var choose = new OpenFolderDialog { Title=T("Kies de bovenliggende map", "Choose a parent folder") };
                if (choose.ShowDialog(this) != true) return;
                var id = observer.Manifest["id"]!.ToString();
                if (!ConfirmClose() || !LeavePlatformMode()) return;
                Open(GuestWorkspace.CreateRecovered(observer,Path.Combine(choose.FolderName,id,id+".slyn")));
                return;
            }
            if (item.Gadget is { } gadget) { await OpenGadgetSample(gadget); return; }
            if (item.Sample is not { } spec) return;
            bool linked = VehicleModelEdits.Supports(item.Vehicle);
            var picker = new SaveFileDialog { Filter = "SlyForge C++|*.slyn", FileName = (linked ? item.Vehicle!.Group : spec.Title) + ".slyn",
                AddExtension = true, DefaultExt = ".slyn", Title = T(
                    "Kies een naam. SlyForge maakt een eigen submap.", "Choose a name. SlyForge creates a new subfolder.") };
            if (picker.ShowDialog(this) != true) return;
            var file = Path.GetFullPath(picker.FileName);
            string name = Path.GetFileNameWithoutExtension(file);
            var target = Path.Combine(Path.GetDirectoryName(file)!,name,Path.GetFileName(file));
            if (!ConfirmClose() || !LeavePlatformMode()) return;
            var p = MakeObjectSample(spec, name, item.Vehicle);
            Open(GuestWorkspace.CreateRecovered(p, target));
            if (linked && projectPath == target) OpenLocalVehicleModel();
        }
        catch (Exception issue)
        {
            LogBuild(issue.Message,OutputLevel.Error);
            MessageBox.Show(this,issue.Message,T("Spelvoorbeelden","Game samples"),MessageBoxButton.OK,MessageBoxImage.Warning);
        }
        finally { gameExamplesOpen = false; }
    }

    private static ProjectArchive ObserverProject(GameExample entry, string region)
    {
        if (entry.Gadget is { } s)
            return GadgetCodeSamples.Create(s.Id,s.Name,s.Use,region,Environment.UserName);
        if (entry.Fixed is { } f)
            return GadgetCodeSamples.Create(f.Id,f.Name,f.Use,region,Environment.UserName);
        throw new InvalidOperationException("Choose a gadget first.");
    }

    private static ProjectArchive MakeObjectSample(ObjectSamples.Spec spec, string name, Vehicle? reference)
    {
        var p = ObjectSamples.Create(spec, name, Environment.UserName);
        if (reference != null)
        {
            SafeHouseVehicleLibrary.Store(p,reference);
            if (VehicleModelEdits.Supports(reference))
            {
                VehicleModelEdits.Link(p);
                p.SetText("src/main.cpp", "// Model Builder + F5: linked game model and your local edits.\n" +
                    (spec.Road ? "// Edit driving and interaction here. Open the garage to spawn the vehicle.\n" :
                        "// Change the controls here and the automatic route in src/pilot.cpp.\n") +
                    "// Share the .sly3mod. Mod Library resolves the model from the same game edition.\n" +
                    "// The actuator code below animates the standalone fallback only.\n" + p.ReadText("src/main.cpp"));
            }
            // The chosen reference belongs to this edition. Never reuse an OID in another release.
            p.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray(reference.Region);
            p.SetText("include/source_vehicle.h", SafeHouseVehicleLibrary.ReferenceHeader(reference));
            p.SetText("src/main.cpp", "#include \"source_vehicle.h\"\n" + p.ReadText("src/main.cpp"));
        }
        return p;
    }

    // The local catalog loads after the self-contained projects have been displayed.
    // Close cancels native extraction, stale results cannot replace a different selection.
    private sealed class GameExamplesView
    {
        private readonly MainWindow host;
        private readonly Game? game;
        private readonly CancellationToken token;
        private readonly Dictionary<string, GameExample> items = [];
        internal readonly BeginnerExamplesWindow Browser;
        internal bool ViewLevel {get; private set;}
        internal bool Observer {get; private set;}
        internal bool? SeaAi {get; private set;}
        internal GameExample? Selected => Browser.Examples.SelectedItem is ExampleCard card ? items.GetValueOrDefault(card.Key) : null;
        private string T(string nl, string en) => host.T(nl, en);
        private Geometry Icon(string key) => (Geometry)host.FindResource(key);
        private Geometry GroupIcon(string group) => Icon(group switch
        {
            "Gadgets" => "BuildIcon",
            "C++ objects" or "C++-objecten" => "MeshIcon",
            "C++ mods" or "C++-mods" => "BuildIcon",
            "Ships" or "Schepen" or "Pirate ships" or "Piratenschepen" => "WaterIcon",
            "Dogfight planes" or "Gevechtsvliegtuigen" or "RC" => "MeshIcon",
            _ => "MoveIcon"
        });
        private string Create => T("Project maken","Create project");
        private string Edition => game?.Region == "Europe" ? "PAL" : game?.Region ?? "";
        private ExampleCard[] Cards => items.Values.Select(x => x.Card).ToArray();
        private int previewVersion;
        private CancellationTokenSource? pendingModel;
        internal Task PreviewReady { get; private set; } = Task.CompletedTask;

        internal void SelectStarter(string key)
        {
            if (!items.TryGetValue(key, out var item)) return;
            Browser.Examples.SelectedItem = item.Card;
            Browser.Examples.ScrollIntoView(item.Card);
        }

        internal GameExamplesView(MainWindow host, Game? game, CancellationToken token)
        {
            this.host = host;
            this.game = game;
            this.token = token;
            foreach (var spec in ObjectSamples.All)
            {
                var info = T("Modelbouwer opent dit model. Zoek actuator en wijzig de vorm of het draaipunt.",
                    "Model Builder opens this model. Find actuator and change its shape or pivot.");
                var test = spec.Kind switch
                {
                    "ability" => T("Testwereld · houd de actie voor L1 ingedrukt om te stijgen.",
                                     "Test World · hold the action mapped to L1 to climb."),
                    "ship" => host.ShortcutTip("F5 · vlakke waterproef. Stuur links of rechts, geef gas met Kruis en vaar achteruit met Vierkant.",
                                "F5 · flat water test. Steer left or right, use Cross for forward and Square for reverse."),
                    "biplane" or "rc-helicopter" => host.ShortcutTip("F5 · Kruis en Vierkant sturen de snelheid. R2 en L2 regelen de hoogte. Stuur links of rechts.",
                        "F5 · Cross and Square control speed. R2 and L2 change height. Steer left or right."),
                    _ => T("Testwereld · open de garage, plaats het voertuig en stap in. Kruis en Vierkant regelen de snelheid.",
                        "Test World · open the garage, place the vehicle and get in. Cross and Square control speed.")
                };
                var card = new ExampleCard("object." + spec.Kind, spec.Title, T("C++-objecten","C++ objects"),
                    Icon(spec.Kind=="ship" ? "WaterIcon" : spec.Ability ? "BuildIcon" : "MeshIcon"),"C++ · GLB",
                    T("Ingebouwd","Built-in"), "C++ · WASM   /   " + T(spec.PartNl, spec.Part),
                    T(spec.SummaryNl, spec.Summary), info + "\n\nsrc/main.cpp  →  src/object_control.cpp  →  include/model_parts.hpp",
                    test, T("Zelfstandig .slyn-project. Voor de speltest heb je PAL of USA nodig.",
                      "Standalone .slyn project. Playtesting needs PAL or USA."), Create, true, null);
                items.Add(card.Key,new(card, spec));
            }
            foreach (var (sample, description, step, result) in host.BundledStarters(game?.Region))
                AddBundled(sample, description, step, result);
            Browser = new BeginnerExamplesWindow(host,host.T,Cards,GroupIcon)
            {
                Title = T("Spelvoorbeelden","Game samples") + (game == null ? "" : "  ·  " + Edition)
            };
            Browser.Footer.Text = game == null
                ? T("Kies op Start spelbestanden voor de originele catalogus.", "Link game files on Start for the original catalog.")
                : T("Spelcatalogus laden…","Loading game catalog…");
            Browser.Examples.SelectionChanged += (_,_) => ShowSelection();
            double previousX=0;
            var area = Browser.PreviewArea;
            area.MouseLeftButtonDown += (_,args) => { previousX=args.GetPosition(area).X; area.CaptureMouse(); };
            area.MouseLeftButtonUp += (_,_) => area.ReleaseMouseCapture();
            area.MouseMove += (_,args) =>
            {
                if (!area.IsMouseCaptured || Browser.PreviewModel.Tag is not AxisAngleRotation3D angle) return;
                double x = args.GetPosition(area).X;
                angle.Angle += (x-previousX)*.8;
                previousX=x;
            };
            ShowSelection();
        }

        private void AddBundled(BundledSample sample, string description, string step, string result)
        {
            var edition = sample.Edition;
            var title = game == null && !sample.Unified ? $"{sample.Title} · {edition}" : sample.Title;
            var card = new ExampleCard(sample.Key, title, T("C++-mods", "C++ mods"),
                Icon(sample.Kind == "jetpack" ? "BuildIcon" : "MeshIcon"), "C++ · WASM", edition,
                $"{edition}   /   C++   /   {sample.Id}", description, step, result,
                sample.Unified ? T("Test met PAL of USA. Eén project en pakket voor beide edities. De kopie behoudt de mod-ID.",
                  "Test with PAL or USA. One project and package for both editions. The copy keeps the original mod ID.")
                : T($"Voor de speltest heb je {edition} nodig. De kopie behoudt de mod-ID.",
                  $"Playtesting requires {edition}. The copy keeps the original mod ID."),
                T("Kopie maken", "Create copy"), true, null);
            items.Add(card.Key, new(card, Bundled: sample));
        }

        internal async Task Load()
        {
            if (game == null) return;
            var errors = new List<string>();
            var catalog = GadgetSamples.ReadCatalogAsync(game, token);
            try
            {
                var vehicles = await Task.Run(() => SafeHouseVehicleLibrary.Read(game, token),token);
                if (token.IsCancellationRequested) return;
                foreach (var v in vehicles.OrderBy(v=>v.Kind).ThenBy(v=>v.World).ThenBy(v=>v.Oid)) AddVehicle(v);
                Browser.SetCards(Cards,GroupIcon);
            }
            catch (Exception ex) { if (!token.IsCancellationRequested) errors.Add(ex.Message); }
            try
            {
                var result = await catalog;
                if (token.IsCancellationRequested) return;
                foreach (var s in result.Samples.OrderBy(x=>x.Actor).ThenBy(x=>x.Id))
                {
                    var c = new ExampleCard("gadget."+s.Id, T(s.NameNl,s.Name), "Gadgets", Icon("BuildIcon"),
                        s.Actor, Edition, $"{s.Actor}   /   {Edition}   /   #{s.Id}",
                        T(s.SummaryNl,s.Summary),
                        T("Pas de waarden aan in de gadgeteditor. In scripts/Runtime.lua staat de melding voor het laden van het level.",
                          "Edit the values in the gadget editor. scripts/Runtime.lua contains the level-start message."),
                        T("De oorspronkelijke besturing blijft actief. Exporteer een eigen pakket met de nieuwe waarden.",
                          "The original controls remain active. Export a package with the new values."),
                        T("Spelinstellingen en Lua. De originele gadgetcode blijft in het spel.",
                          "Settings and Lua. The original gadget logic stays in the game."), Create, true, null);
                    items.Add(c.Key,new(c,Gadget:s));
                }
                foreach (var f in result.Fixed)
                {
                    var c = new ExampleCard("fixed."+f.Id, T(f.NameNl,f.Name), "Gadgets", Icon("BuildIcon"), f.Actor, Edition,
                        $"{f.Actor}   /   {Edition}   /   #{f.Id}", T("Vaste spelgadget","Fixed game gadget"),
                        T("Bekijk Lift Fan bij C++-objecten voor een eigen actie.", "Try Lift Fan under C++ objects for a custom action."),
                        T("Deze waarden zijn vast.", "These values are fixed."), T("Alleen bekijken", "Reference only"),
                        T("Vaste waarden", "Fixed values"),false,null);
                    items.Add(c.Key,new(c,Fixed:f));
                }
                Browser.SetCards(Cards,GroupIcon);
            }
            catch (Exception ex) { if (!token.IsCancellationRequested) errors.Add(ex.Message); }
            if (token.IsCancellationRequested) return;
            Browser.Footer.Text = errors.Count == 0 ? T("Kies een voorbeeld of zoek op naam, level of ID.",
                "Choose a sample or search by name, level or ID.") : T("Een deel van de catalogus ontbreekt.", "Some catalog entries are unavailable.");
            Browser.Footer.ToolTip = string.Join("\n",errors);
            foreach (string error in errors) host.LogBuild(error,OutputLevel.Warning);
        }

        private void AddVehicle(Vehicle v)
        {
            var spec = ObjectSamples.All.SingleOrDefault(x=>x.Kind == (v.Kind=="raft" ? "ship" : v.Kind));
            bool ship = v.Kind is "ship" or "raft";
            var group = ship ? T("Schepen","Ships") : v.Kind is "biplane" or "rc-helicopter"
                ? T("Luchtvaart","Aircraft") : T("Voertuigen","Vehicles");
            string control = v.Control switch
            {
                "player" => T("Speler","Player"), "ai" => "AI", "script" => "Script",
                _ => T("Sjabloon","Template")
            };
            var title = v.Kind switch
            {
                "rc-car" => T("RC-auto","RC car"), "dump-truck" => T("Outback-truck","Outback truck"),
                "rc-helicopter" => T("RC-helikopter","RC helicopter"), "biplane" => T("Dubbeldekker","Biplane"),
                "raft" => T("Vlot","Raft"), _ => T("Schip","Ship")
            };
            string detail = $"{v.Group} · #{v.Oid}  /  {v.World}  /  {Edition}";
            if (VehicleModelEdits.Supports(v))
            {
                group = v.Kind switch {
                    "ship" => T("Piratenschepen","Pirate ships"),
                    "biplane" => T("Gevechtsvliegtuigen","Dogfight planes"),
                    "rc-car" or "rc-helicopter" => "RC", _ => group
                };
                title = v.Group switch
                {
                    "c_rccar" => T("Bentleys RC-auto","Bentley's RC car"),
                    "rc_chopper" => T("RC-helikopter","RC helicopter"),
                    "p_boat_hero" => T("Spelersschip","Player ship"),
                    "p_boat_galleon_medium" => T("Middelgroot galjoen","Medium galleon"),
                    "p_boat_galleon_small_battle" => T("Klein galjoen","Small galleon"),
                    "h_biplane_hero_multi" => T("Spelersvliegtuig","Player biplane"),
                    "h_biplane_enemy" => T("AI-vliegtuig","AI biplane"),
                    _ => title
                };
                var card = new ExampleCard($"vehicle.{v.WorldRecord}.{v.GroupIndex}.{v.Oid}", title, group,
                    GroupIcon(group), control, Edition, detail,
                    T("Origineel uit je eigen installatie. Sleep om te draaien.",
                      "Original from your installation. Drag to rotate."),
                    host.ShortcutTip("Open het model, kies een onderdeel en bewaar je wijzigingen. Test met F5.",
                      "Open the model, select a part and save your changes. Press F5 to test."),
                    spec?.Road == true ? T("Pas het rijden aan in src/main.cpp. Open de garage om het voertuig te plaatsen.",
                      "Edit driving in src/main.cpp. Open the garage to spawn your vehicle.") :
                    T("Pas de besturing aan in src/main.cpp en de automatische route in src/pilot.cpp.",
                      "Edit controls in src/main.cpp and the automatic route in src/pilot.cpp."),
                    T("Open de .sly3mod in Modbibliotheek met dezelfde speleditie om je wijzigingen te zien.",
                      "Open the .sly3mod in Mod Library with the same game edition to see your edits."),
                    T("Spelmodel bewerken", "Edit game model"), true, v.World);
                items.Add(card.Key,new(card,spec,v));
                return;
            }
            var c = new ExampleCard($"vehicle.{v.WorldRecord}.{v.GroupIndex}.{v.Oid}", title + " · " + v.Group,
                group, GroupIcon(group), control, Edition, detail,
                T($"Originele groep {v.GroupIndex} · klasse 0x{v.ClassId:X2} · {v.Placements.Length} mogelijke startposities.",
                  $"Original group {v.GroupIndex} · class 0x{v.ClassId:X2} · {v.Placements.Length} possible starting positions."),
                T("Bekijk het origineel of maak een eigen variant. include/source_vehicle.h bevat het objectnummer en de groep van deze editie.",
                  "Inspect the original or start your own variant. include/source_vehicle.h records this edition's object and group IDs."),
                T($"Je bewerkt {spec?.Title} in C++ en de modelbouwer. De originele besturing en AI blijven bij het spel.",
                  $"You edit {spec?.Title} in C++ and Model Builder. Original controls and AI stay in the game."),
                T("Het voorbeeld gebruikt een eigen model. De spelbestanden blijven lokaal.",
                  "The sample uses its own model. The game files stay local."),
                T("Eigen variant maken","Create variant"),spec!=null,v.World);
            items.Add(c.Key,new(c,spec,v));
        }

        private void ShowSelection()
        {
            int version = ++previewVersion;
            pendingModel?.Cancel();
            pendingModel?.Dispose();
            pendingModel = null;
            PreviewReady = Task.CompletedTask;
            Browser.SampleActions.Children.Clear();
            Browser.PreviewArea.Visibility = Browser.SampleNotice.Visibility = Visibility.Collapsed;
            Browser.PreviewModel.Children.Clear();
            if (Selected is not { } entry) return;
            if (entry.Bundled is { } sample)
            {
                try
                {
                    var model = sample.Kind == "npc-arena" ? "files/assets/mod/pip.glb" :
                        GuestBehavior.Assets(sample.Kind, sample.Id, extended: true)
                            .Single(name => name.EndsWith(".glb", StringComparison.Ordinal));
                    Preview(sample.Read().Entries[model], false);
                }
                catch (Exception ex) { Notice(ex.Message); }
                return;
            }
            if (entry.Gadget != null || entry.Fixed != null)
            {
                Action(T("C++-project maken", "Create C++ observer"), () => { Observer=true; Browser.DialogResult=true; });
                Notice(T("C++ leest met toestemming of dit item beschikbaar is. Bij actieve gadgets kun je ook reageren op de gekoppelde actie. Het oorspronkelijke effect blijft behouden.",
                    "With permission, C++ reads whether the item is available. For slot gadgets you can also react to accepted actions. Original effects stay in the game."));
            }
            if (entry.Vehicle is { } source && game != null)
            {
                if (source.CanExtractModel)
                {
                    if (VehicleModelEdits.Supports(source))
                    {
                        pendingModel = CancellationTokenSource.CreateLinkedTokenSource(token);
                        PreviewReady = LoadOriginal(source, version, pendingModel.Token);
                    }
                    else Action(T("Toon origineel","View original"), async () => await LoadOriginal(source,version,token));
                }
                Action(T("Open level","Open level"),()=>{ ViewLevel=true; Browser.DialogResult=true;});
                if (source.World == "p_at_sea" && source.Oid == 44092)
                {
                    Action(T("Zeilproef","Sea trial"),()=>{ SeaAi=false; Browser.DialogResult=true;});
                    Action(T("Met AI","With AI"),()=>{ SeaAi=true; Browser.DialogResult=true;});
                }
            }
            if (entry.Vehicle is { World:"p_at_sea", GroupIndex:61 or 210 })
                Action(T("Tegen deze AI","Sail against this AI"),()=>{ SeaAi=true; Browser.DialogResult=true;});
            if (!VehicleModelEdits.Supports(entry.Vehicle) && entry.Sample is { } spec)
            {
                try
                {
                    var doc = SampleObjectModels.Create(spec.Kind,spec.Title);
                    Preview(doc.BuildGlb(),false);
                    if (entry.Vehicle is { World:"p_at_sea", Oid:44092 })
                        Notice(T("Zeil met L2 en R2 (standaard 2 en 3). Open de kaart met Kruis of de spatiebalk.",
                            "Steer with L2 and R2 (default keys 2 and 3). Open the map with Cross or Space."));
                    else if (spec.Free)
                        Notice(T($"{spec.Title} \u00b7 {doc.Parts.Length} delen. Druk in de test op Driehoek voor de route uit src/pilot.cpp.",
                            $"{spec.Title} \u00b7 {doc.Parts.Length} parts. In the test, press Triangle for the route in src/pilot.cpp."));
                    else Notice(T($"{spec.Title} · {doc.Parts.Length} bewerkbare delen · sleep om te draaien",
                        $"{spec.Title} · {doc.Parts.Length} editable parts · drag to rotate"));
                }
                catch(Exception ex) { Notice(ex.Message); }
            }

            Button Action(string text, Action action)
            {
                var button = new Button{Content=text,Margin=new Thickness(0,7,6,0)};
                button.Click += (_,_)=>action();
                Browser.SampleActions.Children.Add(button);
                return button;
            }
        }

        private async Task LoadOriginal(Vehicle source, int version, CancellationToken stop)
        {
            Notice(T("Spelmodel laden\u2026","Loading game model\u2026"));
            try
            {
                // Debounce keyboard browsing. Neither a late response nor a closed window may steal the preview.
                await Task.Delay(130,stop);
                var model = await SafeHouseVehicleLibrary.ExtractModelAsync(game!,source,GameModelCache,stop);
                var bytes = await File.ReadAllBytesAsync(model.Path,stop);
                if (version != previewVersion || stop.IsCancellationRequested) return;
                Preview(bytes,true);
                Notice(T($"Origineel \u00b7 {model.Parts.Length} meshes \u00b7 {source.World}",
                         $"Original \u00b7 {model.Parts.Length} meshes \u00b7 {source.World}"));
            }
            catch (Exception ex) when (stop.IsCancellationRequested || version != previewVersion) { _ = ex; }
            catch (Exception ex) { Notice(ex.Message); }
        }

        private void Notice(string value)
        {
            Browser.SampleNotice.Text = value;
            Browser.SampleNotice.Visibility = Visibility.Visible;
        }
        private void Preview(byte[] glb,bool local)
        {
            var view = Browser.PreviewModel;
            var model = new Model3DGroup();
            foreach(var part in GltfModels.Read(glb))
            {
                var material = new DiffuseMaterial(CreateSurfaceBrush(part));
                model.Children.Add(new GeometryModel3D(part.Geometry,material){BackMaterial=material});
            }
            var b = model.Bounds;
            if (b.IsEmpty) throw new InvalidDataException("This model has no drawable parts.");
            var center = new Point3D(b.X+b.SizeX*.5,b.Y+b.SizeY*.5,b.Z+b.SizeZ*.5);
            double distance = Math.Max(.05,new Vector3D(b.SizeX,b.SizeY,b.SizeZ).Length);
            var turn = new AxisAngleRotation3D(new Vector3D(0,1,0),local ? 0 : 20);
            var scene = new Model3DGroup();
            model.Transform = new RotateTransform3D(turn,center);
            scene.Children.Add(model);
            scene.Children.Add(new AmbientLight(Color.FromRgb(161,170,195)));
            scene.Children.Add(new DirectionalLight(Colors.Wheat,new Vector3D(-3,-6,-3)));
            var eye = new Vector3D(-1,.52,1);
            eye.Normalize();
            view.Camera = new OrthographicCamera(center+eye*(distance*2),-eye,new Vector3D(0,1,0),distance*2.35)
                { NearPlaneDistance=.001, FarPlaneDistance=distance*5 };
            view.Children.Clear();
            view.Children.Add(new ModelVisual3D{Content=scene});
            Browser.PreviewArea.Visibility = Visibility.Visible;
            view.Tag = turn;
        }
    }
}
