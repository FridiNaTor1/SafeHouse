"""Canal GT 07 • hand-laid body lofts. No third-party models, textures or badges."""
from coach import *
FRONT=2.025
TAIL=-2.025
BACK=-.706
DOOR=.635
XC=.91
RAD=.36
TRACK=(-1.15,1.21)
ARCH=.426
RIDE=.218
WAIST=.461
DASH=.652
WIDTH=[(-2.025,.790),(-1.994,.871),(-1.935,.953),(-1.815,1.002),(-1.52,1.05),(-1.15,1.071),(-.87,1.042),(-.70,.985),(-.446,.917),(-.175,.887),(.21,.89),(.56,.928),(.704,.966),(.91,1.033),(1.21,1.067),(1.53,1.055),(1.804,1.002),(1.936,.935),(1.998,.84),(2.025,.745)]
CROWN=[(-2.025,.825),(-1.99,.89),(-1.90,.931),(-1.744,.902),(-1.42,.938),(-.91,.982),(-.706,.961),(-.49,.930),(.03,.887),(.51,.91),(.67,.928),(.76,.922),(1.12,.864),(1.45,.801),(1.78,.728),(1.92,.687),(2.025,.625)]
SHOULDER=[(-2.025,.822),(-1.954,.887),(-1.78,.938),(-1.57,.988),(-1.21,1.043),(-.98,1.036),(-.706,.973),(-.394,.899),(-.031,.853),(.255,.876),(.57,.917),(.71,.95),(1.036,.987),(1.265,.99),(1.53,.929),(1.78,.801),(1.925,.701),(2.025,.635)]
def width(z):return spline(z,WIDTH)
def crest(z):return spline(z,CROWN)
def belt(z):return spline(z,SHOULDER)
def sill(z):return RIDE+.017*(1-cos(z*1.35))+.038*clip((abs(z)-1.5)/.5)
def base(z):
    r=min(abs(z-k) for k in TRACK)
    if r<ARCH-.000001:return .36+mathsqrt(ARCH*ARCH-r*r)
    return sill(z)
def mathsqrt(t):return sqrt(max(t,0.0))
def height(u,z):
    return spline(abs(u),[(0,crest(z)),(.34,crest(z)-.016),(.58,crest(z)-.032),(.739,mix(crest(z),belt(z),.70)-.018),(.865,belt(z)),(.948,belt(z)-.018),(1,belt(z)-.074)])
def face_x(z,y):
    # Section from the accent ridge above the sill to the top of the flared wing.
    rel=clip((y-sill(z))/(height(1,z)-sill(z)))
    scoops=exp(-((z+.14)/.56)**4)
    archweight=1-clip((min(abs(z-cent) for cent in TRACK)-.28)/.40)
    r=spline(rel,[(0,-.077),(.10,-.032),(.23,-.025),(.43,-.048*scoops-.012),(.655,-.017),(.79,.005),(.93,.010),(1,0)])
    return width(z)+r*(1-.83*archweight)
def side(sign,z,y,add=0):return V((sign*(face_x(z,y)+add),y,z))
def top(sign,z,u,dy=0):return V((sign*width(z)*u,height(u,z)+dy,z))
def flank(sign,z,u,dstart=None):
    cap=height(1,z)
    begin=base(z) if dstart is None else dstart
    return side(sign,z,mix(begin,cap,u))
def paintcoords(p):
    # Preserve the reflections below the shoulder and leave room for
    # the tops of the wheel arches without clipping them to a line.
    v=(p.y-.17)/.84
    if v>.90:v=1.-.01/(v-.80)
    return (clip((p.z-TAIL)/(FRONT-TAIL)),clip(v))
def hoodcoords(p):return (clip(.5+.5*p.x/1.065),clip((p.z-TAIL)/(FRONT-TAIL)))
def flank_grid(m,sign,zs,door=False):
    vs=[0,.092,.225,.45,.707,.91,1]
    pts=[[flank(sign,z,t,WAIST if door else None) for z in zs] for t in vs]
    m.patch(pts,'Flank',sign*X,[[paintcoords(v) for v in row] for row in pts])
def caps(p,sign,zs,door=False):
    # Outer shoulder curls over into a real cockpit, open at both sides.
    us=[1,.97,.948,.865,.801,.739]
    pts=[]
    for u in us:
        row=[]
        for z in zs:
            v=top(sign,z,u)
            if door:
                v.x=mix(v.x,sign*.77,clip((.865-u)/.126))
                v.y=mix(v.y,belt(z)-.050,clip((.865-u)/.126))
            row.append(v)
        pts.append(row)
    p.patch(pts,'Flank',V((sign*.48,1,0)),[[paintcoords(v) for v in row] for row in pts])
