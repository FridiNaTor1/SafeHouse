"""Editable vehicle geometry helpers. Drawing coordinates are glTF metres (+Y up, +Z nose)."""
from math import *
from mathutils import Vector, Quaternion, Matrix
from pathlib import Path
import bpy, finishes
V=Vector
X,Y,Z=V((1,0,0)),V((0,1,0)),V((0,0,1))
O=V((0,0,0))
def bl(v):return V((v[0],-v[2],v[1]))
def gl(v):return V((v[0],v[2],-v[1]))
def mix(a,b,t):return a+(b-a)*t
def clip(t):return max(0.,min(1.,t))
def limit(a,lo,hi):return max(lo,min(hi,a))
def seq(n,a=0,b=1):return [mix(a,b,i/n) for i in range(n+1)]
def spline(t,keys):
    if t<=keys[0][0]:return keys[0][1]
    if t>=keys[-1][0]:return keys[-1][1]
    def slope(i):
        if i==0:return (keys[1][1]-keys[0][1])/(keys[1][0]-keys[0][0])
        if i==len(keys)-1:return (keys[-1][1]-keys[-2][1])/(keys[-1][0]-keys[-2][0])
        a,b,c=keys[i-1:i+2]
        s=(b[1]-a[1])/(b[0]-a[0]);f=(c[1]-b[1])/(c[0]-b[0])
        return (2*s*f)/(s+f) if s*f>0 else 0
    j=1
    while t>keys[j][0]:j+=1
    a,b=keys[j-1];c,d=keys[j];w=c-a;u=(t-a)/w
    return b+u*u*(3-2*u)*(d-b)+w*u*(1-u)*((1-u)*slope(j-1)-u*slope(j))
def basis(axis):
    n=V(axis).normalized()
    p=(Y if abs(n.y)<.87 else Z).cross(n).normalized()
    return p,n.cross(p).normalized(),n
def radial(axis,t):
    p,q,_=basis(axis)
    return p*cos(t)+q*sin(t)

