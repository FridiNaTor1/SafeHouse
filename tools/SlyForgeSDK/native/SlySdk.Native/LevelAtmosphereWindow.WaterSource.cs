using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

internal sealed partial class LevelAtmosphereWindow
{
    private static readonly string[] PlacementKeys = ["waterOid","waterGroup","waterCenter","waterHalfSize","waterAreas"];
    private readonly JsonObject? detectedWater;
    private JsonObject? linkedPlacement;
    private JsonObject manualPlacement = new();
    private bool useLinkedWater;
    private JsonNode? suggestedFlow;

    private static bool IsLinked(JsonObject data) =>
        (data["waterOid"]?.GetValue<int>()??0)>0 || (data["waterGroup"]?.GetValue<int>()??-1)>=0 ||
        data["waterAreas"] is JsonArray { Count:>0 };

    private static JsonObject Placement(JsonObject source)
    {
        var result=new JsonObject();
        foreach (var key in PlacementKeys)
            if (source[key] is { } value) result[key]=value.DeepClone();
        return result;
    }

    private void ResetWaterChoices()
    {
        bool saved=IsLinked(draft);
        linkedPlacement=saved ? Placement(draft) : detectedWater==null ? null : Placement(detectedWater);
        manualPlacement=saved ? new JsonObject() : Placement(draft);
        useLinkedWater=saved || (linkedPlacement!=null && manualPlacement.Count==0 && !LevelAtmosphere.Flag(draft,"water"));
        suggestedFlow=null;
    }

    private bool WaterSourcePicker(CheckBox water)
    {
        if (generated || linkedPlacement==null) return IsLinked(draft);
        var choice=new ComboBox { Margin=new Thickness(0,0,0,8), Tag="water-source" };
        AutomationProperties.SetName(choice,T("Watervlak","Water placement"));
        choice.Items.Add(T("Bestaand water","Existing water"));
        choice.Items.Add(T("Nieuw vlak op positie","New plane at position"));
        choice.SelectedIndex=useLinkedWater?0:1;
        Options.Children.Add(choice);
        choice.SelectionChanged+=(_,_) =>
        {
            if (choice.SelectedIndex<0) return;
            useLinkedWater=choice.SelectedIndex==0;
            if (water.IsChecked==true) ApplyWaterChoice();
            SelectPage(0);
        };
        water.Click+=(_,_) =>
        {
            if (water.IsChecked==true && IsLinked(draft)!=useLinkedWater)
            {
                ApplyWaterChoice();
                SelectPage(0);
            }
        };
        return useLinkedWater;
    }

    private void ApplyWaterChoice()
    {
        if (linkedPlacement==null || IsLinked(draft)==useLinkedWater) return;
        if (!IsLinked(draft)) manualPlacement=Placement(draft);
        foreach (var key in PlacementKeys) draft.Remove(key);
        foreach (var (key,value) in useLinkedWater ? linkedPlacement : manualPlacement)
            draft[key]=value!.DeepClone();
        if (useLinkedWater && !draft.ContainsKey("waterFlow") && detectedWater?["waterFlow"] is { } flow)
        {
            draft["waterFlow"]=flow.DeepClone();
            suggestedFlow=flow.DeepClone();
        }
        else if (!useLinkedWater && suggestedFlow!=null && JsonNode.DeepEquals(suggestedFlow,draft["waterFlow"]))
        {
            draft.Remove("waterFlow");
            suggestedFlow=null;
        }
    }

    private string WaterSummary()
    {
        var source=linkedPlacement ?? draft;
        var heights=new List<double>();
        if (source["waterAreas"] is JsonArray { Count:>0 } areas)
        {
            for (int i=2;i<areas.Count;i+=5) heights.Add(areas[i]!.GetValue<double>());
        }
        else heights.Add(source["waterCenter"]?[2]?.GetValue<double>() ?? 0);
        string coordinate(double n) => n.ToString("0.##",System.Globalization.CultureInfo.GetCultureInfo(dutch?"nl-BE":"en-GB"));
        string range=coordinate(heights.Min());
        if (heights.Max()!=heights.Min()) range+=" … "+coordinate(heights.Max());
        var count=heights.Count==1 ? T("1 watervlak","1 water surface") :
            T($"{heights.Count} watervlakken",$"{heights.Count} water surfaces");
        return count+" · "+range+T(" cm. Elk vlak behoudt zijn eigen hoogte. Kleur en golven gelden voor alle vlakken.",
            " cm. Each surface keeps its height. Colour and waves apply to all surfaces.");
    }
}
