using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow
{
    private void InitEnvironment()
    {
        foreach (var panel in new[] { EditTools,ViewTools })
        {
            var button = new Button
            {
                Content=T("Water en licht…","Water and lighting…"),
                ToolTip=T("Stel water, licht, lucht en mist in voor deze kaart.",
                    "Adjust water, lighting, sky and fog for this map."),
                Margin=new Thickness(panel==ViewTools?10:5,0,0,4)
            };
            button.Click += (_,_) => EditEnvironment();
            panel.Children.Add(button);
        }
    }

    internal SafeHouseInstallations.Installation? PreviewGame { get; set; }

    private void EditEnvironment()
    {
        EndStroke();
        var dialog = new LevelAtmosphereWindow(this,levelName,dutch,LevelAtmosphere.World,environment,true,
            design.Base=="water",T("Deze kaart · PAL en USA. Opslaan bewaart de omgeving in je project en in de levelexport.",
                "This map · PAL and USA. Save keeps the environment in the project and exported level."),
            previewGame: PreviewGame, map: design.Encode());
        if (dialog.ShowDialog()!=true) return;
        ApplyEnvironment(dialog.Result);
        if (dialog.PlayRequested) TestLevel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
    }

    private void ApplyEnvironment(byte[]? profile)
    {
        if (LevelAtmosphere.Same(environment,profile)) return;
        var before = new Edit(design.Encode(),environment);
        environment = profile==null ? null : LevelAtmosphere.Validate(profile);
        Remember(before);
        Status(T("Water en licht bijgewerkt. Bewaar met Ctrl+S of speel met F5.",
            "Updated water and lighting. Save with Ctrl+S or play with F5."));
    }
}
