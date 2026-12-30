using System.IO;
using System.Windows;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private enum Reaction { None, Turn, Lift, Message }

    private void CheckModel(LogicDocument doc, LogicObject item, byte[] glb, bool added)
    {
        if (glb.Length is < 32 or > 1024 * 1024)
            throw new InvalidDataException(T("Gebruik een model tot 1 MiB. Verklein texturen of geometrie.",
                "Use a model up to 1 MiB. Reduce textures or geometry."));
        if (added)
        {
            if (doc.Objects.Count >= LogicDocument.MaxObjects)
                throw new InvalidDataException(T("Maximaal 16 objecten.", "Up to 16 objects."));
            doc.Objects.Add(item);
        }
        var previous = item.Asset;
        item.Asset = LogicDocument.AssetRoot + NewId("model") + ".glb";
        if (!added) doc.DiscardModel(previous);
        doc.Assets.Add(item.Asset, glb);
        doc.CheckStructure(nl);
    }

    private LogicObject Placement(string name) => new()
    {
        Id = NewId("obj"), Name = NewObjectName(name.Length > 29 ? name[..29] : name),
        X = (Document.Objects.Count % 4) * 150 - 150, Y = 450 + (Document.Objects.Count / 4) * 150
    };

    internal void CheckNewModel(byte[] glb) => CheckModel(Document.Clone(), Placement("Model"), glb, true);

    private void AddAuthoredModel(ModelBuilderDocument model, byte[] glb, bool game, Reaction reaction)
    {
        Edit(() =>
        {
            var item = Placement(model.Name);
            CheckModel(Document, item, glb, true);
            Document.StoreModelSource(item.Asset, model, game, nl);
            if (reaction == Reaction.Lift) AddLift(item);
            else if (reaction != Reaction.None)
            {
                AddRule(item, reaction == Reaction.Turn);
                if (reaction == Reaction.Message) Document.Nodes[^1].Text = T("Object gevonden!", "Object found!");
                else Document.Nodes[^1].Duration = .8;
            }
            selected = item.Id;
            node = null;
            page = Page.Model;
            SetNotice(reaction == Reaction.None
                ? T("Model geplaatst. Kies rechts een actie of bewerk het model.",
                    "Model placed. Choose an action on the right or edit the model.")
                : T("Loop naar het object in F5. Open Logica om de gekoppelde knopen te bewerken.",
                    "Approach the object in F5. Open Logic to edit the connected nodes."));
        }, true);
    }

    private void EditPlacement(LogicObject item)
    {
        if (busy || refreshing || drag != null || Owner is not MainWindow studio || !NumbersReady() || Thing != item) return;
        var source = Document.EditableModel(item, nl);
        var result = studio.BuildLogicModel(this, nl, source, bytes =>
        {
            var test = Document.Clone();
            CheckModel(test, test.Objects.Single(o => o.Id == item.Id), bytes, false);
        });
        if (result is { } model && Thing == item) ReplacePlacement(item, model.Source, model.Glb);
    }

    private void ReplacePlacement(LogicObject item, ModelBuilderDocument model, byte[] glb) => Edit(() =>
    {
        var game = Document.FromGame(item.Asset);
        CheckModel(Document, item, glb, false);
        Document.StoreModelSource(item.Asset, model, game, nl);
        page = Page.Model;
        SetNotice(T("Model bijgewerkt. Andere plaatsingen en verbindingen zijn behouden.",
            "Model updated. Other placements and connections are unchanged."));
    }, true);
}
