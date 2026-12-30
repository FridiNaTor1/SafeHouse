"""Geometric modelling primitives for the Astra Pro source scene. Blender Z up."""
from math import cos,sin,pi,tau,sqrt
from mathutils import Vector
import bpy
import finish
materials={}
pieces={}
def init(output):
    materials.update(finish.atlas(output))
def xyz(v):return Vector(v)
def uv(kind,u,v):
    if kind=='tank': return (.003+.994*u,.005+.490*v)
    row=list(materials).index(kind)-1
    return (.003+.994*u,(256+32*row+2.6+26.8*v)/512)
class Mesh:
    def __init__(self,name,kind,center=(0,0,0),group='Airframe'):
        assert name not in pieces,name
        self.name=name
        self.kind=kind
        self.pivot=xyz(center)
        self.group=group
        self.verts=[]; self.faces=[]; self.uvs=[]; self.round=[]
        pieces[name]=self
    def vertex(self,p):
        self.verts.append(tuple(xyz(p)-self.pivot))
        return len(self.verts)-1
    def face(self,ids,tex=None,smooth=False):
        if tex is None:
            tex=[(.5+.436*cos(tau*i/len(ids)),.5+.436*sin(tau*i/len(ids))) for i in range(len(ids))]
        self.faces.append(ids)
        self.uvs.append([uv(self.kind,u,v) for u,v in tex])
        self.round.append(smooth)
    def lathe(self,base,profile,n=24,closed=True,front=False,arc=(0,1),smooth=True,loop=False):
        if not front and self.kind!='tank' and n>12:
            n = 18 if n>=24 else 14
        if front and n>=32:
            n=24
        full=abs(arc[1]-arc[0]-1)<.00001
        ids=[]
        for j,(z,r,*_) in enumerate(profile):
            line=[]
            for i in range(n if full else n+1):
                a=tau*(arc[0]+(arc[1]-arc[0])*i/n)+pi*.5
                d,e=r*cos(a),r*sin(a)
                point=(d,-z,e) if front else (d,e,z)
                line.append(self.vertex(xyz(base)+xyz(point)))
            ids.append(line)
        for j in range(len(ids) if loop else len(ids)-1):
            t=(j+1)%len(ids)
            y0=profile[j][2] if len(profile[j])>2 else j/(len(ids)-1)
            y1=profile[t][2] if len(profile[t])>2 else t/(len(ids)-1)
            if loop and t==0:y1=1
            for i in range(n):
                b=(i+1)%len(ids[0])
                u=i/n;v=(i+1)/n
                self.face([ids[j][i],ids[j][b],ids[t][b],ids[t][i]],
                       [(u,y0),(v,y0),(v,y1),(u,y1)],smooth)
        if closed and full and not loop:
            self.face(ids[0][::-1]);self.face(ids[-1])
        return self
    def collar(self,base,z,rz,rad,n=24,bevel=.004,front=False):
        if rz<.017 or rad<.090:n=min(n,14)
        b=min(bevel,.39*rz)
        return self.lathe(base,[(z-rz/2,rad-b),(z-rz/2+b,rad),(z+rz/2-b,rad),(z+rz/2,rad-b)],
                        n=n,closed=False,front=front)
    def box(self,pos,size,edge=.0,angle=0,vertical=False):
        a,b,c=(k/2 for k in size)
        if vertical:b,c=c,b
        e=min(edge,min(a,b)*.85)
        path=[(-a,-b),(a,-b),(a,b),(-a,b)] if e<.0001 else [
            (-a+e,-b),(a-e,-b),(a,-b+e),(a,b-e),(a-e,b),(-a+e,b),(-a,b-e),(-a,-b+e)]
        def oriented(x,y,z):
            x,y=x*cos(angle)-y*sin(angle),x*sin(angle)+y*cos(angle)
            return xyz(pos)+xyz((x,-z,y) if vertical else (x,y,z))
        lo=[self.vertex(oriented(x,y,-c)) for x,y in path]
        hi=[self.vertex(oriented(x,y,c)) for x,y in path]
        self.face(lo[::-1]);self.face(hi)
        for i in range(len(path)):
            j=(i+1)%len(path)
            self.face([lo[i],lo[j],hi[j],hi[i]],[(.1,.04),(.92,.04),(.92,.96),(.1,.96)])
        return self
    def hose(self,path,r,n=7):
        rings=[]
        prev=None
        for i,p in enumerate(path):
            center=xyz(p)
            t=(xyz(path[min(i+1,len(path)-1)])-xyz(path[max(i-1,0)])).normalized()
            a=(prev if prev is not None else (xyz((0,0,1)) if abs(t.z)<.87 else xyz((1,0,0))))
            axis=(a-t*a.dot(t)).normalized()
            b=t.cross(axis).normalized()
            prev=axis
            ring=[self.vertex(center+(cos(tau*k/n)*axis+sin(tau*k/n)*b)*r) for k in range(n)]
            rings.append(ring)
            if i==0:continue
            u0=(i-1)/(len(path)-1);u1=i/(len(path)-1)
            for k in range(n):
                j=(k+1)%n
                self.face([rings[-2][k],rings[-2][j],ring[j],ring[k]],
                          [(k/n,u0),((k+1)/n,u0),((k+1)/n,u1),(k/n,u1)],True)
        self.face(rings[0][::-1]);self.face(rings[-1])
        return self
    def arc(self,pos,rad,angle,length,w,depth,h):
        a=angle;z=xyz(pos)+xyz((rad*cos(a),rad*sin(a),h))
        return self.box(z,(depth,length,w),0,a)
    def finish(self):
        data=bpy.data.meshes.new(self.name)
        data.from_pydata(self.verts,[],self.faces);data.materials.append(materials[self.kind])
        layer=data.uv_layers.new(name='Surface')
        for poly,u,s in zip(data.polygons,self.uvs,self.round,strict=True):
            poly.use_smooth=s
            for i,p in zip(poly.loop_indices,u,strict=True):
                layer.data[i].uv=p
        data.update()
        if data.validate(): raise ValueError('invalid mesh '+self.name)
        self.obj=bpy.data.objects.new(self.name,data)
        self.obj.location=self.pivot
        group=bpy.data.collections.get(self.group)
        if group is None:
            group=bpy.data.collections.new(self.group)
            bpy.context.scene.collection.children.link(group)
        group.objects.link(self.obj)
        return self.obj
def make():
    return {k:p.finish() for k,p in pieces.items()}