def filltop(p,zs):
    ss=[-.739,-.673,-.58,-.451,-.34,-.224,-.149,0,.149,.224,.34,.451,.58,.673,.739]
    pts=[[top(1,z,u) for u in ss] for z in zs]
    p.patch(pts,'Deck',Y,[[hoodcoords(v) for v in row] for row in pts])
def shell():
    body=part('chassis')
    strips=part('rockers','02 • Exterior details')
    trim=part('body_liners','02 • Exterior details')
    wing=part('front_clamshell')
    tail=part('rear_clamshell')
    sectors={}
    for c in TRACK:
        arch_z=[c+ARCH*cos(t) for t in seq(16,pi,0)]
        zs=sorted(arch_z+[c-ARCH-.016,c+ARCH+.016])
        if c<0:
            # Keep the trailing end of the door clear of the rear tyre.
            zs=[TAIL,-2.015,-1.994,-1.965,-1.935,-1.886,-1.815,-1.71,-1.63]+zs+[BACK]
            metal=tail
        else:
            zs=[DOOR,.68,.722]+zs+[1.696,1.757,1.806,1.868,1.916,1.961,1.998,2.016,FRONT]
            metal=wing
        zs=sorted(set(round(k,7) for k in zs))
        sectors[c]=zs
        filltop(metal,zs)
        for k in (-1,1):
            flank_grid(body,k,zs);caps(metal,k,zs)
            # Lip, liner and returned edge around each tyre.
            edges=[(c-ARCH,sill(c-ARCH))]+[(c+ARCH*cos(t),.36+ARCH*sin(t)) for t in seq(16,pi,0)]+[(c+ARCH,sill(c+ARCH))]
            rim=[side(k,z,y,.004) for z,y in edges]
            liner=[V((k*.66,y-.012,z)) for z,y in edges]
            trim.strip(rim,liner,'Onyx',lambda j,i:V((0,.36-edges[i][1],c-edges[i][0])))
            trim.polygon(liner,'Pitch',X*k)
            # A rolled edge, never a sphere embedded in the fender.
            trim.pipe(rim,.013,'Navy',4)

            for s in (-1,1):
                f=c+ARCH*s
                p0,p1=side(k,f,sill(f)),side(k,f,.36)
                trim.strip([p0,p1],[p0-X*(k*.34),p1-X*(k*.34)],'Onyx',-s*Z)
            # Soft character line longitudinally across the flank.
            stripes=[top(k,z,.950,.003) for z in zs]
            trim.pipe(stripes[::2],.0042,'Glint',3)
    # Continuous underbody, sill, door jambs and moulded step.
    zs=seq(9,BACK,DOOR)
    for k in (-1,1):
        rings=[[side(k,z,mix(sill(z),WAIST,t)) for z in zs] for t in (0,.25,.49,1)]
        strips.patch(rings,'Flank',X*k,[[paintcoords(p) for p in ring] for ring in rings])
        ss=[side(k,z,WAIST) for z in zs]
        inner=[V((k*.665,.438,z)) for z in zs]
        strips.strip(ss,inner,'Carbon',Y)
        strips.strip(inner,[p-Y*.16 for p in inner],'Onyx',-k*X)
        strips.pipe([side(k,z,WAIST-.039,.008) for z in zs],.012,'Navy',5)
        strips.pipe([side(k,z,sill(z)+.083,.022) for z in zs],.012,'Gold',5)
        splitter=[side(k,z,sill(z)+.02,.054) for z in zs]
        strips.patch([[side(k,z,sill(z)+.091,.002) for z in zs],splitter,[v-X*k*.115-Y*.052 for v in splitter]],'Carbon',k*X-Y*.06)
        for z,c in ((BACK,1),(DOOR,-1)):
            cut=[side(k,z,WAIST),side(k,z,.64),top(k,z,1),top(k,z,.948),top(k,z,.87),top(k,z,.739),V((k*.663,.801,z)),V((k*.63,.455,z))]
            strips.polygon(cut,'Navy',c*Z,[(i/(len(cut)-1),.6) for i in range(len(cut))])
            strips.pipe(cut,.012,'Panel',5)
        # Recessed intake at the trailing edge of the cockpit.
        shape=[(-.776,.549),(-.736,.644),(-.727,.80),(-.762,.826),(-.864,.812)]
        pts=[side(k,z,y,.016) for z,y in shape]
        strips.lens(pts,k*X,.007,'Onyx','Grille',[(0,0),(.68,.1),(1,.79),(.47,1),(.03,.94)],.83)
        for h in (.675,.718,.76):
            strips.pipe([side(k,-.807,h,.023),side(k,-.749,h+.009,.026)],.005,'Alloy',4)
    # Floor from nose to stern and a dark inner tub.
    pts=[[V((k*.66,sill(z)+.015,z)) for k in (-1,1)] for z in (TAIL,-1.76,-.8,0,.8,1.76,FRONT)]
    body.patch(pts,'Onyx',-Y)
    for a,b in ((TAIL,TRACK[0]-ARCH),(BACK,DOOR),(TRACK[1]+ARCH,FRONT)):
        for k in (-1,1):
            zz=seq(7,a,b)
            body.strip([side(k,z,sill(z)) for z in zz],[V((k*.64,sill(z)+.017,z)) for z in zz],'Onyx',-Y)
    body.box((0,.503,0),(1.438,.183,1.47),'Onyx')
    body.box((0,.604,-.03),(1.38,.026,1.31),'Rubber')
    body.box((0,.708,-.724),(1.565,.443,.081),'Dash')
    body.box((0,.664,.653),(1.525,.412,.12),'Onyx')
    body.box((0,.57,.97),(1.24,.386,.632),'Pitch')
    # Close all end sections before the fascia overlays.
    for s,z in ((-1,TAIL),(1,FRONT)):
        for k in (-1,1):
            rr=[top(k,z,u) for u in seq(12)]
            ll=[V((p.x*(width(z)-.074)/width(z),sill(z),z)) for p in rr]
            body.patch([ll,rr],'Blue',Z*s)
            body.polygon([rr[-1],side(k,z,.437),side(k,z,sill(z)),ll[-1]],'Navy',Z*s)
    return sectors