MESHES={};PIVOTS={};PARENTS={};COLLECTIONS={};OBJ={}
class Part:
    def __init__(self,name,collection,pivot,parent):
        self.name=name;self.collection=collection
        self.v=[];self.f=[];self.maps=[];self.smooth=[];self.mat=[]
        self.pivot=V(pivot)
        self.parent=parent
    def vertex(self,p):
        i=len(self.v);self.v.append(V(p));return i
    def cap_uv(self,idx,mat):
        if mat in finishes.SWATCHES:
            return [(.5,.5)]*len(idx)
        # Map end caps in their own plane. Keep both axes at the same
        # texel density even on long, narrow atlas tiles.
        points=[self.v[i]-self.v[idx[0]] for i in idx]
        normal=sum((a.cross(b) for a,b in zip(points[1:],points[2:])),O.copy())
        u,v,_=basis(normal)
        xy=[(p.dot(u),p.dot(v)) for p in points]
        xs,ys=zip(*xy)
        cx,cy=(min(xs)+max(xs))*.5,(min(ys)+max(ys))*.5
        _,_,w,h=finishes.TILES[mat]
        w-=7;h-=7
        density=min(230,.96*w/max(1e-6,max(xs)-min(xs)),.96*h/max(1e-6,max(ys)-min(ys)))
        return [(.5+(x-cx)*density/w,.5+(y-cy)*density/h) for x,y in xy]
    def face(self,idx,mat,uv=None,facing=None,smooth=True):
        if uv is None:uv=self.cap_uv(idx,mat)
        if facing is not None:
            v=self.v;a,b,c=idx[:3]
            if ((v[b]-v[a]).cross(v[c]-v[a])).dot(V(facing))<0:
                idx=list(reversed(idx));uv=list(reversed(uv))
        self.f.append(tuple(idx))
        self.maps.append([finishes.uv(mat,clip(u),clip(w)) for u,w in uv])
        self.mat.append(mat)
        self.smooth.append(smooth)
    def polygon(self,p,mat,facing=None,uv=None,smooth=False):
        self.face([self.vertex(v) for v in p],mat,uv,facing,smooth)
    def patch(self,points,mat,facing=None,tex=None,smooth=True):
        nr=len(points);nc=len(points[0])
        assert nc>1 and nr>1 and all(len(row)==nc for row in points)
        idx=[[self.vertex(p) for p in row] for row in points]
        for j in range(nr-1):
            for i in range(nc-1):
                k=((j,i),(j,i+1),(j+1,i+1),(j+1,i))
                coords=[tex[r][c] if tex is not None else (c/(nc-1),r/(nr-1)) for r,c in k]
                self.face([idx[r][c] for r,c in k],mat(j,i) if callable(mat) else mat,coords,
                        facing(j,i) if callable(facing) else facing,smooth)
    def strip(self,p,q,mat,facing=None,smooth=True):
        self.patch([p,q],mat,facing,smooth=smooth)
    def disc(self,p,n,r,mat,count=16,ex=None,ey=None,start=0):
        p=V(p);u,v,n=basis(n)
        if ex is not None:u=V(ex)
        if ey is not None:v=V(ey)
        ts=[start+2*pi*i/count for i in range(count)]
        cs=[(cos(t),sin(t)) for t in ts]
        self.polygon([p+r*(u*a+v*b) for a,b in cs],mat,n,[(.5+a*.5,.5+b*.5) for a,b in cs])
    def lathe(self,p,axis,profile,mats,count=16,start=0):
        # Profile entries are (radius, offset along the axis, optional V coordinate).
        p=V(p);u,v,n=basis(axis)
        dirs=[u*cos(t)+v*sin(t) for t in seq(count,start,start+2*pi)]
        pts=[[p+n*row[1]+a*row[0] for a in dirs] for row in profile]
        uv=[[(i/count,row[2] if len(row)>2 else j/(len(profile)-1)) for i in range(count+1)] for j,row in enumerate(profile)]
        mats2=mats if isinstance(mats,str) else lambda j,i:mats[j]
        self.patch(pts,mats2,None,uv)
        # Close UV seam smoothly in the Blender mesh.
        initial=len(self.v)-len(dirs)*len(profile)
        for j in range(len(profile)):
            first=initial+j*(count+1);last=first+count
            for k in (j-1,j):
                if 0<=k<len(profile)-1:
                    at=len(self.f)-(len(profile)-1)*count+k*count+count-1
                    self.f[at]=tuple(first if a==last else a for a in self.f[at])
    def post(self,p,q,r,mat,count=10,r2=None,caps=True):
        p=V(p);q=V(q);n=q-p
        if n.length<.000001:return
        r2=r if r2 is None else r2
        n.normalize()
        self.lathe(p,n,[(r,0),(r2,(q-p).length)],mat,count)
        if caps:
            self.disc(p,-n,r,mat,count,*basis(n)[:2]);self.disc(q,n,r2,mat,count)
    def pipe(self,path,r,mat,n=6,loop=False,cap=False):
        path=list(map(V,path))
        if loop and (path[-1]-path[0]).length<.00001:path=path[:-1]
        scales=[r]*len(path) if isinstance(r,(float,int)) else r
        tang=[];frames=[]
        for i,p in enumerate(path):
            nxt=path[(i+1)%len(path)] if loop or i+1<len(path) else p
            prev=path[i-1] if loop or i>0 else p
            t=((p-prev).normalized()+(nxt-p).normalized()).normalized()
            tang.append(t)
            v=(basis(t)[0] if not frames else (frames[-1][0]-t*frames[-1][0].dot(t)).normalized())
            if v.length<.01:v=basis(t)[0]
            frames.append((v,t.cross(v).normalized()))
        ring=[]
        for i,p in enumerate(path):
            u,v=frames[i];ring.append([self.vertex(p+scales[i]*(u*cos(t)+v*sin(t))) for t in seq(n,0,2*pi)[:-1]])
        m=len(path) if loop else len(path)-1
        for i in range(m):
            j=(i+1)%len(path)
            for k in range(n):
                b=(k+1)%n
                self.face([ring[i][k],ring[i][b],ring[j][b],ring[j][k]],mat,
                    [(i/m,k/n),(i/m,(k+1)/n),((i+1)/m,(k+1)/n),((i+1)/m,k/n)])
        if cap and not loop:
            for i in (0,-1):self.face(ring[i],mat,facing=tang[i]*(-1 if i==0 else 1),smooth=False)
    def ellipsoid(self,p,spans,mat,count=12,lat=6,tilt=None):
        p=V(p);ex,ey,ez=[ax*s for ax,s in zip((X,Y,Z),spans)]
        if tilt is not None:ex,ey,ez=[tilt@a for a in (ex,ey,ez)]
        rings=[]
        for t in seq(lat,-pi/2,pi/2)[1:-1]:
            rings.append([self.vertex(p+cos(t)*(ex*cos(y)-ez*sin(y))+ey*sin(t)) for y in seq(count,0,pi*2)[:-1]])
        bot=self.vertex(p-ey);top=self.vertex(p+ey)
        for i in range(count):
            j=(i+1)%count;u=i/count;v=(i+1)/count
            self.face([bot,rings[0][j],rings[0][i]],mat,[(u,0),(v,1/lat),(u,1/lat)])
            for l in range(lat-2):
                self.face([rings[l][i],rings[l][j],rings[l+1][j],rings[l+1][i]],mat,[(u,(l+1)/lat),(v,(l+1)/lat),(v,(l+2)/lat),(u,(l+2)/lat)])
            self.face([top,rings[-1][i],rings[-1][j]],mat,[(u,1),(u,1-1/lat),(v,1-1/lat)])
    def box(self,p,size,mat,rot=None):
        p=V(p);axes=[ax*(s*.5) for ax,s in zip((X,Y,Z),size)]
        if rot is not None:axes=[rot@a for a in axes]
        for i in range(3):
            u=axes[(i+1)%3];v=axes[(i+2)%3]
            for sign in (-1,1):
                w=sign*axes[i];c=p+w
                self.polygon([c-u-v,c+u-v,c+u+v,c-u+v],mat,w,[(0,0),(1,0),(1,1),(0,1)])
    def softbox(self,p,size,mat,bevel=.02,rot=None,segments=2,main=2):
        c=V(p)
        sx=size[(main+1)%3]*.5;sy=size[(main+2)%3]*.5;sz=size[main]*.5
        a,b,d=[(X,Y,Z)[(main+i)%3] for i in (1,2,0)]
        if rot is not None:a,b,d=[rot@q for q in (a,b,d)]
        r=min(bevel,.90*min(sx,sy,sz))
        def loop(offset):
            return [(ix*(sx-r)+(r-offset)*cos(t),iy*(sy-r)+(r-offset)*sin(t)) for k,(ix,iy) in enumerate(((1,1),(-1,1),(-1,-1),(1,-1))) for t in seq(segments,k*pi/2,(k+1)*pi/2)]
        rings=[];uv=[]
        for z,off in ((-sz,.77*r),(-sz+r*.77,0),(sz-.77*r,0),(sz,r*.77)):
            ring=loop(off);uv.append([(.5+.5*x/sx,.5+.5*y/sy) for x,y in ring])
            rings.append([self.vertex(c+a*x+b*y+d*z) for x,y in ring])
        self.face(rings[0],mat,uv[0],-d,False)
        self.face(rings[-1],mat,uv[3],d,False)
        # Unwrap the rounded sides along their perimeter. The final
        # corner shares a vertex with the first but ends at U=1.
        distance=[0.]
        for i,j in zip(rings[1],rings[1][1:]+rings[1][:1]):
            distance.append(distance[-1]+(self.v[i]-self.v[j]).length)
        cols=[s/distance[-1] for s in distance]
        lip=.77*r*sqrt(2)
        span=2*(sz-.77*r+lip)
        section=[0.,lip/span,1.-lip/span,1.]
        for i in range(len(ring)):
            j=(i+1)%len(ring)
            for l in range(3):
                s,t=cols[i:i+2];lo,hi=section[l:l+2]
                self.face([rings[l][i],rings[l][j],rings[l+1][j],rings[l+1][i]],mat,[(s,lo),(t,lo),(t,hi),(s,hi)])
    def lens(self,outline,normal,depth,mat_trim,mat_face,uv=None,shrink=.87,inner=None):
        pts=[V(p) for p in outline]
        n=V(normal).normalized()
        center=sum(pts,O.copy())/len(pts)
        if inner is None:inner=[center+(p-center)*shrink+n*depth for p in pts]
        inner=list(map(V,inner))
        if uv is None:
            a,b,_=basis(n)
            au=[v.dot(a) for v in pts];av=[v.dot(b) for v in pts]
            uv=[((x-min(au))/(max(au)-min(au)+1e-8),(y-min(av))/(max(av)-min(av)+1e-8)) for x,y in zip(au,av)]
        self.strip(pts+[pts[0]],inner+[inner[0]],mat_trim,normal,smooth=False)
        self.polygon(inner,mat_face,normal,uv)
