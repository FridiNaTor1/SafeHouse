"""Original surface library for the Canal GT. Author the UV atlas inside Blender."""
import bpy
import numpy as np
from math import pi
from pathlib import Path

# Pixel bounds run from the bottom left. All tiles get their own UV insets.
TILES = {
    'Flank': (0, 0, 512, 224), 'Deck': (512, 0, 512, 224),
    'Cognac': (0, 224, 256, 224), 'Seat': (256, 224, 256, 224),
    'Tread': (512, 224, 256, 224), 'Tyre': (768, 224, 256, 224),
    'Grille': (0,448,512,128), 'Carbon': (512,448,256,128), 'Blue': (768,448,256,128),
    'Stop': (0,576,512,64), 'Projector': (512,576,256,128), 'Dash': (768,576,256,128),
    'Metal': (0,640,256,64), 'Brass': (256,640,256,64),
    'Plate': (0,704,320,112), 'Rotors': (320,704,256,256), 'Dial': (576,704,256,256),
    'Pipes': (832,704,192,192), 'Script': (0,816,320,80), 'Sport': (0,896,320,64),
    'Cord': (832,896,192,64),
}
# Base colour, metallic, roughness, emission strength. Uniform finishes share a swatch strip.
SWATCHES={
    'Onyx': ('131923',.27,.39,0), 'Panel': ('212a39',.22,.37,0), 'Pitch': ('080c12',.0,.74,0),
    'Rubber': ('252b30',.01,.69,0), 'Silver': ('d8e6e8',.90,.20,0), 'Alloy': ('949ea9',.88,.27,0),
    'DarkSteel': ('485463',.82,.31,0), 'Gold': ('e8ad57',.81,.22,0), 'Amber': ('ff982e',.34,.27,1.3),
    'Ice': ('cbf6ff',.06,.14,3.8), 'LED': ('fff4c9',.12,.13,4.0), 'Red': ('ff3221',.12,.19,2.1),
    'Caliper': ('ea421e',.42,.24,0), 'Oxblood': ('6d281a',.1,.42,0), 'Saddle': ('c06c38',.02,.52,0),
    'Thread': ('ffcc80',.01,.57,0), 'Navy': ('062448',.46,.21,0), 'Azur': ('1876ba',.56,.24,0),
    'Glint': ('509ccd',.56,.23,0), 'Enamel': ('e9e9d8',.30,.26,0), 'Reflect': ('7199a6',.94,.09,0),
    'Lens': ('273e57',.73,.12,0),'Coral': ('ff7839',.35,.17,0), 'Matte': ('454e55',.01,.67,0)
}
FINISH={
    'Flank':(.58,.235,0),'Deck':(.60,.245,0),'Blue':(.57,.235,0),'Tyre':(.015,.62,0),'Tread':(.01,.68,0),
    'Cognac':(.0,.53,0),'Seat':(.0,.54,0),'Grille':(.46,.48,0),'Carbon':(.39,.335,0),
    'Projector':(.72,.19,.30),'Stop':(.43,.21,.56),'Dash':(.04,.31,0),'Metal':(.91,.27,0),
    'Brass':(.83,.23,0),'Plate':(.18,.34,0),'Rotors':(.86,.37,0),'Dial':(.09,.32,.28),
    'Pipes':(.86,.3,0),'Script':(.47,.27,0),'Sport':(.45,.28,0),'Cord':(.09,.39,0)
}
for i,(k,(col,m,r,e)) in enumerate(SWATCHES.items()):
    TILES[k]=(i*42,960,42,64)
    FINISH[k]=(m,r,e)
GLYPHS={
'A':'01110 10001 10001 11111 10001 10001 10001','C':'01111 10000 10000 10000 10000 10000 01111',
'L':'10000 10000 10000 10000 10000 10000 11111','N':'10001 11001 11001 10101 10011 10011 10001',
'G':'01111 10000 10000 10111 10001 10001 01111','T':'11111 00100 00100 00100 00100 00100 00100',
'0':'01110 10001 10011 10101 11001 10001 01110','7':'11111 00001 00010 00100 01000 01000 01000',
'•':'00000 00000 01110 01110 01110 00000 00000',' ':'00000 00000 00000 00000 00000 00000 00000'}
def rgb(c):
    return np.array([int(c[i:i+2],16) for i in (0,2,4)],dtype=np.float32)
