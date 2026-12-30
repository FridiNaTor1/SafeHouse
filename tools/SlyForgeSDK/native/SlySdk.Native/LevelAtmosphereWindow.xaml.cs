using System.IO;
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using World = SlySdk.Native.SafeHouseInstallations.World;
using static SlySdk.Native.LevelAtmosphere;

namespace SlySdk.Native;

internal sealed partial class LevelAtmosphereWindow : Window
{
    private readonly bool dutch, generated, waterBase;
    private readonly World world;
    private readonly byte[]? initial;
    private readonly JsonObject previous;
    private JsonObject draft;
    private bool reset;
    private int page;
    private readonly List<Button> selectors = [];
    private readonly Dictionary<TextBox,string> invalidNumbers = [];
    private readonly Func<byte[]?,Task>? commitEnvironment;
    private bool applying;
    internal byte[]? Result { get; private set; }
    internal bool PlayRequested { get; private set; }
    private string T(string nl,string en) => dutch ? nl : en;

    internal LevelAtmosphereWindow(Window owner,string label,bool nl,World target,byte[]? profile,bool generatedMap,
        bool water,string scope,JsonObject? nativeWater=null,Func<byte[]?,Task>? commit=null,
        SafeHouseInstallations.Installation? previewGame=null,byte[]? map=null,
        System.Windows.Media.Imaging.BitmapSource? cached=null)
    {
        dutch = nl;
        world = target;
        generated = generatedMap;
        waterBase = water;
        initial = profile;
        if (profile != null) SafeHouseNativeWorldProject.ValidateAtmosphere(world,profile);
        previous = profile == null ? Fresh() : JsonNode.Parse(profile)!.AsObject();
        draft = (JsonObject)previous.DeepClone();
        detectedWater = nativeWater;
        commitEnvironment = commit;
        ResetWaterChoices();
        InitializeComponent();
        Owner = owner;
        FontSize = owner.FontSize;
        Width = Math.Max(MinWidth,Math.Min(Width,SystemParameters.WorkArea.Width-24));
        Height = Math.Max(MinHeight,Math.Min(Height,SystemParameters.WorkArea.Height-30));
        Title = T("Water en licht","Water and lighting") + " · " + label;
        PageTitle.Text = Title;
        PageTitle.ToolTip = Title;
        Scope.Text = scope;
        SetUpPreview(previewGame,map,cached);
        foreach (var name in new[] { "Water", T("Licht","Lighting"), T("Lucht","Sky"), T("Mist","Fog") })
        {
            int index = selectors.Count;
            var button = new Button { Content = new TextBlock { Text=name }, Padding = new Thickness(14,4,14,4), Margin = new Thickness(0,0,6,4) };
            AutomationProperties.SetName(button,name);
            button.Click += (_,_) => SelectPage(index);
            selectors.Add(button);
            Tabs.Children.Add(button);
        }
        CancelProfile.Content = T("Annuleren","Cancel");
        ResetProfile.Content = T("Standaardwaarden","Reset to defaults");
        ResetProfile.ToolTip = T("Verwijder dit omgevingsprofiel bij toepassen. Andere levels blijven zoals ze zijn.",
            "Remove this environment profile on Apply. Other levels keep their settings.");
        ApplyProfile.Content = T("Toepassen","Apply");
        PlayProfile.Content = T("Toepassen en spelen (F5)","Apply and play (F5)");
        ApplyProfile.Click += (_,_) => Accept(false);
        PlayProfile.Click += (_,_) => Accept(true);
        ResetProfile.Click += (_,_) => { draft=Fresh(); reset=true; ResetWaterChoices(); SelectPage(page); };
        Closing += (_,e) => { if (applying) e.Cancel=true; };
        PreviewKeyDown += (_,e) =>
        {
            if (e.Key != Key.F5 || Keyboard.Modifiers != ModifierKeys.None) return;
            e.Handled = true;
            if (!e.IsRepeat && PlayProfile.IsEnabled) Accept(true);
        };
        SelectPage(0);
    }

    private JsonObject Fresh() => generated ? Draft(null,waterBase)
        : new JsonObject { ["version"]=1, ["world"]=world.Record };

    private bool Restore => reset && JsonNode.DeepEquals(draft,Fresh());
    private byte[]? Snapshot()
    {
        if (Restore) return null;
        if (JsonNode.DeepEquals(draft,previous)) return initial;
        var bytes = JsonSerializer.SerializeToUtf8Bytes(draft);
        return generated ? Validate(bytes) : SafeHouseNativeWorldProject.ValidateAtmosphere(world,bytes);
    }

