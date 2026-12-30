using System.Numerics;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    // Bounded screen-space optics. Coordinates are expressed in texel centres, so the
    // sampler sees the same four neighbours as texture(caneA, uv) at a clamped edge.
    private sealed class Lens
    {
        private readonly float distortion, dispersion, vignette, grain;
        private readonly float halation, diffusion, streak, ghost, radius, threshold;
        private readonly uint phase;
        private readonly Vector2 centre;
        private readonly float cornerSquared;
        private readonly int height;
        internal bool Neutral { get; }

        internal Lens(Dictionary<string,double> values, int width, int height, float time)
        {
            float Read(string id) => (float)values[id];
            distortion = Read("lensDistortion");
            dispersion = Read("lensDispersion");
            vignette = Read("lensVignette");
            grain = Read("lensGrain");
            halation = Read("lensHalation");
            diffusion = Read("lensDiffusion");
            streak = Read("lensStreak");
            ghost = Read("lensGhost");
            radius = Read("lensRadius");
            threshold = Read("lensThreshold");
            phase = (uint)(MathF.Floor(Math.Max(0,time)*Read("lensGrainRate")) % 65536);
            Neutral = distortion == 0 && dispersion == 0 && vignette == 0 && grain == 0 &&
                halation == 0 && diffusion == 0 && streak == 0 && ghost == 0;
            centre = new Vector2((width-1)*.5f, (height-1)*.5f);
            cornerSquared = (width*width + height*height)*.25f;
            this.height = height;
        }

        private Vector3 Bright(in Sampler s, float x, float y)
        {
            var c = ColourMath.Decode(s.At(x,y));
            float light = Luma(c);
            float d = light-threshold, q = Math.Clamp((d+.075f)/.15f,0,1);
            return c * (Math.Max(d,.075f*q*q) / Math.Max(.0001f,light));
        }

        private float Grain(int x, int row)
        {
            // Exact unsigned wrap and lower-left origin from caneGrain in colour.glsl.
            unchecked
            {
                uint h = (uint)x*2654435761u + (uint)(height-1-row)*1597334677u + phase*2246822519u + 127u;
                h = (h ^ (h>>13))*3266489917u;
                h ^= h>>16;
                return (h & 65535u) / 65535f - .5f;
            }
        }

        internal Vector3 Apply(in Sampler s, int x, int row, Vector3 current)
        {
            var p = new Vector2(x,row)-centre;
            float radial = Math.Clamp(p.LengthSquared()/cornerSquared,0,1);
            var position = centre + p * ((1+distortion*radial) / (1+Math.Max(0,distortion)));
            float u = position.X, v = position.Y;
            var colour = distortion != 0 ? s.At(u,v) : current;
            if (dispersion > 0)
            {
                var shift = p * (radial*dispersion / Math.Max(p.Length(),1));
                colour.X = s.At(u+shift.X,v+shift.Y).X;
                colour.Z = s.At(u-shift.X,v-shift.Y).Z;
            }

            var c = ColourMath.Decode(colour);
            var spread = Vector3.Zero;
            if (halation > 0 || diffusion > 0)
            {
                var halo = Vector3.Zero;
                foreach (var axis in ColourMath.Axes)
                {
                    var d = axis*(radius*.47f);
                    var diagonal = new Vector2(axis.X+axis.Y, axis.Y-axis.X)*(radius*.7071f);
                    halo += .15f*Bright(s,u+d.X,v-d.Y);
                    halo += .10f*Bright(s,u+diagonal.X,v-diagonal.Y);
                }
                spread += diffusion*halo*.68f;
                spread += halation*new Vector3(.82f,.19f,.055f)*Luma(halo);
            }
            if (streak > 0)
            {
                var beam = Vector3.Zero;
                for (int k = 1; k <= 6; k++)
                {
                    float d = k*k*(radius*.25f);
                    beam += (7-k)*(Bright(s,u-d,v) + Bright(s,u+d,v));
                }
                spread += streak*new Vector3(.74f,.87f,1)*beam/42;
            }
            if (ghost > 0)
            {
                var g = centre-(position-centre)*.84f;
                var reflection = Bright(s,g.X+1.5f,g.Y-1.5f) + Bright(s,g.X-1.5f,g.Y+1.5f);
                reflection += Bright(s,g.X-1.5f,g.Y-1.5f) + Bright(s,g.X+1.5f,g.Y+1.5f);
                spread += ghost*new Vector3(.046f,.070f,.080f)*reflection*(1-Smooth(.7f,1,radial));
            }
            c += spread*(Vector3.One-c);
            c *= 1-.83f*vignette*Smooth(.04f,1,radial);
            c = EncodeRgb(c);
            if (grain > 0)
            {
                float y = Luma(c);
                c += new Vector3(Grain(x,row)*grain*.085f*(4*y*(1-y)));
            }
            return Vector3.Clamp(c, Vector3.Zero, Vector3.One);
        }
    }
}
