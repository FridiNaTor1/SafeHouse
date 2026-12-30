using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed partial class LevelAtmosphereWindow
{
    private void WaterPage()
    {
        var water=Toggle("water",T("Water weergeven","Show water"));
        bool linked=WaterSourcePicker(water);
        if (linked)
            Note(WaterSummary());
        else if (generated)
            Note(T("Het land ligt op 0 cm. Met een negatieve hoogte blijft het water onder de kade.",
                "The ground is at 0 cm. A negative height keeps the water below the quay."));
        else
            Note(T("Het water gebruikt een vlak op de opgegeven wereldpositie in cm. Voor een bestaand waterobject kun je ook de 3D-editor gebruiken.",
                "This water uses a plane at the specified world position in cm. For existing water objects you can also use the 3D editor."));
        if (!linked)
        {
            double[] centre=[0,0,0];
            Row("waterCenter",T("Waterhoogte","Water level"),generated?-400:-500000,generated?200:500000,0,1," cm",2,centre,water);
            if (!generated)
            {
                Row("waterCenter",T("Midden X","Centre X"),-500000,500000,0,1," cm",0,centre,water);
                Row("waterCenter",T("Midden Y","Centre Y"),-500000,500000,0,1," cm",1,centre,water);
                Row("waterHalfSize",T("Halve breedte","Half width"),25,100000,2400,1," cm",0,[2400,2400],water);
                Row("waterHalfSize",T("Halve lengte","Half length"),25,100000,2400,1," cm",1,[2400,2400],water);
            }
        }
        Row("waterOpacity",T("Dekking","Opacity"),0,1,.8,enabled:water);
        Row("waterReflection",T("Reflectie","Reflection"),0,1,.42,enabled:water);
        Colour("waterColor",T("Waterkleur","Water colour"),[.02,.35,.48],water);
        Row("waveHeight",T("Golfhoogte","Wave height"),0,250,9,1," cm",enabled:water);
        Row("waveLength",T("Golflengte","Wavelength"),30,5000,340,1," cm",enabled:water);
        Row("waveSpeed",T("Golfsnelheid","Wave speed"),-5,5,1,enabled:water);
        Row("foam",T("Schuim","Foam"),0,1,.6,enabled:water);
        Row("waterFlow",T("Stroming X","Flow X"),-5000,5000,22,1," cm/s",0,[22,0],water);
        Row("waterFlow",T("Stroming Y","Flow Y"),-5000,5000,0,1," cm/s",1,[22,0],water);
    }

    private void LightingPage()
    {
        Note(T("Pas het hele beeld aan. Maanlicht kun je afzonderlijk inschakelen.",
            "Adjust the entire scene. Moonlight can be enabled separately."));
        Row("exposure",T("Belichting","Exposure"),-1,1,0,.01," EV");
        Row("contrast","Contrast",.5,1.5,1);
        Row("saturation",T("Verzadiging","Saturation"),0,2,1);
        Row("warmth",T("Warmte","Warmth"),-1,1,0);
        var moon=Toggle("moon",T("Maanlicht","Moonlight"));
        Row("moonLight",T("Lichtsterkte","Light strength"),0,2,.35,enabled:moon);
        Row("moonYaw",T("Richting","Direction"),-180,180,35,1,"°",enabled:moon);
        Row("moonElevation",T("Hoek boven horizon","Elevation"),-5,90,25,1,"°",enabled:moon);
        Row("moonSize",T("Grootte","Size"),.25,20,3,.25,"°",enabled:moon);
        Colour("moonColor",T("Maankleur","Moon colour"),[.75,.85,1],moon);
    }

    private void SkyPage()
    {
        var sky=Toggle("sky",T("Eigen lucht","Custom sky"));
        Row("skyMix",T("Menging","Sky blend"),0,1,1,enabled:sky);
        Colour("horizon","Horizon",[.34,.45,.68],sky);
        Colour("zenith",T("Bovenlucht","Zenith"),[.055,.095,.24],sky);
        var clouds=Toggle("clouds",T("Wolken","Clouds"));
        Row("cloudCover",T("Bewolking","Cloud cover"),0,1,.42,enabled:clouds);
        Row("cloudDensity",T("Dichtheid","Density"),0,1,.55,enabled:clouds);
        Row("cloudSpeed",T("Snelheid","Speed"),-8,8,1,enabled:clouds);
        Row("cloudHeight",T("Hoogte","Altitude"),500,100000,15000,1," cm",enabled:clouds);
    }

    private void FogPage()
    {
        var fog=Toggle("fog",T("Mist weergeven","Show fog"));
        Row("fogNear",T("Begin","Start"),0,99000,300,1," cm",enabled:fog);
        Row("fogFar",T("Einde","End"),1,150000,16000,1," cm",enabled:fog);
        Row("fogDensity",T("Dichtheid","Density"),0,2,.45,enabled:fog);
        Row("fogOpacity",T("Dekking","Opacity"),0,1,.7,enabled:fog);
        Row("fogBase",T("Basishoogte","Base altitude"),-500000,500000,0,1," cm",enabled:fog);
        Row("fogHeight",T("Hoogte","Height"),10,100000,4500,1," cm",enabled:fog);
        Row("fogNoise",T("Variatie","Variation"),0,1,.45,enabled:fog);
        Colour("fogColor",T("Mistkleur","Fog colour"),[.45,.56,.68],fog);
    }
}