def part(name,collection='01 • Coachwork',pivot=O,parent=None):
    if name not in MESHES:MESHES[name]=Part(name,collection,pivot,parent)
    return MESHES[name]
def get_collection(name):
    if name not in COLLECTIONS:
        group=bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(group)
        COLLECTIONS[name]=group
    return COLLECTIONS[name]
def attach(name,pt,kind,spin=0):
    ob=bpy.data.objects.new(name,None)
    ob.empty_display_type='ARROWS'
    ob.empty_display_size=.06
    ob.location=bl(pt)
    ob.rotation_euler[2]=spin
    ob['slyForgeAttachmentType']=kind
    get_collection('06 • Attachments').objects.link(ob)
    OBJ[name]=ob;PIVOTS[name]=tuple(pt)
    return ob
def create_objects(mats):
    import bmesh
    for name,p in MESHES.items():
        vs=[bl(v-p.pivot) for v in p.v]
        me=bpy.data.meshes.new(name)
        me.from_pydata(vs,[],p.f)
        me.update()
        lay=me.uv_layers.new(name='Surface atlas')
        mnames=list(dict.fromkeys(p.mat))
        for k in mnames:me.materials.append(mats[k])
        for i,poly in enumerate(me.polygons):
            poly.material_index=mnames.index(p.mat[i]);poly.use_smooth=p.smooth[i]
            for li,st in zip(poly.loop_indices,p.maps[i]):lay.data[li].uv=st
        bm=bmesh.new();bm.from_mesh(me)
        bmesh.ops.delete(bm,geom=[v for v in bm.verts if not v.link_faces],context='VERTS')
        bm.to_mesh(me);bm.free()
        me.update()
        ob=bpy.data.objects.new(name,me)
        get_collection(p.collection).objects.link(ob)
        ob.location=bl(p.pivot)
        if p.parent:
            ob.parent=OBJ[p.parent];ob.location=bl(p.pivot)-OBJ[p.parent].location
        OBJ[name]=ob;PIVOTS[name]=tuple(p.pivot)
    bpy.context.view_layer.update()
