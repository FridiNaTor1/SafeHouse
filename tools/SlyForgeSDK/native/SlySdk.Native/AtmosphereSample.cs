using System.Text.Json.Nodes;
using System.Windows.Media;
using static SlySdk.Native.LevelAtmosphere;

namespace SlySdk.Native;

// Swatches and brush grading for the terrain editor. In-game stills come from SafeHouseWorldPreview.
internal static class AtmosphereSample
{
    internal sealed record Grade(double Gain,double Contrast,double Saturation,double Warmth)
    {
        internal static Grade From(JsonObject values) => new(Math.Pow(2,Number(values,"exposure",0)/2.2),
            Number(values,"contrast",1),Number(values,"saturation",1),Number(values,"warmth",0));

        internal Color Apply(Color c)
        {
            double channel(byte n) => (n/255d*Gain-.5)*Contrast+.5;
            double r=channel(c.R), g=channel(c.G), b=channel(c.B);
            double luma=.2126*r+.7152*g+.0722*b;
            byte adjust(double v,double weight) => (byte)Math.Clamp(Math.Round(255*(luma+(v-luma)*Saturation)*(1+Warmth*weight)),0,255);
            return Color.FromArgb(c.A,adjust(r,.12),adjust(g,.015),adjust(b,-.16));
        }
    }

    internal static Color Mix(Color a,Color b,double t)
    {
        byte Blend(byte x,byte y) => (byte)Math.Clamp(Math.Round(x+(y-x)*t),0,255);
        return Color.FromRgb(Blend(a.R,b.R),Blend(a.G,b.G),Blend(a.B,b.B));
    }

    internal static LinearGradientBrush Sea(JsonObject p)
    {
        var grade=Grade.From(p);
        var c=Tint(p,"waterColor",Color.FromRgb(5,89,122));
        var deep=Mix(c,Color.FromRgb(5,23,48),.45);
        var sky=Tint(p,"horizon",Color.FromRgb(87,115,173));
        var top=Mix(c,sky,Number(p,"waterReflection",.42)*.74);
        return new LinearGradientBrush(grade.Apply(top),grade.Apply(deep),90) { Opacity=Number(p,"waterOpacity",.8) };
    }

    internal static LinearGradientBrush Sky(JsonObject p)
    {
        var grade=Grade.From(p);
        double t=Flag(p,"sky") ? Number(p,"skyMix",1) : 0;
        var top=Mix(Color.FromRgb(45,76,108),Tint(p,"zenith",Color.FromRgb(14,24,61)),t);
        var bottom=Mix(Color.FromRgb(117,154,183),Tint(p,"horizon",Color.FromRgb(87,115,173)),t);
        return new LinearGradientBrush(grade.Apply(top),grade.Apply(bottom),90);
    }
}