    private async void Accept(bool play)
    {
        if (applying || invalidNumbers.Count != 0 || !ApplyProfile.IsEnabled) return;
        try
        {
            var profile=Snapshot();
            if (commitEnvironment!=null)
            {
                applying=true;
                IsEnabled=false;
                Warning.Text=T("Omgeving toepassen…","Applying environment…");
                try { await commitEnvironment(profile); }
                finally { applying=false; IsEnabled=true; }
            }
            Result = profile;
            PlayRequested = play;
            DialogResult = true;
        }
        catch (OperationCanceledException) { if (IsVisible) DialogResult=false; }
        catch (Exception ex) { Warning.Text=ex.Message; }
    }

    private void SelectPage(int selected)
    {
        page = selected;
        for (int i=0; i<selectors.Count; i++)
        {
            var button = selectors[i];
            var caption = (TextBlock)button.Content;
            if (i==page)
            {
                button.Background = new SolidColorBrush(Color.FromRgb(249,194,99));
                caption.Foreground = new SolidColorBrush(Color.FromRgb(22,25,42));
                caption.FontWeight = FontWeights.SemiBold;
            }
            else
            {
                button.ClearValue(BackgroundProperty);
                caption.ClearValue(ForegroundProperty);
                caption.ClearValue(FontWeightProperty);
            }
        }
        Options.Children.Clear();
        invalidNumbers.Clear();
        OptionScroller.ScrollToHome();
        switch (page)
        {
            case 0: WaterPage(); break;
            case 1: LightingPage(); break;
            case 2: SkyPage(); break;
            case 3: FogPage(); break;
        }
        UpdateSample();
    }

    private void UpdateSample()
    {
        string On(string name) => Flag(draft,name) ? T("aan","on") : T("uit","off");
        Summary.Text = $"Water  {On("water")}   ·   {T("Lucht","Sky")}  {On("sky")}\n" +
            $"{T("Maan","Moon")}  {On("moon")}   ·   {T("Mist","Fog")}  {On("fog")}";
        bool valid = Number(draft,"fogFar",16000) > Number(draft,"fogNear",300);
        Tabs.IsEnabled = invalidNumbers.Count==0;
        Warning.Text = invalidNumbers.Count>0 ? invalidNumbers.Values.First()
            : !valid ? T("Zet het einde van de mist verder dan het begin.",
            "Set the fog end farther away than the start.")
            : Restore ? T("Na toepassen gebruikt dit level weer zijn oorspronkelijke omgeving.",
                "Apply to restore this level’s original environment.")
            : initial == null && JsonNode.DeepEquals(draft,previous)
                ? T("Nog geen eigen profiel. Alleen wijzigingen worden opgeslagen.",
                    "No custom profile yet. Only changes are saved.")
            : "";
        ApplyProfile.IsEnabled = PlayProfile.IsEnabled = valid && invalidNumbers.Count==0;
        QueuePreview();
    }

    private void Note(string description)
    {
        Options.Children.Add(new TextBlock { Text=description, TextWrapping=TextWrapping.Wrap, Foreground=(Brush)FindResource("Muted"),
            Margin=new Thickness(0,3,0,9) });
    }

    private CheckBox Toggle(string name,string label)
    {
        var box=new CheckBox { Content=label, IsChecked=Flag(draft,name), Margin=new Thickness(0,7,0,9), FontWeight=FontWeights.SemiBold,
            Tag=name };
        box.Click += (_,_) =>
        {
            draft[name]=box.IsChecked==true;
            UpdateSample();
        };
        Options.Children.Add(box);
        return box;
    }

