using System.Text.Json;
using System.Windows.Media.Media3D;
using P = SlySdk.Native.ModelBuilderPoint;

namespace SlySdk.Native;

// Keep editable vertices, metre dimensions, the base pivot and the requested bounds.
internal static class AiModelDetail
{
    internal static bool High(JsonElement action) => !action.TryGetProperty("detail", out var d) || (d.GetString() switch
    {
        "high" => true, "low" => false, _ => throw new StudioAiException("detail · high / low")
    });

    internal static ModelBuilderPart Finish(ModelBuilderPart part, JsonElement item, int index, bool high, out string finish)
    {
        if (high && part.Topology == null)
            part = part.Shape switch {
                ModelBuilderShape.Box or ModelBuilderShape.Wedge => Chamfer(part),
                ModelBuilderShape.Cylinder => Lathe(part),
                _ => part
            };
        finish = "";
        if (!item.TryGetProperty("material", out var name)) return part;
        var material = name.GetString();
        if (material == null || !AiPartMaterials.Supports(material)) throw new StudioAiException(
            "material · wood, steel, brass, painted-metal, leather, rubber, fabric, stone");
        finish = " · " + material;
        return AiPartMaterials.Apply(part,material,index);
    }

    // Inset the flat faces in physical space. Each old edge gets a strip and
    // each three-way junction a triangle, sharing actual vertices at every seam.
    private static ModelBuilderPart Chamfer(ModelBuilderPart part)
    {
        var size = part.Scale;
        var amount = Math.Min(.012, .075*Math.Min(size.X, Math.Min(size.Y,size.Z)));
        var points = new List<P>();
        var triangles = new List<ModelBuilderTriangle>();
        var edges = new Dictionary<(int,int),(int,int)>();
        var corners = part.Vertices.Select(_ => new List<int>()).ToArray();
        P Offset(P v, P n)
        {
            var x=n.X-v.X; var y=n.Y-v.Y; var z=n.Z-v.Z;
            var ratio=amount/new Vector3D(x*size.X,y*size.Y,z*size.Z).Length;
            return new P(x*ratio,y*ratio,z*ratio);
        }
        void Face(params int[] indices)
        {
            int face = triangles.Count;
            var a=points[indices[0]].ToPoint();
            var b=points[indices[1]].ToPoint();
            var c=points[indices[2]].ToPoint();
            if(Vector3D.DotProduct(Vector3D.CrossProduct(b-a,c-a), a-new Point3D(0,.35,.15))<0)
                Array.Reverse(indices);
            ModelBuilderCorner Corner(int i) => new(indices[i], new(i is 0 or 3 ? 0 : 1, i<2 ? 1 : 0));
            for(int i=1;i<indices.Length-1;i++)
                triangles.Add(new(face,Corner(0),Corner(i),Corner(i+1)));
        }
        foreach(var face in ModelBuilderDocument.PrimitiveFaces(part.Shape))
        {
            int n=face.Length, start=points.Count;
            for(int i=0;i<n;i++)
            {
                var v=part.Vertices[face[i]];
                var left=Offset(v,part.Vertices[face[(i+n-1)%n]]);
                var right=Offset(v,part.Vertices[face[(i+1)%n]]);
                corners[face[i]].Add(points.Count);
                points.Add(new(v.X+left.X+right.X,v.Y+left.Y+right.Y,v.Z+left.Z+right.Z));
            }
            Face(Enumerable.Range(start,n).ToArray());
            for(int i=0;i<n;i++)
            {
                int j=(i+1)%n;
                if(edges.TryGetValue((face[j],face[i]),out var back))
                    Face(start+i,start+j,back.Item1,back.Item2);
                else edges.Add((face[i],face[j]),(start+i,start+j));
            }
        }
        foreach(var corner in corners) Face(corner.ToArray());
        return part with { Vertices=[..points], Topology=[..triangles] };
    }

    // Four rings give the rims a highlight. Duplicate the UV at the wrap, not the vertex.
    private static ModelBuilderPart Lathe(ModelBuilderPart part)
    {
        const int n=28;
        double radius=Math.Min(part.Scale.X,part.Scale.Z);
        double width=Math.Min(.009,.065*Math.Min(radius,part.Scale.Y));
        double r=.5-width/radius, h=width/part.Scale.Y;
        var vertices=new List<P>();
        var triangles=new List<ModelBuilderTriangle>();
        foreach(var (y,rad) in new[]{(0d,r),(h,.5),(1-h,.5),(1d,r)})
            for(int i=0;i<n;i++)
                vertices.Add(new(rad*Math.Cos(Math.Tau*i/n),y,rad*Math.Sin(Math.Tau*i/n)));
        ModelBuilderCorner Side(int row,int i) => new(row*n+i%n,new((double)i/n,1-vertices[row*n].Y));
        ModelBuilderCorner Cap(int i) => new(i,new(.5+vertices[i].X,.5+vertices[i].Z));
        for(int i=1;i<n-1;i++)
        {
            triangles.Add(new(0,Cap(0),Cap(i),Cap(i+1)));
            triangles.Add(new(1,Cap(3*n),Cap(3*n+i+1),Cap(3*n+i)));
        }
        for(int row=0;row<3;row++)
            for(int i=0;i<n;i++)
            {
                int id=triangles.Count;
                var a=Side(row,i); var b=Side(row+1,i);
                var c=Side(row+1,i+1); var d=Side(row,i+1);
                triangles.Add(new(id,a,b,c));
                triangles.Add(new(id,a,c,d));
            }
        return part with { Vertices=[..vertices], Topology=[..triangles] };
    }
}

internal sealed partial record ModelBuilderDocument
{
    internal static IEnumerable<int[]> PrimitiveFaces(ModelBuilderShape shape) =>
        Templates[shape].Faces.Select(face => face.ToArray());
}
