"""Astra Pro. Original reusable materials authored for the in-game RGB renderer."""
import bpy
import numpy as np
from pathlib import Path

def atlas(folder):
    # All colour fields are authored in display colour then converted to linear
    # for the Blender colour buffer. No stock images or fonts are needed.
    W=512
    y,x=np.mgrid[0:W,0:W]
    u=(x+.5)/W
    v=(y+.5)/256
    rng=np.random.default_rng(81532)
    def g(a,w): return np.exp(-np.square(a/w))
    def grad(stops,t):
        return np.stack([np.interp(t,[s[0] for s in stops],[s[1][k] for s in stops]) for k in range(3)],axis=-1)
    def bands(t):
        return (.36+.6*g(t-.22,.045)+.82*g(t-.72,.082)+.40*g(t-.88,.02)
                +.27*g(t-.37,.095)-.26*g(t-.52,.11)+.09*np.cos(17*t))
    def times(rgb,f):return np.array(rgb)*(np.asarray(f)[:,:,None])
    def paint(m,c):rgb[m]=c if np.ndim(c)<3 else c[m]
    grain=rng.normal(0,1,(W,W))
    brushed=rng.normal(0,1,(W,1))
    # Symmetric blue ceramic shells, two vertical channels, a split arrow and
    # winged four-point star. Broad highlights remain legible on a 40px pack.
    arc=.46+.64*g(u-.36,.087)+.49*g(u-.68,.067)+.19*g(u-.54,.22)+.20*g(u-.12,.04)
    shade=(.58+.42*g(v-.59,.58)+.03*g(v-.862,.025))*(arc+.05*np.cos(13*v+2*u))
    rgb=times([29,100,188],shade)
    d=np.abs(u-.5)
    paint(d>.364,times([27,47,82],shade))
    paint((d>.256)&(d<.321),times([17,50,99],shade))
    paint((d>.249)&(d<.259),times([148,187,209],shade))
    paint((d>.113)&(d<.190)&(v>.10)&(v<.925),times([24,72,142],shade))
    for k in [-1,1]:
        a=(u-.5)*k
        for t in [.082,.244,.347]:
            t=t+.014*np.clip((v-.52)*10,0,1)
            paint(np.abs(a-t)<.0025,[10,26,52])
            paint(np.abs(a-t-.0035)<.0017,times([96,170,205],shade))
            for j in [.18,.47,.74,.875]:
                r=np.hypot((a-t-.011)*1.46,v-j)
                paint(r<.009,[9,21,36])
                paint(r<.0055,[174,189,207])
        for i in range(9):
            seg=a-.15
            ln=v-.228-.031*i-seg*1.12
            paint((np.abs(seg)<.028)&(abs(ln)<.012),[10,30,51])
            paint((np.abs(seg)<.025)&(abs(ln-.009)<.003),[89,136,177])
    paint((d<.059)&(v>.145)&(v<.87),times([16,54,121],shade))
    for h in [.048,.105,.882,.951]:
        paint(abs(v-h)<.004,[12,29,53])
        paint(abs(v-h+.008)<.0024,times([169,205,225],shade))
    # Painted vertical keel and stepped feathers.
    ivory=times([224,236,215],.84+.18*np.clip(shade,.25,1.3))
    gold=times([255,177,49],.85+.22*shade)
    paint((d<.011)&(v>.18)&(v<.835),ivory)
    paint((d<.030)&(d>.016)&(v>.183)&(v<.37),gold)
    paint((d<.054)&(v>.385)&(v<.833),times([13,49,94],shade))
    for i in range(3):
        q=v-.44-i*.044-d*1.24
        paint((d<.064-.008*i)&(q>0)&(q<.026),gold if i==0 else ivory)
    f=np.sqrt(d/.072)+np.sqrt(abs(v-.672)/.174)
    paint(f<1.23,[9,37,77])
    paint(f<1.1,ivory)
    paint(f<.84,gold)
    paint(f<.51,[247,250,231])
    for yy in [.279,.788]:
        n=abs(v-yy)
        paint((d>.19)&(d<.23)&(n<.012),[230,173,72])
        paint((d>.19)&(d<.23)&(n<.008)&((x%6)<3),[9,28,46])
    # Small stencilled serial A-02, plus hand-cut inspection stripes.
    font={'A':['010','101','111','101','101'],'-':['000','000','111','000','000'],
          '0':['111','101','101','101','111'],'2':['111','001','111','100','111']}
    paint((d<.044)&(abs(v-.243)<.032),[14,34,58])
    for n,c in enumerate('A-02'):
        for j,row in enumerate(font[c]):
            for k,bit in enumerate(row):
                if bit=='1':
                    paint((x//2==120+n*4+k)&(y//2==33-j),[227,237,221])
    # Narrow circumferential burnished finishes. The middle of each strip is
    # safe to sample independently of the tank image or its neighbouring bands.
    for index,name in enumerate(['steel','brass','black','cyan','heat','blue','ivory','rubber']):
        mask=(y//32==8+index)
        a=np.clip(((y%32)-2)/27.,0,1)
        edge=.82+.17*np.sin(np.pi*a)+.25*g(a-.87,.07)-.20*g(a-.075,.047)
        s=(.42+bands(u)*.71)*edge
        if name=='steel': mat=times([154,179,201],s)
        if name=='brass': mat=times([244,163,61],s+.06)+times([15,23,29],g(u-.72,.049))
        if name=='black': mat=times([48,67,91],s**1.35)
        if name=='cyan': mat=grad([(0,[11,105,193]),(.26,[26,202,255]),(.48,[185,255,255]),(.75,[54,221,255]),(1,[6,121,217])],a)
        if name=='heat':
            mat=grad([(0,[23,29,45]),(.22,[41,58,101]),(.4,[92,66,100]),(.59,[176,111,55]),(.80,[144,128,112]),(1,[81,103,127])],a+.033*np.cos(u*68))
            mat*=np.expand_dims(s*.90,2)
        if name=='blue': mat=times([34,96,164],s)
        if name=='ivory': mat=times([215,210,177],s)
        if name=='rubber': mat=times([24,31,42],.61+s*.40+.16*np.sin(u*364+a*11))
        paint(mask,mat)
    # Minute edge wear, brushing, chips and hairline scratches on the solids.
    noisy=(y//32!=11)&(y//32!=15)
    grime=(np.sin(x*.079+y*.01)*np.sin(.12*y-x*.05))
    rgb+=np.where(noisy,grain*2.15+brushed*2.45+grime*1.8,0)[:,:,None]
    for _ in range(630):
        i,j=rng.integers(0,W-11,2)
        if 352<=j<=383:continue
        n=rng.integers(1,11)
        slope=rng.choice([.12,-.16,-.45,.31])
        scratch=(j+(np.arange(n)*slope).astype(int),i+np.arange(n))
        rgb[scratch]=rgb[scratch]*.69+np.asarray([192,207,218])*.31
    rgb=np.round(np.clip(rgb,0,255)/3)*3
    pix=np.ones((W,W,4),dtype='float32')
    pix[:,:,:3]=rgb/255
    im=bpy.data.images.new('Astra | Flight enamel and heat-treated alloys',width=W,height=W,alpha=False)
    im.colorspace_settings.name='sRGB'
    im.pixels.foreach_set(pix.ravel())
    im.update()
    dest=Path(folder)/'Astra Surface.png'
    im.filepath_raw=str(dest)
    im.file_format='PNG'
    im.save()
    im.pack()
    im.filepath_raw='//Astra Surface.png'
    print('Packed RGB atlas',len(im.packed_file.data))
    mat={}
    specs=[('tank','Cobalt | aerospace enamel',.32,.30),
           ('steel','Titanium | brushed',.72,.29),('brass','Satin gold | anodized',.66,.25),
           ('black','Graphite | forged',.49,.42),('cyan','Argon | plasma',.12,.25),
           ('heat','Inconel | heat tint',.72,.30),('blue','Cobalt | trim',.46,.34),
           ('ivory','Bone | ceramic',.1,.42),('rubber','Carbon | woven',.05,.62)]
    for key,label,metal,rough in specs:
        m=bpy.data.materials.new(name=label)
        m.use_nodes=True
        bsdf=m.node_tree.nodes.get('Principled BSDF')
        bsdf.inputs['Roughness'].default_value=rough
        bsdf.inputs['Metallic'].default_value=metal
        if key=='cyan':
            bsdf.inputs['Emission Color'].default_value=(.012,.47,1,1)
            bsdf.inputs['Emission Strength'].default_value=1
        tex=m.node_tree.nodes.new('ShaderNodeTexImage')
        tex.image=im
        tex.interpolation='Linear'
        tex.location=(-460,355)
        m.node_tree.links.new(tex.outputs['Color'],bsdf.inputs['Base Color'])
        mat[key]=m
    return mat