def g(t,w):
    return np.exp(-np.square(t/w))
def line(t,w):
    return (abs(t)<w).astype('f')
def grad(t,*stops):
    return np.dstack([np.interp(t,[p[0] for p in stops],[rgb(p[1])[ch] for p in stops]) for ch in range(3)])
def paint(buf,mask,c):
    a=np.clip(mask,0,1)[...,None]
    buf[:]=buf*(1-a)+(rgb(c) if isinstance(c,str) else c)*a
def letters(t,u,v,x0,y0,dx,dy,skew=0):
    x=(u-x0)/dx-skew*(v-y0)/dy
    y=(v-y0)/dy
    chars=np.concatenate([np.array([[int(b) for b in a]+[0] for a in GLYPHS[c].split()]) for c in t],axis=1)
    return ((x>=0)&(x<chars.shape[1])&(y>=0)&(y<7))*chars[6-np.clip(y.astype(int),0,6),np.clip(x.astype(int),0,chars.shape[1]-1)]
def tile(name,w,h,rng):
    v,u=np.mgrid[0:h,0:w].astype('f')
    u=(u+.5)/w;v=(v+.5)/h
    a,b=2*u-1,2*v-1
    r=np.hypot(a,b)
    phi=np.arctan2(b,a)
    n=rng.normal(size=r.shape)
    k=13
    out=np.zeros((h,w,3))
    if name in SWATCHES:
        return out+rgb(SWATCHES[name][0])
    if name in ('Flank','Blue','Deck'):
        # Height-reflected sky, dark ground bounce and two satin coach lines.
        if name=='Flank':
            t=v-.065*np.sin(u*2*pi+.4)*(.55+v)+.03*g(u-.27,.13)
            out=grad(t,(-.13,'173755'),(.11,'164780'),(.21,'2478b1'),(.32,'1d689d'),(.425,'072f5e'),(.54,'083b7c'),(.65,'2369a1'),(.756,'80b6d2'),(.799,'449ac7'),(.887,'126aba'),(1.11,'1e4879'))
            paint(out, g(t-.734,.016)*.66,'aecfe4')
        elif name=='Deck':
            t=np.abs(a)
            out=grad(t,(0,'146ab6'),(.20,'155994'),(.40,'187dc5'),(.53,'58a2cb'),(.68,'196cb3'),(.88,'113e7a'),(.955,'378dcb'),(1,'1158a8'))
            out=out*(.873+.18*v+.06*np.cos(8*v-7*t))[...,None]
            paint(out, .72*(t<.156),'0a2545')
            paint(out, .87*line(t-.178,.012),'edad53')
            paint(out, .6*line(t,.004),'7e96b0')
        else:
            out=grad(v,(0,'092744'),(.23,'0c4987'),(.44,'1675b7'),(.63,'58a5d7'),(.69,'357dc1'),(.88,'15589a'),(1,'0e467b'))
        out+=(n*1.72+(n>2.42)*15)[...,None]
    elif name in ('Seat','Cognac'):
        tufts=np.abs(((u*7+.02*np.sin(10*v))%1)-.5)
        light=(.69+.38*v+.15*np.sin(2.4*v))*np.clip(1.02-.42*abs(a)**4,.5,1.0)
        if name=='Seat':
            light*=1-.56*g(tufts,.043)+.11*g(tufts-.1,.12)
            light-=.19*((np.cos(231*u+.1*np.sin(97*v))+.75*np.cos(204*v))>1.17)
        pores=4*n+3*np.cos(u*237+np.sin(75*v))*np.sin(256*v+np.cos(45*u))
        out=light[...,None]*rgb('c37c4a')+pores[...,None]
        if name=='Seat':
            paint(out,line(abs(a)-.86,.008)*(np.sin(116*v)>.0),'ffdfac')
    elif name=='Tread':
        q=np.mod(u*9+1.9*abs(b)+.41*(abs(b)>.48),1)-.5
        cut=g(q,.064)*.55+.72*g(abs(b)-.41,.03)+.58*g(abs(b)-.65,.025)
        out=(1.04-cut+.25*g(q+.10,.044)+.058*n-.23*abs(b))[...,None]*rgb('353a41')
    elif name=='Tyre':
        out=(.84+.25*np.sin(3.2*v)+.19*g(v-.31,.013)+.27*g(v-.77,.026)-.35*g(v-.24,.016)-.28*g(v-.81,.022)+.052*n)[...,None]*rgb('31363d')
        paint(out,line(v-.42,.11)*(u>.1)*(u<.12)+line(v-.42,.11)*(u>.135)*(u<.155),'bc9d5a')
    elif name=='Grille':
        p=u*30; q=v*8.6
        xx=(p+.5*(np.floor(q).astype(int)%2))%1-.5;yy=q%1-.5
        hexagon=np.maximum(np.abs(xx)*2,abs(xx)+1.5*abs(yy))
        out=(.20+(.28+np.maximum(0,yy+.42))*g(hexagon-.85,.113))[...,None]*rgb('475561')
    elif name=='Carbon':
        x,y=(u*54+v*27),(u*54-v*27)
        checker=(np.floor(x)+np.floor(y)).astype(int)%4<2
        k=np.where(checker,np.sin(6*pi*x),np.sin(6*pi*y))
        out=(.78+.21*v+.32*checker+.075*k+.026*n)[...,None]*rgb('262e37')
    elif name=='Stop':
        out=grad(v,(0,'1f0a12'),(.12,'5f0913'),(.32,'bc0d13'),(.42,'fa291e'),(.53,'ff6846'),(.74,'d41721'),(.81,'ff4840'),(.95,'620910'),(1,'310513'))
        out*= (1-.4*(np.cos(66*pi*u)>.94))[...,None]
    elif name=='Projector':
        rr=np.sqrt((2*abs(a)-1)**2+b*b)
        out=grad(rr,(0,'e0fcff'),(.17,'ceeaff'),(.24,'5d86ae'),(.37,'212f4f'),(.52,'456379'),(.64,'b3dbeb'),(.7,'f9ffff'),(.77,'324455'),(.9,'111e2a'),(1,'080c12'))
        out+=((np.maximum(0,np.sin(32*phi))**5)*g(rr-.53,.18)*22+27*g(b-.3,.14))[...,None]
    elif name=='Dash':
        out=(.62+.52*v+.052*n+.13*g(v-.76,.065))[...,None]*rgb('293447')
        paint(out,line(v-.42,.014)*(np.sin(u*200)>0),'dbb68a')
    elif name in ('Metal','Brass'):
        out=grad(v,(0,'3f515d'),(.14,'c5c6c1'),(.22,'dce1dc'),(.36,'88929a'),(.48,'5e6876'),(.61,'b4c6cb'),(.81,'fafbff'),(1,'6f829b'))
        out+=rng.normal(0,3,size=(h,1,1))+n[...,None]*1.6
        if name=='Brass':out*=np.array([1.13,.804,.421])
    elif name=='Plate':
        out[:]=rgb('0a233a')
        paint(out, np.maximum(abs(a)/.925,abs(b)/.82)>.97,'d59540')
        paint(out, np.maximum(abs(a)/.925,abs(b)/.82)>1.05,'09111d')
        paint(out,letters('CNL•GT',u,v,.146,.245,.0204,.075,.05),'fff0c1')
        paint(out, g((abs(a)-.807),.026)*g(b,.064),'dddfe7')
    elif name=='Rotors':
        out=(.78+.13*np.sin(2*phi+1)+.07*np.cos(232*r)+.062*n)[...,None]*rgb('a4a4a0')
        for i in range(3):
            paint(out,g(r-.701-i*.092,.023)*g(np.sin(phi*12+i*.64),.25),'28303b')
        paint(out,(r<.48)|(r>.99),'4c5661')
    elif name=='Dial':
        out[:]=rgb('0a1322')
        t=np.mod(phi+pi/6,2*pi)*.75/pi
        paint(out, (r>.66)*(r<.88)*(t<=1)*((np.cos(t*2*pi*10)>.944)|((np.cos(t*2*pi*50)>.82)&(r>.8))),'f3e7d4')
        paint(out, (r>.85)*(r<.93)*(t<=1)*(t>.78),'f87040')
        paint(out, line(r-.966,.011),'c69652')
        paint(out, (np.abs(a)<.3)*(np.abs(b+.495)<.09),'61c4d2')
    elif name=='Pipes':
        out=grad(r,(0,'020306'),(.69,'0c0e18'),(.77,'343441'),(.81,'7f6463'),(.86,'96a3b4'),(.94,'d8e0de'),(.98,'525967'),(1,'323948'))
    elif name=='Script':
        out[:]=rgb('0e3157')
        paint(out,letters('GT 07',u,v,.087,.194,.028,.089,.29),'ffdb8d')
    elif name=='Sport':
        out[:]=rgb('cf542c')
        paint(out,letters('CANAL',u,v,.122,.16,.026,.097,.285),'fff2d6')
    elif name=='Cord':
        out[:]=rgb('643a2d')
        paint(out,(np.sin(u*29*pi)>-.66)*(abs(b)<.13),'f5bc7b')
    return np.clip(out,0,255)
