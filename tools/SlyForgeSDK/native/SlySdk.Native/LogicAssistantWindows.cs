#if !SLY_REVIEW
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    internal bool AssistantDutch => nl;
    internal object AssistantSelection => new { node = page == Page.Network ? node : null,
        placement = page == Page.Network ? null : selected };
    internal bool AssistantReady => !busy && !refreshing && drag == null && pan == null && port == null &&
        modelGesture == null && inlineEdits.Count == 0 && invalidNumbers.Count == 0;

    internal void ApplyAssistantStep(LogicAssistantDraft step)
    {
        if (step.Vehicle is { } vehicle)
        {
            if (Owner is not MainWindow || !Document.Objects.Any(item => item.Id == step.Id))
                throw new StudioAiException(T("Open dit model in Logic Studio.", "Open this model in Logic Studio."));
            selected = step.Id;
            node = null;
            page = Page.Model;
            Refresh(true);
            DesignVehicle(vehicle);
            return;
        }
        if (step.Operation == "logic.validate")
        {
            if (!Valid()) throw new StudioAiException(Notice.Text);
            return;
        }
        var doc = step.Document;
        var id = step.Id;
        if (step.Operation == "logic.node" && !Document.Nodes.Any(n => n.Id == id))
        {
            var n = doc.Nodes.Single(n => n.Id == id);
            int columns = Center.ActualWidth is > 0 and < 780 ? 2 : 3;
            int index = Document.Nodes.Count;
            var at = FreeNodePosition(n.Kind, new Point(48 + index % columns * 300, 48 + index / columns * 216));
            n.X = at.X;
            n.Y = at.Y;
        }
        Edit(() =>
        {
            Document = doc;
            switch (step.Operation)
            {
                case "logic.project":
                    selected = node = null;
                    advanced = true;
                    break;
                case "logic.hud":
                    selected = node = null;
                    break;
                case "logic.object":
                case "logic.model":
                    selected = id;
                    node = null;
                    page = step.Operation == "logic.model" ? Page.Model : Page.Plan;
                    break;
                case "logic.node" or "logic.connect" or "logic.disconnect":
                    advanced = true;
                    page = Page.Network;
                    node = id;
                    break;
            }
        });
        if (!ReferenceEquals(Document, doc)) throw new StudioAiException(Notice.Text);
        if (step.Operation == "logic.hud")
        {
            var layout = LogicHud.Read(doc.Hud!, nl);
            var item = layout.Items.Single(i => i.Id == id);
            Inspector.Children.Clear();
            InspectorAccent.Visibility = Visibility.Collapsed;
            InspectorTitle.Text = "HUD";
            Label(Inspector, id, true);
            Inspector.Children.Add(HudDesignerWindow.AssistantPreview(layout));
            Label(Inspector, $"{item.X}, {item.Y}   ·   {item.Width} × {item.Height} px   ·   #{item.Color:X8}");
            if (item.Text != "") Label(Inspector, item.Text);
            if (layout.Items.Any(i => i.Text.Contains(LogicHud.Score, StringComparison.Ordinal)))
                Label(Inspector, T("Voorbeeld met score 65.", "Preview at score 65."));
            Btn(Inspector, T("HUD bewerken…", "Edit HUD…"), DesignHud);
            InspectorScroll.ScrollToTop();
        }
        else if (step.Operation != "logic.project")
        {
            Fit();
            if (ActiveNode is { } current && Magnification.ScaleX < .55) FocusCard(current);
        }
        SetNotice(step.Operation switch
        {
            "logic.project" => doc.Name,
            "logic.object" => Thing!.Name + "  ·  " + id,
            "logic.model" => Thing!.Name + "  ·  " + T("Scènemodel zonder besturing", "Scene model without a controller"),
            "logic.hud" => "HUD  ·  " + id,
            "logic.connect" => T("Verbonden", "Connected") + "  ·  " + doc.Wires[^1].From + " → " + id,
            "logic.disconnect" => T("Losgemaakt", "Disconnected") + "  ·  " + id,
            _ => KindName(ActiveNode!.Kind) + "  ·  " + id
        });
    }
}

public partial class HudDesignerWindow
{
    internal bool AssistantLogic => LogicMode && Owner is LogicStudioWindow;
    internal bool AssistantDutch => dutch;
    internal object AssistantSelection => new { hud = selected?.Id };
    internal bool AssistantReady => AssistantLogic && !syncing && !saved && !inSlider && gesture == null &&
        rejectedField == null && !(selected is { Kind: HudKind.Label } label && LabelText.Text != label.Text) &&
        !(IsKeyboardFocusWithin && System.Windows.Input.Keyboard.FocusedElement is TextBox);

    internal void ApplyAssistantStep(LogicAssistantDraft step)
    {
        Layout = LogicHud.Read(step.Document.Hud!, dutch);
        selected = Layout.Items.Single(i => i.Id == step.Id);
        Record();
        SetZoom(0);
    }

    // Show the changed layout alongside the graph. Use its occupied bounds so
    // even a small score panel remains legible on a compact inspector.
    internal static Viewbox AssistantPreview(HudLayout layout)
    {
        var bounds = Rect.Empty;
        foreach (var item in layout.Items) bounds.Union(Bounds(item));
        bounds.Inflate(6, 6);
        var canvas = new Canvas { Width = bounds.Width, Height = bounds.Height, Background = Paint(0x243450FF) };
        foreach (var item in layout.Items)
        {
            var ink = Paint(item.Color);
            var label = item.Kind == HudKind.Button ? new[] { "A", "B", "LB", "RB", "LS" }[(int)item.Action] :
                HudLayout.PreviewLabel(item.Text.Replace(LogicHud.Score, "65", StringComparison.Ordinal));
            bool button = item.Kind == HudKind.Button;
            var part = new Border
            {
                Width = item.Width * (item.Kind == HudKind.Bar ? (item.Text == LogicHud.Score ? 65 : item.Value) / 100d : 1),
                Height = item.Height,
                Background = item.Kind is HudKind.Rectangle or HudKind.Bar ? ink : null,
                BorderBrush = ink, BorderThickness = new Thickness(button ? 1 : 0)
            };
            if (item.Kind is HudKind.Label or HudKind.Button)
                part.Child = new Viewbox { StretchDirection = StretchDirection.DownOnly,
                    HorizontalAlignment = button ? HorizontalAlignment.Center : HorizontalAlignment.Left,
                    Child = new TextBlock { Text = label, Foreground = ink, FontSize = button ? 11 : item.Height * .9,
                        FontWeight = FontWeights.SemiBold } };
            Canvas.SetLeft(part, item.X - bounds.Left);
            Canvas.SetTop(part, item.Y - bounds.Top);
            canvas.Children.Add(part);
        }
        var view = new Viewbox { Child = canvas, MaxHeight = 176, Margin = new Thickness(0, 0, 0, 8) };
        AutomationProperties.SetAutomationId(view, "LogicAssistantHudPreview");
        return view;
    }
}
#endif