    private Slider Row(string key,string label,double low,double high,double fallback,double step=0.01,
        string units="",int component=-1,double[]? vector=null,CheckBox? enabled=null)
    {
        var panel=new Grid { Margin=new Thickness(0,2,0,4) };
        panel.ColumnDefinitions.Add(new ColumnDefinition { Width=new GridLength(1.05,GridUnitType.Star) });
        panel.ColumnDefinitions.Add(new ColumnDefinition { Width=new GridLength(1.15,GridUnitType.Star) });
        panel.ColumnDefinitions.Add(new ColumnDefinition { Width=GridLength.Auto,MinWidth=78 });
        var caption=new TextBlock { Text=label+(units.Length>0?" ("+units.Trim()+")":""), VerticalAlignment=VerticalAlignment.Center,TextWrapping=TextWrapping.Wrap,
            Margin=new Thickness(0,0,8,0) };
        var slider=new Slider { Style=(Style)FindResource("LevelSlider"), Minimum=low, Maximum=high, TickFrequency=step, SmallChange=step,
            LargeChange=Math.Max(step,(high-low)/10), IsSnapToTickEnabled=true, VerticalAlignment=VerticalAlignment.Center,
            Margin=new Thickness(0,2,0,2), Tag=component<0 ? key : key+"."+component };
        AutomationProperties.SetName(slider,label);
        double value = component<0 ? Number(draft,key,fallback)
            : draft[key] is JsonArray values ? values[component]!.GetValue<double>() : vector![component];
        slider.Value = value;
        var readout=new TextBox { TextAlignment=TextAlignment.Right, VerticalAlignment=VerticalAlignment.Center,
            Margin=new Thickness(7,0,0,0), Padding=new Thickness(4,2,4,2), MaxLength=18, MinWidth=74 };
        var culture=CultureInfo.GetCultureInfo(dutch?"nl-BE":"en-GB");
        var range=label+" · "+low.ToString(culture)+" – "+high.ToString(culture)+units;
        AutomationProperties.SetName(readout,range);
        readout.ToolTip=range;
        bool editing=false;
        void Display(double n)
        {
            string text=n.ToString("0.######",culture);
            slider.ToolTip=label+" · "+text+units;
            if (editing) return;
            editing=true;
            readout.Text=text;
            editing=false;
            if (invalidNumbers.Remove(readout)) readout.ClearValue(BorderBrushProperty);
        }
        Display(value);
        readout.TextChanged += (_,_) =>
        {
            if (editing) return;
            bool valid=double.TryParse(readout.Text.Trim().Replace(',','.'),NumberStyles.AllowDecimalPoint|NumberStyles.AllowLeadingSign,
                CultureInfo.InvariantCulture,out double n) && double.IsFinite(n) && n>=low && n<=high;
            if (valid)
            {
                if (invalidNumbers.Remove(readout)) readout.ClearValue(BorderBrushProperty);
                editing=true;
                slider.Value=Math.Round(n,6);
                editing=false;
            }
            else
            {
                readout.BorderBrush=Brushes.Salmon;
                invalidNumbers[readout]=range;
            }
            UpdateSample();
        };
        readout.LostKeyboardFocus += (_,_) => { if (!invalidNumbers.ContainsKey(readout)) Display(slider.Value); };
        readout.IsEnabledChanged += (_,_) =>
        {
            if (readout.IsEnabled || !invalidNumbers.ContainsKey(readout)) return;
            Display(slider.Value);
            UpdateSample();
        };
        readout.KeyDown += (_,e) =>
        {
            if (e.Key!=Key.Enter) return;
            e.Handled=true;
            if (!invalidNumbers.ContainsKey(readout)) { Display(slider.Value); readout.SelectAll(); }
        };
        slider.ValueChanged += (_,_) =>
        {
            double n=Math.Round(slider.Value,6);
            if (component<0) draft[key]=n;
            else
            {
                if (draft[key] is not JsonArray array)
                {
                    array=JsonSerializer.SerializeToNode(vector!)!.AsArray();
                    draft[key]=array;
                }
                array[component]=n;
            }
            Display(n);
            UpdateSample();
        };
        if (enabled != null) panel.SetBinding(IsEnabledProperty,new System.Windows.Data.Binding("IsChecked") { Source=enabled });
        Grid.SetColumn(slider,1); Grid.SetColumn(readout,2);
        panel.Children.Add(caption); panel.Children.Add(slider); panel.Children.Add(readout);
        Options.Children.Add(panel);
        return slider;
    }

    private void Colour(string key,string title,double[] rgb,CheckBox enabled)
    {
        var header=new DockPanel { Margin=new Thickness(0,6,0,4) };
        var chip=new Border { Width=32, Height=14, CornerRadius=new CornerRadius(3), Margin=new Thickness(0,0,7,0) };
        var hex=new TextBlock { Foreground=(Brush)FindResource("Muted") };
        DockPanel.SetDock(hex,Dock.Right);
        header.Children.Add(hex);
        header.Children.Add(chip);
        header.Children.Add(new TextBlock { Text=title, FontWeight=FontWeights.SemiBold, TextWrapping=TextWrapping.Wrap });
        var group=new StackPanel();
        group.Children.Add(header);
        Options.Children.Add(group);
        var fallback=Color.FromRgb((byte)Math.Round(rgb[0]*255),(byte)Math.Round(rgb[1]*255),(byte)Math.Round(rgb[2]*255));
        void Swatch()
        {
            var c=Tint(draft,key,fallback);
            chip.Background=new SolidColorBrush(c);
            hex.Text=$"#{c.R:X2}{c.G:X2}{c.B:X2}";
        }
        Swatch();
        var rgbLabels = new[] { T("Rood","Red"), T("Groen","Green"), T("Blauw","Blue") };
        for (int i=0;i<3;i++)
        {
            var slider=Row(key,rgbLabels[i],0,1,rgb[i],.001,component:i,vector:rgb,enabled:enabled);
            AutomationProperties.SetName(slider,title+" · "+rgbLabels[i]);
            slider.ValueChanged+=(_,_)=>Swatch();
        }
    }
}
