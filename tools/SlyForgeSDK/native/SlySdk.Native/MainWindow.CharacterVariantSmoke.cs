using System.IO;
using System.Windows;
namespace SlySdk.Native;
public partial class MainWindow
{
    private async Task SmokeCharacterVariants(string output)
    {
        Width=1280; Height=720;
        Run("language-en");
        var log=Path.Combine(output,"checks.txt");
        File.WriteAllText(log,"");
        void Check(bool ok,string detail) {
            File.AppendAllText(log,$"{(ok ? "PASS" : "FAIL")} {detail}\n");
            if (!ok) throw new InvalidOperationException(detail);
        }
        foreach(var region in new[] {"Europe","USA"}) {
            var game=installedGames.Single(row=>row.Region==region);
            UseInstallation(game); Show("home"); Show("assets");
            var previousSurface = SurfaceTools.Visibility;
            Run("characters"); await AwaitCharacterLibrary();
            Check(SurfaceTools.Visibility == Visibility.Collapsed, "Compact character materials");
            var index = await characterIndexes[game.ManifestPath];
            var sly = index.Where(a=>a.Group=="jt").ToArray();
            var bentley = index.Where(a=>a.Group=="bentley").ToArray();
            Check(index.Length==214 && browser.Count==41,$"{region} {index.Length} sources {browser.Count} tiles");
            Check(sly.Length==36 && sly.All(a=>a.Outfits.Length==6),$"{region} Sly {sly.Length} sources {string.Join(",",sly[0].Outfits)}");
            Check(bentley.Length==34 && bentley.All(a=>a.Outfits.Length==2),$"{region} Bentley {bentley.Length} sources {string.Join(",",bentley[0].Outfits)}");
            void SelectActor(string name) { AssetTiles.SelectedItem=AssetTiles.Items.Cast<BrowserItem>().Single(item=>item.Label==name); }
            void SelectLevel(string world) { CharacterVariantLevel.SelectedItem=CharacterVariantLevel.Items.Cast<CharacterLevel>().Single(level=>level.Source.World==world); }
            void SelectLook(int? id,bool catalog=false) { CharacterVariantOutfit.SelectedItem=CharacterVariantOutfit.Items.Cast<CharacterLook>().Single(look=>look.OutfitId==id && look.Catalog==catalog); }
            async Task<string> Preview(string description) {
                await pendingCharacterPreview;
                var tile=(BrowserItem)AssetTiles.SelectedItem;
                var source=CharacterSource(tile);
                Check(source!=null && CharacterVariantsPanel.IsVisible && SceneVisual.Content?.Bounds.IsEmpty==false && tile.Actor is null,$"{region} {description} {source?.Identity} {CharacterVariantStatus.Text} {(tile.Actor is null ? tile.Value : CharacterSourceMessage.ToolTip)}");
                return tile.Value;
            }
            SelectActor("Sly Cooper");
            await Preview("Sly");
            Check(CharacterVariantLevel.Items.Count==36,$"{region} 36 levels");
            if(region=="Europe") Check(rigPreview is {Skins:>0, Clips.Length:>0},"PAL rigged clips");
            SelectLevel("i_trainer");
            var looks=new HashSet<string>();
            var hashes=new HashSet<string>();
            foreach(int id in new[]{1881,1882,1883,1884,14535,1885}) {
                SelectLook(id);
                var path=await Preview($"look {id}");
                Check(looks.Add(path) && hashes.Add(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(path)))),$"{id} unique cache");
                if(id==1883 || region=="Europe") await Capture(Path.Combine(output,$"{region}-{id}.png"));
            }
            SelectLook(1883);
            Check(looks.Contains(await Preview("pirate reselected")),"Cache hit");
            SelectLevel("v_canal");
            await Preview("v_canal");
            Check(CharacterSource((BrowserItem)AssetTiles.SelectedItem) is {World:"v_canal", OutfitId:1883},"level changed without losing look");
            SelectLevel("i_trainer");
            if(region=="Europe") {
                SelectLook(null,true);
                await Preview("rigged");
                Check(rigPreview is {Skins:>0, Clips.Length:>0},"return to PAL rigged clips");
            }
            SelectActor("Bentley");
            await Preview("Bentley");
            Check(CharacterVariantLevel.Items.Count==34 && CharacterVariantOutfit.SelectedItem is CharacterLook { Catalog:false },"Bentley level pose default");
            await Capture(Path.Combine(output,$"{region}-bentley.png"));
            SelectLevel("i_trainer");
            SelectLook(14502);
            await pendingCharacterPreview;
            Check(CharacterSourcePreview.IsVisible && SceneVisual.Content is null && CharacterSourceMessage.Text.Contains("14502"),$"Bentley record not mistaken for mesh {CharacterSourceMessage.Text}");
            await Capture(Path.Combine(output,$"{region}-record-only.png"));
            SelectLook(null);
            await Preview("Bentley restored after unavailable outfit");
            if(region=="Europe") {
                SelectLook(null,true);
                await Preview("Bentley catalog");
                Check(rigPreview is {Skins:>0},"Bentley rigged");
            }
            if(region=="Europe") {
                SetSurfaceTools(true);
                Run("characters"); await AwaitCharacterLibrary();
                Check(SurfaceTools.Visibility==Visibility.Visible, "Character materials retained");
                SetSurfaceTools(false);
            }
            Show("worlds"); Check(previousSurface==SurfaceTools.Visibility, "Previous materials restored");
            Check(!CharacterVariantsPanel.IsVisible,"No selector on other pages");
        }
    }
}