def uv(material,u,v):
    x,y,w,h=TILES[material]
    if material in SWATCHES: u,v=.5,.5
    return ((x+3.5+u*(w-7))/1024,(y+3.5+v*(h-7))/1024)
def build(outdir):
    atlas=np.empty((1024,1024,4),dtype='f')
    atlas[:]=(.08,.095,.12,1)
    rng=np.random.default_rng(692407)
    for name,(x,y,w,h) in TILES.items():
        atlas[y:y+h,x:x+w,:3]=tile(name,w,h,rng)/255
    tex=atlas[:,:,:3]
    tex[:]=np.where(tex<=.04045,tex/12.92,((tex+.055)/1.055)**2.4)
    name='Canal GT • Coachwork'
    image=bpy.data.images.new(name,1024,1024,alpha=False,float_buffer=True)
    image.colorspace_settings.name='Linear Rec.709'
    image.pixels.foreach_set(atlas.ravel())
    image.update()
    props=bpy.context.scene
    props.view_settings.view_transform='Standard'
    props.render.image_settings.file_format='JPEG'
    props.render.image_settings.color_mode='RGB'
    props.render.image_settings.quality=78
    image.save_render(str(outdir/'Coachwork.jpg'),scene=props)
    props.render.image_settings.file_format='PNG'
    image.save_render(str(outdir/'Coachwork.png'),scene=props)
    bpy.data.images.remove(image)
    baked=bpy.data.images.load(str(outdir/'Coachwork.png'))
    baked.pack()
    mats={}
    for name,(m,r,e) in FINISH.items():
        mat=bpy.data.materials.new(name)
        mat.use_nodes=True
        nodes=mat.node_tree.nodes
        p=nodes.get('Principled BSDF')
        p.inputs['Roughness'].default_value=r
        p.inputs['Metallic'].default_value=m
        field=nodes.new('ShaderNodeTexImage')
        field.image=baked
        field.location=(-390,260)
        mat.node_tree.links.new(field.outputs[0],p.inputs['Base Color'])
        if name in ('Deck','Flank','Blue','Azur','Glint','Navy','Caliper','Stop','Projector','Amber','Reflect'):
            p.inputs['Coat Weight'].default_value=.57
            p.inputs['Coat Roughness'].default_value=.18
        if e:
            p.inputs['Emission Strength'].default_value=e
            mat.node_tree.links.new(field.outputs[0],p.inputs['Emission Color'])
        if name in ('Seat','Cognac','Rubber','Blue','Flank','Deck','Tyre','Tread','Carbon','Dash'):
            noise=nodes.new('ShaderNodeTexNoise')
            noise.inputs['Scale'].default_value=480
            noise.inputs['Detail'].default_value=2.3
            noise.location=(-605,-80)
            bump=nodes.new('ShaderNodeBump')
            bump.location=(-292,-62)
            bump.inputs['Strength'].default_value=.135 if name in ('Seat','Cognac','Tyre','Rubber') else .035
            bump.inputs['Distance'].default_value=.002
            mat.node_tree.links.new(noise.outputs['Fac'],bump.inputs['Height'])
            mat.node_tree.links.new(bump.outputs['Normal'],p.inputs['Normal'])
        mats[name]=mat
    return mats