def make_door(k):
    label='left' if k<0 else 'right'
    hinge=label+'_door_hinge'
    pivot=V((k*.877,.673,DOOR))
    attach(hinge,pivot,'hinge')
    panel=part(label+'_door','01 • Coachwork',pivot,hinge)
    detail=part(label+'_interior_trim','04 • Cabin',pivot,hinge)
    handle=part(label+'_hardware','02 • Exterior details',pivot,hinge)
    zs=seq(13,BACK+.0055,DOOR-.0055)
    flank_grid(panel,k,zs,True);caps(panel,k,zs,True)
    rim=[V((k*.77,belt(z)-.050,z)) for z in zs]
    dot=[V((k*.712,belt(z)-.055,z)) for z in zs]
    inner=[V((k*.702,.495,z)) for z in zs]
    detail.strip(rim,dot,'Cognac',Y)
    detail.patch([inner,[mix(a,b,.80) for a,b in zip(inner,dot)],dot],'Dash',-k*X)
    panel.strip(inner,[side(k,z,WAIST) for z in zs],'Panel',-Y)
    for i,axis in ((0,-Z),(-1,Z)):
        z=zs[i]
        panel.polygon([side(k,z,WAIST),side(k,z,.638),top(k,z,1),top(k,z,.946),top(k,z,.865),rim[i],dot[i],inner[i]],'Navy',axis)
        handle.pipe([side(k,z,WAIST),side(k,z,.604),side(k,z,height(1,z)),top(k,z,.97),top(k,z,.865),rim[i]],.0054,'Onyx',4)
    handle.pipe([top(k,z,.95,.003) for z in zs],.0052,'Glint',4)
    handle.pipe([V((k*.717,belt(z)-.05,z)) for z in zs],.009,'Saddle',5)
    detail.softbox((k*.688,.742,-.083),(.062,.066,.551),'Cognac',.022,segments=1,main=0)
    detail.pipe([V((k*.672,.749,-.14)),V((k*.649,.783,.132)),V((k*.681,.821,.205))],.012,'Silver',6)
    # Aerodynamic, flush-mounted latch. Leave the leading edge uncluttered for the swing.
    z=-.467;h=.757
    pos=side(k,z,h,.021)
    handle.ellipsoid(pos,(.022,.035,.115),'Panel',12,4)
    handle.pipe([pos+V((k*.013,0,-.093)),pos+V((k*.032,.008,-.064)),pos+V((k*.032,.012,.057)),pos+V((k*.018,.015,.083))],
                [.009,.014,.014,.011],'Metal',7,cap=True)
    # Slim swept door mirror, silver reflective backing and amber indicator.
    center=V((k*1.045,1.014,.365))
    handle.pipe([(k*.839,.87,.394),(k*.943,.909,.398),(k*.984,1.006,.399)],[.035,.027,.021],'Onyx',7)
    handle.ellipsoid(center,(.115,.051,.081),'Blue',12,6,Quaternion(Y,k*.19))
    handle.ellipsoid(center+V((-.003*k,.002,-.059)),(.094,.042,.022),'Onyx',12,4)
    handle.ellipsoid(center+V((-.003*k,.003,-.077)),(.086,.033,.011),'Reflect',12,4)
    handle.pipe([center+V((k*x,-.006,z)) for x,z in ((.035,.07),(.08,.053),(.101,.031))],.007,'Amber',5)
    return pos+X*(k*.032)+Y*.01
