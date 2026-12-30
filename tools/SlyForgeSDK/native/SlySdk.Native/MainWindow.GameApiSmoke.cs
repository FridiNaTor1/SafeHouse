using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeGuestApi(string output)
    {
        if (!IsGuestProject || project == null || sourcePath != "src/main.cpp")
            throw new InvalidOperationException("Expected a C++ mod.");
        const string main = "src/main.cpp";
        var kind = GuestBehavior.Kind(project) ?? "hud";
        var file = Path.Combine(output, $"api-{kind}-{settings.Language}");
        var checks = new List<string>();
        var source = CodeEditor.Text;
        var manifest = project.ReadText(GuestWorkspace.Manifest);
        var dirty = modified;
        Window? dialog = null;
        try
        {
            var results = ShowApi();
            var entries = results.Items.Cast<GameApiCatalog.Entry>().ToArray();
            Require(entries.Count(x => x.Abi == "command.1" &&
                    x.Name is "settings.get" or "command.getResult" or "sly_mod_command") == 3,
                "Basic runtime command helpers");
            var items = entries.Where(x => x.Abi != "command.1").ToArray();
            var approach = kind == "coupe" && project.ReadText("include/behavior.h")
                .Contains("#define SLY_VEHICLE_APPROACH 1", StringComparison.Ordinal);
            var garage = items.Where(entry => entry.Permission == GuestLibrary.MenuPermission).ToArray();
            Require(garage.Length == (kind == "coupe" ? 6 : 0), "Garage helpers follow ui.menu");
            var typedFrames = kind != "hud" && project.ReadText("include/behavior.h")
                .Contains("#define SLY_BEHAVIOR_PANEL 1", StringComparison.Ordinal);
            var poses = items.Where(entry => GameApiCatalog.IsPoseHelper(entry.Name)).ToArray();
            Require(poses.Length == (kind == "hud" ? 0 : 5), "Rigid model helpers require a behavior.2 registration");
            var frames = items.Where(entry => entry.Name.StartsWith("behavior::", StringComparison.Ordinal)).ToArray();
            Require(frames.Length == (typedFrames ? 2 : 0), "Frame helpers require the compatible behavior.2 header");
            var vehicle = items.Where(entry => entry.Name.StartsWith("vehicle::", StringComparison.Ordinal)).ToArray();
            var panel = items.Where(x => x.Permission == GuestLibrary.PanelPermission).ToArray();
            var objects = items.Where(x => x.Name is "supportsObject" or "supportsDeck").ToArray();
            Require(panel.Length == (typedFrames ? 7 : 0) && panel.All(x => x.Example.Contains("submitFrame(panel)")),
                "Panel helpers require a compatible header and hud.panel");
            Require(objects.Length == (typedFrames && kind == "coupe" ? 2 : 0)
                && objects.All(x => x.Example.Contains("DefineObject") && x.Details.Contains("<sly/frames.h>")),
                "Test World helpers require a vehicle and typed frames");
            Require(vehicle.Length == (kind == "coupe" ? (approach ? 5 : 4) : 0)
                && vehicle.All(entry => entry.Permission == "behavior.vehicle" &&
                    entry.Example.Contains(entry.Name == "vehicle::knockOutGuard" && typedFrames ? "submitFrame(reply)" : "sly_mod_submit_frame"))
                && !items.Any(entry => entry.Permission is GuestLibrary.UiDrawPermission or GuestLibrary.UiInputPermission),
                "Vehicle controls follow behavior.vehicle and HUD menus require their own permissions");
            var extra = kind switch { "jetpack" => new[] { "supportsMotion", "StyleResult::polygon" },
                "coupe" => ["supportsMotion"], _ => ["hud::clear"] };
            Require(items.Count(x => x.Alias == "sly::log" && x.Permission == "runtime.basic"
                && x.Example.Contains("sly::log(SLY_LOG_INFO")) == 1, "Diagnostics use the basic runtime grant");
            Require(extra.All(name => items.Count(item => item.Name == name) == 1)
                && items.Length == (approach ? 8 : 7) + garage.Length + vehicle.Length + frames.Length + poses.Length
                    + objects.Length + panel.Length + extra.Length && items.Count(entry => entry.Callback) == 4
                && items.All(entry => entry.Area == GameApiCatalog.Language.Guest)
                && Find<ComboBox>("GameApiLanguage").SelectedIndex == 0, "Declared entries including optional event and vehicle helper");
            var groups = Find<ComboBox>("GameApiGroup");
            Require(groups.Items.Count > 1, "Grouped API entries");
            groups.SelectedIndex = 1;
            Require(results.Items.Count > 0 && results.Items.Count < entries.Length, "Selected category narrows results");
            groups.SelectedIndex = 0;
            var behavior = kind != "hud";
            var symbol = behavior ? "sly_mod_read_frame" : "sly_hud_set_message";
            var entry = items.Single(x => x.Name == symbol);
            results.SelectedItem = entry;
            if (behavior)
            {
                var prefix = kind == "jetpack" ? "Ability" : "Vehicle";
                Require(items.Single(x => x.Name == "supportsMotion").Example.Contains(
                    kind == "coupe" ? "out.action |=" : "out.actions |="), "Motion example uses the correct role field");
                var part = kind == "coupe" ? "model_body::node_rear_deck" : "model_attachment::node_jetpack_caps";
                var action = kind == "coupe" ? "out.action |=" : "out.actions |=";
                var poseCalls = poses.Where(x => x.Name != "supportsParts").ToArray();
                Require(poses.All(x => x.Abi == "behavior.2" && x.Permission == entry.Permission && x.Details.Contains("<sly/pose.h>"))
                    && poses.Single(x => x.Name == "supportsParts").Example.Contains(action + " DefineParts")
                    && poseCalls.All(x => x.Example.Contains(part) && x.Example.Contains(typedFrames ? "submitFrame(" : "sly_mod_submit_frame(")),
                    "Role-specific pose declaration, naming and frame submission");
                var hinge = poses.Single(x => x.Name == "PoseResult::hinge");
                results.SelectedItem = hinge;
                results.ScrollIntoView(hinge);
                Require(hinge.Matches("ModelPose hinge") && !Find<Button>("GameApiInsert").IsVisible, "Hinge help is searchable and cannot add a second reply");
                await Screenshot(file + "-pose.png");
                results.SelectedItem = entry;
                results.ScrollIntoView(entry);
                // Exercise both earlier private headers without altering the live project.
                var old = project.Snapshot();
                var api = GameApiCatalog.Create(true).ToArray();
                var oldHeader = old.ReadText("include/behavior.h").Replace("#define SLY_BEHAVIOR_PANEL 1", "");
                old.SetText("include/behavior.h", oldHeader);
                var olderItems = GameApiCatalog.ForMod(old, api, true);
                Require(olderItems.Count(x => GameApiCatalog.IsPoseHelper(x.Name)) == 5
                    && olderItems.Where(x => GameApiCatalog.IsPoseHelper(x.Name) && x.Name != "supportsParts")
                        .All(x => x.Example.Contains("sly_mod_submit_frame(") && !x.Details.Contains("frames.h")),
                    "Earlier Register headers keep raw pose submissions");
                old.SetText("include/behavior.h", oldHeader.Replace("Register", "NoRegistration"));
                var earliest = GameApiCatalog.ForMod(old, api, true);
                Require(!earliest.Any(x => GameApiCatalog.IsPoseHelper(x.Name) || x.Name.StartsWith("vehicle::", StringComparison.Ordinal))
                    && earliest.Any(x => x.Name == "sly_mod_read_frame")
                    && !earliest.Single(x => x.Name == "sly_mod_submit_frame").Example.Contains("MotionProfile"),
                    "Pre-registration headers keep raw behavior calls without pose helpers");
                if (typedFrames)
                {
                    var read = frames.Single(x => x.Name == "behavior::readFrame");
                    var reply = frames.Single(x => x.Name == "behavior::submitFrame");
                    Require(frames.All(x => x.Permission == entry.Permission && x.Abi == "behavior.2" && x.Details.Contains("<sly/frames.h>"))
                        && read.Example.Contains(prefix + "Frame") && read.Example.Contains("readFrame(frame)")
                        && reply.Example.Contains(prefix + "Result") && reply.Example.Contains("submitFrame(result)")
                        && reply.Example.Contains(kind == "coupe" ? "Placement" : "Eligibility"), "Typed frame examples follow the selected role");
                    results.SelectedItem = reply;
                    Require(!Find<Button>("GameApiInsert").IsVisible, "Do not insert a second reply into the callback");
                    await Screenshot(file + "-frames.png");
                    results.SelectedItem = entry;
                }
                Require(entry.Example.Contains(prefix + "Frame") && entry.Permission == "behavior." + GuestBehavior.Role(kind,true)
                    && items.Single(x => x.Name == "sly_mod_submit_frame").Example.Contains(prefix + "Result")
                    && items.Single(x => x.Name == "sly_mod_submit_frame").Example.Contains("PanelResult")
                    && !Find<Button>("GameApiInsert").IsVisible, "Typed frame, panel and result, protected callback");
                var submit = items.Single(x => x.Name == "sly_mod_submit_frame");
                Require(items.Any(x => x.Name == "setApproach" && x.Example.Contains("AllowDoor")) ==
                    approach,
                    "Approach follows the vehicle project header");
                Require(submit.Matches("MotionProfile DefineMotion") && submit.Example.Contains("MotionResult")
                    && submit.Example.Contains("motion.swing") == (kind == "coupe")
                    && submit.Example.Contains("motion.lowerCm") == (kind == "jetpack"), "Role-specific camera profile");
                Require(submit.Matches("ui.menu MenuLayout") == (kind == "coupe")
                    && submit.Example.Contains("MenuResult") == (kind == "coupe"), "Menu API only for vehicle grants");
                if (kind == "coupe")
                {
                    Require(submit.Example.Contains("frame.flags") && submit.Example.Contains("<sly/menu.h>"), "Vehicle menu example");
                    results.SelectedItem = submit;
                    await Screenshot(file + "-menu.png");
                    var car = garage.Single(x => x.Name == "garage::car");
                    Require(car.Matches("GarageProfile ui.menu") && car.Example.Contains(typedFrames ? "submitFrame(card)" : "sly_mod_submit_frame(&card, sizeof card)")
                        && garage.Single(x => x.Name == "supportsGarage").Example.Contains("DefineGarage")
                        && garage.Single(x => x.Name == "garage::icon").Example.Contains("Shape::Bike")
                        && garage.Single(x => x.Name == "GarageResult::polygon").Example.Contains("card.polygon"),
                        "Card negotiation, ready-made car and custom polygon examples");
                    results.SelectedItem = car;
                    await Screenshot(file + "-garage.png");
                    results.SelectedItem = entry;
                }
            }
            else Require(entry.Matches("sly::hud::message") && Find<Button>("GameApiInsert").IsEnabled, "HUD alias and blank update");
            await Screenshot(file + ".png");
            Click("GameApiOpenSource");
            Require(sourcePath == (behavior ? main : "src/message.cpp")
                && CodeEditor.Text.AsSpan(CodeEditor.CaretOffset).StartsWith(behavior ? symbol : "sly::hud::message"),
                "Project source navigation");

            results = ShowApi();
            var filter = Find<ComboBox>("GameApiLanguage");
            filter.SelectedIndex = 1;
            Require(results.Items.Cast<GameApiCatalog.Entry>().All(x => x.Area is not GameApiCatalog.Language.Cpp
                and not GameApiCatalog.Language.Planned), "No implicit engine or roadmap");
            if (typedFrames)
            {
                Click("GameApiLibraries");
                Find<TextBox>("GameApiSearch").Text = "object.h DeckResult";
                Require(results.Items.Cast<GameApiCatalog.Entry>().Any(x => x.Source == "GuestSDK/include/sly/object.h") == (kind == "coupe")
                    && (kind != "coupe" || results.SelectedItem is GameApiCatalog.Entry { Name: "object.h" }),
                    "Deck header is scoped to the vehicle role and takes priority over an include");
                Find<TextBox>("GameApiSearch").Text = "pose.h MaxPosedParts";
                Require(results.SelectedItem is GameApiCatalog.Entry { Source: "GuestSDK/include/sly/pose.h" }
                    && Find<TextEditor>("GameApiHeader").IsReadOnly && !Find<Button>("GameApiInsert").IsVisible,
                    "Search the SDK pose declaration in Libraries");
                Find<TextBox>("GameApiSearch").Text = "frames.h submitFrame";
                Require(results.SelectedItem is GameApiCatalog.Entry { Source: "GuestSDK/include/sly/frames.h" }
                    && Find<TextEditor>("GameApiHeader").IsReadOnly && !Find<Button>("GameApiInsert").IsVisible,
                    "Search the typed frame SDK header in Libraries");
                Find<TextBox>("GameApiSearch").Clear();
            }
            if (!behavior)
            {
                Click("GameApiLibraries");
                Find<TextBox>("GameApiSearch").Text = "SLY_E_INVALID_ARGUMENT";
                Require(results.SelectedItem is GameApiCatalog.Entry { Name: "sdk.h" }
                    && Find<TextEditor>("GameApiHeader").IsReadOnly && !Find<Button>("GameApiInsert").IsVisible,
                    "Search the SDK header without inserting unrequested calls");
                await Screenshot(file + "-sdk.png");
                Find<TextBox>("GameApiSearch").Text = "message.hpp";
                Require(results.SelectedItem is GameApiCatalog.Entry { Source: "include/message.hpp" }
                    && !Find<Button>("GameApiInsert").IsEnabled, "Read project header and avoid duplicate includes");
                Find<TextBox>("GameApiSearch").Text = "message.hpp show_message";
                Require(Find<TextEditor>("GameApiHeader").SelectedText == "show_message", "Search a project declaration");
                await Screenshot(file + "-header.png");
                Click("GameApiOpenSource");
                Require(sourcePath == "include/message.hpp" && CodeEditor.Text.AsSpan(CodeEditor.CaretOffset).StartsWith("show_message"),
                    "Header navigation to matching declaration");
                OpenText(main);
                const string include = "#include \"message.hpp\"";
                CodeEditor.Document.Remove(source.IndexOf(include, StringComparison.Ordinal), include.Length);
                var withoutHeader = CodeEditor.Text;
                results = ShowApi();
                Click("GameApiLibraries");
                Find<TextBox>("GameApiSearch").Text = "message.hpp";
                Click("GameApiInsert");
                Require(CodeEditor.Text.Contains(include), "Add the missing project include");
                Run("undo");
                Require(CodeEditor.Text == withoutHeader, "Include insertion is one undo step");
                Run("undo");
                Require(CodeEditor.Text == source, "Original include restored");
                results = ShowApi();
                filter = Find<ComboBox>("GameApiLanguage");
                Find<TextBox>("GameApiSearch").Text = "sly_hud_set_message";
                var references = Find<ComboBox>("GameApiLocations");
                Require(references.Items.Count >= 2, "All message calls including clear");
                references.SelectedIndex = references.Items.Count - 1;
                Click("GameApiOpenSource");
                Require(sourcePath == main && CodeEditor.Text.AsSpan(CodeEditor.CaretOffset).StartsWith("sly::hud::clear"),
                    "Jump to secondary reference");
                results = ShowApi();
                filter = Find<ComboBox>("GameApiLanguage");
            }
            filter.SelectedItem = "SDK · IPC";
            var transport = results.Items.Cast<GameApiCatalog.Entry>().ToArray();
            Require(transport.Length == 28 && transport.All(x => x.Area == GameApiCatalog.Language.Dev)
                && transport.Single(x => x.Name == "runtime.getProfile") is { Permission: "dev.profile" } profiler
                && profiler.Source.Contains("Profiler") && profiler.Example == "SlyForge.Cli.exe profile <pid>"
                && transport.Count(x => x.Permission == "dev.events" && x.Name.StartsWith("events.")) == 3
                && transport.Single(x => x.Name == "package.reload").Source.StartsWith("Live test")
                && transport.Count(x => x.Permission == "dev.camera") == 2
                && !Find<Button>("GameApiInsert").IsVisible && !Find<Button>("GameApiOpenSource").IsVisible,
                "Developer transport separate from guest imports");
            Require(!filter.Items.Contains("Roadmap") && transport.Count(x=>x.Permission=="developer.debug")==7
                && transport.Count(x=>x.Permission=="developer.trusted")==3, "Only available developer functions");
            filter.SelectedItem = "SDK · CLI";
            Require(results.Items.Count==6 && results.Items.Cast<GameApiCatalog.Entry>().All(e=>e.Area==GameApiCatalog.Language.Cli)
                && !Find<Button>("GameApiInsert").IsVisible, "Do not insert CLI commands into C++");
            filter.SelectedIndex = 0;
            results.SelectedItem = results.Items.Cast<GameApiCatalog.Entry>().Single(x => x.Name == "sly_mod_update");
            Click("GameApiOpenSource");
            Require(sourcePath == main && CodeEditor.Text.AsSpan(CodeEditor.CaretOffset).StartsWith("sly_mod_update("),
                "Callback navigation");
            results = ShowApi();
            Find<TextBox>("GameApiSearch").Text = "SLY_EVENT";
            Require(results.Items.Count == 1, "Event alias");
            await Screenshot(file + "-event.png");
            Click("GameApiInsert");
            Require(CodeEditor.Text.Contains("SLY_EVENT(unsigned") && CodeEditor.Text.Contains("SLY_WORLD_UNLOADING")
                && (behavior || CodeEditor.Text.Contains("World ready")), "File-scope event callback");
            results = ShowApi();
            Find<TextBox>("GameApiSearch").Text = "SLY_EVENT";
            Require(!Find<Button>("GameApiInsert").IsEnabled, "Prevent duplicate callback");
            Click("GameApiOpenSource");
            Require(CodeEditor.Text.AsSpan(CodeEditor.CaretOffset).StartsWith("SLY_EVENT("), "Event navigation");
            Run("undo");
            Require(CodeEditor.Text == source, "Event insertion is one undo step");
            if (!behavior)
            {
                results = ShowApi();
                results.SelectedItem = results.Items.Cast<GameApiCatalog.Entry>().Single(x => x.Name == symbol);
                Click("GameApiInsert");
                Require(CodeEditor.Text.Contains("sly::hud::message(") && EmptyGuestUpdate() == null, "HUD insertion protected against duplicates");
                Run("undo");
                Require(CodeEditor.Text == source, "HUD insertion is one undo step");
                OpenText(GuestWorkspace.Manifest);
                var drawing = JsonNode.Parse(manifest)!.AsObject();
                drawing["permissions"]!.AsArray().Add(GuestLibrary.UiDrawPermission);
                CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, drawing.ToJsonString());
                OpenText(main);
                results = ShowApi();
                var drawEntries = results.Items.Cast<GameApiCatalog.Entry>().ToArray();
                Require(drawEntries.Count(x => x.Permission == GuestLibrary.UiDrawPermission) == 15
                    && drawEntries.Any(x=>x.Name=="ui.show" && !CanInsertGuestUpdate(x))
                    && !drawEntries.Any(x=>x.Name is "ui.setText" or "ui.focus")
                    && drawEntries.Single(x => x.Name == "ui::submit").Example.ReplaceLineEndings() == GameApiCatalog.UiDrawExample.ReplaceLineEndings()
                    && !drawEntries.Any(x => x.Permission == GuestLibrary.UiInputPermission),
                    "Draw-only HUD exposes the canvas without input calls");
                dialog!.Close();
                OpenText(GuestWorkspace.Manifest);
                drawing["permissions"]!.AsArray().Add(GuestLibrary.UiInputPermission);
                var levelDoc = JsonNode.Parse(manifest)!.AsObject();
                foreach(var permission in new[]{"player.read","entity.read","level.write","physics.write"})
                    levelDoc["permissions"]!.AsArray().Add(permission);
                CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, levelDoc.ToJsonString());
                OpenText(main);
                results = ShowApi();
                var allowed = results.Items.Cast<GameApiCatalog.Entry>().ToArray();
                Require(allowed.Any(e=>e.Name=="level.loadZone") && !allowed.Any(e=>e.Name=="level.enter"),
                    "Compound permissions require every matching permission");
                dialog!.Close();
                OpenText(GuestWorkspace.Manifest);
                levelDoc["permissions"]!.AsArray().Add("player.write");
                CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, levelDoc.ToJsonString());
                OpenText(main);
                results = ShowApi();
                var movement = results.Items.Cast<GameApiCatalog.Entry>().Single(e=>e.Name=="level.enter");
                Require(movement.Alias=="sly::level::enter" && movement.Details.Contains("<sly/level.h>") &&
                    !movement.Details.Contains("behavior.h"),"Standalone level include and function");
                Find<TextBox>("GameApiSearch").Text = "sly::level::enter";
                results.SelectedItem=movement;
                await Screenshot(file+"-level.png");
                dialog!.Close();
                OpenText(GuestWorkspace.Manifest);
                CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, drawing.ToJsonString());
                OpenText(main);
                results = ShowApi();
                var inputEntries = results.Items.Cast<GameApiCatalog.Entry>().Where(x => x.Permission == GuestLibrary.UiInputPermission).ToArray();
                Require(inputEntries.Length == 2 && inputEntries.Single(x => x.Name == "ui::input").Example.ReplaceLineEndings() == GameApiCatalog.UiInputExample.ReplaceLineEndings(),
                    "Interactive HUD exposes the input sample and import");
                results.SelectedItem = inputEntries.Single(x => x.Name == "ui::input");
                await Screenshot(file + "-ui.png");
                Click("GameApiInsert");
                Require(CodeEditor.Text.Contains("#include <sly/ui.h>") && CodeEditor.Text.Contains("ui::input(pad)")
                    && CodeEditor.Text.Contains("ui::submit(menu)"), "Insert menu with SDK header");
                Run("undo");
                Require(CodeEditor.Text == source, "Menu and header undo together");
                OpenText(GuestWorkspace.Manifest);
                var doc = JsonNode.Parse(manifest)!.AsObject();
                doc["dependencies"] = new JsonArray(new JsonObject { ["id"] = "weather" }, new JsonObject { ["id"] = "altitude" });
                foreach (var right in new[] { "world.read", "player.read", "entity.read", "camera.read", "camera.write", "services.provide", "services.call.altitude", "services.call.weather" })
                    doc["permissions"]!.AsArray().Add(right);
                CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, doc.ToJsonString());
                OpenText(main);
                CodeEditor.Document.Insert(0, "// SLY_SERVICE(unsigned x, int y) { return y; }\n");
                CodeEditor.AppendText("\n" + GuestDependenciesWindow.ProviderCode + "\n");
                var withService = CodeEditor.Text;
                results = ShowApi();
                Require(results.Items.Cast<GameApiCatalog.Entry>().Count(x=>x.Abi!="command.1") == 20
                    && results.Items.Cast<GameApiCatalog.Entry>().Any(x=>x.Name=="camera.setView" && x.Alias=="sly::camera::setView")
                    && results.Items.Cast<GameApiCatalog.Entry>().Single(x => x.Alias == "sly::entity::state").Permission == "entity.read"
                    && results.Items.Cast<GameApiCatalog.Entry>().Single(x => x.Alias == "sly::log").Permission == "runtime.basic"
                    && results.Items.Cast<GameApiCatalog.Entry>().Any(x => x.Alias == "sly::currentWorld")
                    && results.Items.Cast<GameApiCatalog.Entry>().Count(x => x.Permission == "camera.write") == 6
                    && results.Items.Cast<GameApiCatalog.Entry>().Single(x => x.Alias == "sly::player::entity").Permission == "player.read",
                    "Unsaved world, player, entity and service requests");
                Find<TextBox>("GameApiSearch").Text = "sly::camera::setFov camera.write";
                Require(results.Items.Count == 1 && Find<Button>("GameApiInsert").IsEnabled, "Camera permission and alias");
                Click("GameApiInsert");
                Require(CodeEditor.Text.Contains("sly::camera::acquire(cameraLease)") && CodeEditor.Text.Contains("sly::camera::setFov(cameraLease"),
                    "Camera example gets its own lease");
                Run("undo");
                Require(CodeEditor.Text == withService, "Camera insertion is one undo step");
                results = ShowApi();
                Find<TextBox>("GameApiSearch").Text = "sly::entity::position";
                Require(results.Items.Count == 1 && Find<Button>("GameApiInsert").IsEnabled, "Position alias and explicit player access");
                Click("GameApiInsert");
                Require(CodeEditor.Text.Contains("sly::player::entity(entity)") && CodeEditor.Text.Contains("sly::entity::position(entity, position)"),
                    "Position example obtains the current player");
                Run("undo");
                Require(CodeEditor.Text == withService, "Position insertion is one undo step");
                results = ShowApi();
                Find<TextBox>("GameApiSearch").Text = "sly::call weather";
                Require(results.Items.Count == 1 && Find<TextEditor>("GameApiExample").Text.Contains("\"weather\""),
                    "Exact provider example");
                await Screenshot(file + "-service.png");
                Click("GameApiInsert");
                Require(CodeEditor.Text.Contains("sly::call(\"weather\""), "Call insertion");
                results = ShowApi();
                Find<TextBox>("GameApiSearch").Text = "sly::call altitude";
                Require(!Find<Button>("GameApiOpenSource").IsEnabled && !Find<Button>("GameApiInsert").IsEnabled,
                    "No false provider match or overwrite");
                Find<TextBox>("GameApiSearch").Text = "sly::call weather";
                Click("GameApiOpenSource");
                Require(CodeEditor.Text.AsSpan(CodeEditor.CaretOffset).StartsWith("sly::call"), "Jump to matching call");
                Run("undo");
                Require(CodeEditor.Text == withService, "Call insertion is one undo step");
                results = ShowApi();
                Find<TextBox>("GameApiSearch").Text = "SLY_SERVICE";
                Click("GameApiOpenSource");
                Require(CodeEditor.CaretOffset == CodeEditor.Text.LastIndexOf("SLY_SERVICE", StringComparison.Ordinal),
                    "Provider callback skips comment");
                OpenText(GuestWorkspace.Manifest);
                CodeEditor.Document.Insert(0, "{");
                results = ShowApi();
                Require(results.Items.Count == 0 && !Find<Button>("GameApiInsert").IsVisible, "Invalid manifest fails closed");
            }
        }
        finally
        {
            if (dialog?.IsVisible == true) dialog.Close();
            Restore(GuestWorkspace.Manifest, manifest);
            Restore(main, source);
            modified = dirty;
        }
        File.WriteAllLines(file + "-pass.txt", checks);

        void Restore(string path, string original)
        {
            OpenText(path);
            if (CodeEditor.Text != original) CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, original);
        }

        ListBox ShowApi()
        {
            dialog = CreateGameApiBrowser();
            dialog.Width = kind == "coupe" ? 660 : 860;
            dialog.Height = kind == "coupe" ? 470 : 620;
            dialog.Show();
            dialog.UpdateLayout();
            return Find<ListBox>("GameApiResults");
        }

        TControl Find<TControl>(string id) where TControl : FrameworkElement
        {
            return Locate(dialog!) ?? throw new InvalidOperationException(id);
            TControl? Locate(DependencyObject node)
            {
                if (node is TControl typed && AutomationProperties.GetAutomationId(typed) == id) return typed;
                for (int i = 0; i < VisualTreeHelper.GetChildrenCount(node); i++)
                    if (Locate(VisualTreeHelper.GetChild(node, i)) is { } child) return child;
                return null;
            }
        }

        void Click(string id)
        {
            var button = Find<Button>(id);
            if (!button.IsEnabled || !button.IsVisible) throw new InvalidOperationException("Unavailable action " + id);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException(step);
            checks.Add("PASS " + step);
        }

        async Task Screenshot(string path)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var view = (Border)dialog!.Content;
            view.UpdateLayout();
            foreach (string id in new[] { "GameApiInsert", "GameApiOpenSource", "GameApiCopy" })
            {
                var button = Find<Button>(id);
                if (!button.IsVisible) continue;
                var bounds = button.TransformToAncestor(view).TransformBounds(new Rect(button.RenderSize));
                if (bounds.Left < -1 || bounds.Right > view.ActualWidth + 1 || bounds.Bottom > view.ActualHeight + 1
                    || VisualTreeHelper.GetClip(button) != null) throw new InvalidOperationException($"Clipped API action {id}.");
            }
            var dpi = VisualTreeHelper.GetDpi(view);
            var image = new RenderTargetBitmap((int)(view.ActualWidth * dpi.DpiScaleX), (int)(view.ActualHeight * dpi.DpiScaleY),
                dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            image.Render(view);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(image));
            using var stream = File.Create(path);
            png.Save(stream);
        }
    }
}
