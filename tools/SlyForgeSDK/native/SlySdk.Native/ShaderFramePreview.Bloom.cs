using System.Numerics;
using F16 = System.Half;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    // Fixed portable-bloom graph. Linear targets have half-float RGB and implicit alpha 1.
    // The full-resolution input alpha is carried through separately to the final write.
    private sealed class Plane(int width, int height)
    {
        private readonly F16[] rgb = new F16[checked(width * height * 3)];

        private Vector3 Read(int x, int y)
        {
            int p = (y * width + x) * 3;
            return new((float)rgb[p], (float)rgb[p+1], (float)rgb[p+2]);
        }

        internal static Plane Create(int w, int h, Func<int,int,Vector3> compute, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            var plane = new Plane(w,h);
            for (int y=0, i=0; y<h; y++)
            {
                token.ThrowIfCancellationRequested();
                for (int x=0; x<w; x++)
                {
                    var c = compute(x,y);
                    plane.rgb[i++] = (F16)c.X;
                    plane.rgb[i++] = (F16)c.Y;
                    plane.rgb[i++] = (F16)c.Z;
                }
            }
            return plane;
        }

        private Vector3 Sample(float x, float y)
        {
            x = Math.Clamp(x, 0, width-1);
            y = Math.Clamp(y, 0, height-1);
            int x0 = (int)x, y0 = (int)y;
            float dx = x - x0, dy = y - y0;
            var a = Read(x0,y0);
            if (dx == 0 && dy == 0) return a;
            int x1 = Math.Min(x0+1, width-1), y1 = Math.Min(y0+1, height-1);
            return Vector3.Lerp(Vector3.Lerp(a, Read(x1,y0), dx), Vector3.Lerp(Read(x0,y1), Read(x1,y1), dx), dy);
        }

        internal Vector3 Resample(int x, int y, int w, int h) =>
            Sample((x+.5f)*width/w-.5f, (y+.5f)*height/h-.5f);

        internal Plane Downsample(CancellationToken token)
        {
            int w = (width+1)/2, h = (height+1)/2;
            return Create(w,h,(x,y) =>
            {
                // Source pixel centres are integers. Offset the mapped destination
                // centre by ±0.5 source pixels even for an odd dimension or a 1px image.
                float u = (x+.5f)*width/w, v = (y+.5f)*height/h;
                return (Sample(u-1,v-1) + Sample(u-1,v) + Sample(u,v-1) + Sample(u,v)) * .25f;
            },token);
        }

        internal Plane Blur(float dx, float dy, CancellationToken token) => Create(width,height,(x,y) =>
            (Read(x,y)*6 + (Sample(x-dx,y-dy)+Sample(x+dx,y+dy))*4 +
                Sample(x-2*dx,y-2*dy) + Sample(x+2*dx,y+2*dy)) / 16,token);
    }

    private static readonly float[] Linear = Enumerable.Range(0,256).Select(i =>
    {
        float c = i / 255f;
        return c <= .04045f ? c / 12.92f : MathF.Pow((c+.055f)/1.055f,2.4f);
    }).ToArray();

    private static Vector3 DecodeRgb(byte[] data, int p) => new(Linear[data[p+2]],Linear[data[p+1]],Linear[data[p]]);

    private static Vector3 EncodeRgb(Vector3 linear)
    {
        static float Channel(float c) => c <= .0031308f ? 12.92f*c : 1.055f*MathF.Pow(c,1/2.4f)-.055f;
        linear = Vector3.Clamp(linear,Vector3.Zero,Vector3.One);
        return new(Channel(linear.X),Channel(linear.Y),Channel(linear.Z));
    }

    // Only evaluate predecessors of the selected output. Freeze each pass before its consumers.
    private static Func<int,int,Vector3> Bloom(BufferView view, byte[] input, int w, int h, CancellationToken token)
    {
        var parameters = view.Pipeline.Params;
        float threshold = (float)parameters["threshold"], knee = Math.Max((float)parameters["knee"], .0001f);
        float step = (float)parameters["radius"] * .25f;
        var bright = Plane.Create(w,h,(x,y) =>
        {
            var c = DecodeRgb(input,(y*w+x)*4);
            var light = Luma(c);
            var q = Math.Clamp((light-threshold+knee)/(2*knee),0,1);
            return c * (Math.Max(light-threshold,knee*q*q)/Math.Max(light,.0001f));
        },token);
        Func<int,int,Vector3> InspectPlane(Plane p) => (x,y) => p.Resample(x,y,w,h);
        if (view.Buffer == "threshold") return InspectPlane(bright);
        var half = bright.Downsample(token);
        if (view.Buffer == "downsample") return InspectPlane(half);
        if (view.Buffer is "x2" or "blur")
        {
            var narrow = half.Blur(step,0,token);
            return InspectPlane(view.Buffer == "x2" ? narrow : narrow.Blur(0,step,token));
        }
        var quarter = half.Downsample(token);
        if (view.Buffer == "quarter") return InspectPlane(quarter);
        var x4 = quarter.Blur(step,0,token);
        if (view.Buffer == "x4") return InspectPlane(x4);
        var wide = x4.Blur(0,step,token);
        if (view.Buffer == "wide") return InspectPlane(wide);
        var blur = half.Blur(step,0,token).Blur(0,step,token);
        return (x,y) =>
        {
            var c = Vector3.Lerp(blur.Resample(x,y,w,h),wide.Resample(x,y,w,h),.25f);
            // Quantise the upsample target without keeping another full-frame allocation.
            return new Vector3((float)(F16)c.X,(float)(F16)c.Y,(float)(F16)c.Z);
        };
    }

    private static byte[] Composite(BufferView view, Frame frame, byte[] input, float strength, CancellationToken token)
    {
        bool final = view.Buffer == "final";
        float amount = (float)view.Pipeline.Params["amount"];
        if (final && strength == 0) return frame.Pixels;
        var glow = view.Pipeline.Bloom && (!final || amount != 0)
            ? Bloom(view,input,frame.Width,frame.Height,token) : null;
        if (glow == null && (strength == 1 || input == frame.Pixels)) return input;
        byte[] source = frame.Pixels;
        var pixels = new byte[source.Length];
        for (int y = 0, i = 0; y < frame.Height; y++)
        {
            token.ThrowIfCancellationRequested();
            for (int x = 0; x < frame.Width; x++, i += 4)
            {
                var value = new Vector3(input[i+2],input[i+1],input[i]) / 255;
                if (glow != null)
                {
                    var light = glow(x,y);
                    if (final)
                    {
                        var basis = DecodeRgb(input,i);
                        light = basis + amount * light * (Vector3.One - basis);
                    }
                    value = EncodeRgb(light);
                }
                if (final)
                {
                    var original = new Vector3(source[i+2],source[i+1],source[i]) / 255;
                    value = Vector3.Lerp(original,value,strength);
                }
                pixels[i] = Byte(value.Z);
                pixels[i+1] = Byte(value.Y);
                pixels[i+2] = Byte(value.X);
                pixels[i+3] = source[i+3];
            }
        }
        return pixels;
    }
}
