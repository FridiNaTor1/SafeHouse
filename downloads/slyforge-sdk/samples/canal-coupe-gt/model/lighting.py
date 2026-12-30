"""Twin channel nose and the lights, sill and aero kit for the GT."""
from coachwork import *
DETAIL='02 • Exterior details'
OPTICS='03 • Lighting'
def front(t,h,push=0):
    return V((t,h,FRONT+.015-.270*max(0,(abs(t)-.641)/.4)**2-.032*(1.0-h/.7)+push))
def rear(t,h,push=0):
    return V((t,h,TAIL-.019+.194*max(0,(abs(t)-.655)/.4)**2+.027*abs(h-.59)-push))
def ridge(p,coords,r,mat,count=5):
    p.pipe(coords,r,mat,count)
def screen(p,c,verts,uv,normal,mat,edge=.012,material='Metal'):
    pts=[c(x,y) for x,y in verts]
    p.polygon(pts,mat,normal,uv)
    p.pipe(pts,edge,material,n=6,loop=True)
def emblem(p,pt,s=1,axis=Z):
    pt=V(pt);u,v,_=basis(axis);n=V(axis).normalized()
    nodes=[pt+u*(s*a)+v*(s*b) for a,b in [(-.066,.025),(-.048,-.010),(0,-.047),(.048,-.010),(.066,.025),(0,.035)]]
    p.lens(nodes,n,.008*s,'Gold','Navy',shrink=.8)
    p.pipe([pt+(n*.013+u*x+v*y)*s for x,y in ((.034,.009),(0,-.017),(-.034,.009))],.005*s,'Gold',5)
def nose():
    p=part('front_air_dam',DETAIL)
    lamp=part('matrix_headlamps',OPTICS)
    badge=part('foredeck_trim',DETAIL)
    xx=[-1.024,-1.005,-.986,-.935,-.882,-.824,-.765,-.708,-.6,-.45,-.27,0,.27,.45,.6,.708,.765,.824,.882,.935,.986,1.005,1.024]
    rows=[(.214,.007),(.226,.060),(.264,.071),(.313,.002),(.485,.021),(.545,.052),(.603,.028),(.647,-.03)]
    pts=[[front(x,h+.056*abs(x)**2.4,d) for x in xx] for h,d in rows]
    # The nose faces +Z. Unwrap across its width, with matching grain
    # on either side of the centre blade and a continuous return.
    tex=[[(.74+.21*abs(q.x)/xx[-1],paintcoords(q)[1]) for q in row] for row in pts]
    p.patch(pts,lambda j,i:'Carbon' if j==0 else 'Flank',Z,tex)
    for k,i in ((-1,0),(1,-1)):
        edge=[row[i] for row in pts]
        ends=[side(k,1.695,min(q.y,height(1,1.695))) for q in edge]
        ret=[[q,mix(q,e,.56)+X*(k*.014),e,e-X*(k*.064)] for q,e in zip(edge,ends)]
        join=paintcoords(ends[0])[0]
        us=(.95,mix(.95,join,.56),join,join-.064/(FRONT-TAIL))
        p.patch(ret,'Flank',k*X,[[(u,paintcoords(q)[1]) for u,q in zip(us,row)] for row in ret])
        p.strip(ret[-1],[q+Y*.037-X*(k*.059) for q in ret[-1]],'Blue',Y)
    # Continuous aero splitter with an inset brass fillet.
    p.strip(pts[0],[q-Z*.19 for q in pts[0]],'Carbon',-Y)
    p.pipe(pts[1],.015,'Carbon',5)
    p.pipe([a+Z*.009 for a in pts[2]],.006,'Gold',5)
    # A recessed V and its distinctive low centre blade.
    pentagon=[(-.532,.539),(-.448,.371),(-.359,.321),(0,.296),(.359,.321),(.448,.371),(.532,.539),(.34,.552),(0,.535),(-.34,.552)]
    rim=[front(t,h,.072) for t,h in pentagon]
    inner=[front(t*.933,.428+(h-.428)*.80,.056) for t,h in pentagon]
    uv=[(.5+t*.91,clip((h-.292)*3.76)) for t,h in pentagon]
    p.lens(rim,Z,0,'Onyx','Grille',uv,inner=inner)
    p.pipe(rim,.010,'DarkSteel',6,loop=True)
    p.pipe([front(x,.344+.071*(x/.409)**2,.077) for x in seq(14,-.41,.41)],.009,'Gold',5)
    for h in (.427,.471,.513):
        p.pipe([front(x,h,.059) for x in (-.400,0,.400)],.005,'DarkSteel',4)
    for k in (-1,1):
        # Brake cooling pocket and turning vane.
        corners=[(.579,.518),(.714,.545),(.943,.549),(.950,.396),(.905,.344),(.609,.345),(.532,.374)]
        outer=[front(k*x,h,.075) for x,h in corners]
        inner=[front(k*(.735+(x-.735)*.813),.44+(h-.44)*.774,.059) for x,h in corners]
        p.lens(outer,Z,.01,'Onyx','Grille',[(.41*(x-.53)/.435,(h-.34)/.23) for x,h in corners],inner=inner)
        p.pipe(outer,.008,'Navy',5,loop=True)
        for h in (.386,.434,.481):
            ps=[front(k*x,h+(x-.6)*.04,.080) for x in (.608,.759,.845,.907)]
            p.strip(ps,[v+Y*.015-Z*.012 for v in ps],'Alloy',Z)
            p.pipe(ps,.0055,'Onyx',4)
        # Recessed, swept-back twin projectors. All light panes are opaque.
        points=[(.458,.635,2.035),(.550,.579,2.064),(.759,.602,2.041),(.949,.672,1.965),
                (.956,.733,1.888),(.909,.798,1.792),(.763,.796,1.841),(.596,.748,1.942)]
        outline=[V((k*x,y,z)) for x,y,z in points]
        center=V((k*.734,.694,1.980))
        lamp.lens(outline,(k*.3,.55,1),.012,'Panel','Lens',[(clip((x-.458)/.498),clip((y-.579)/.22)) for x,y,z in points],.932)
        lamp.pipe(outline,.010,'Navy',5,True)
        lamp.strip(outline+[outline[0]],[pt+V((-.017*k,-.045,-.061)) for pt in outline+[outline[0]]],'Navy',smooth=False)
        for x,y,z,r in ((.614,.661,2.028,.065),(.784,.686,1.980,.057)):
            n=V((k*.24,.4,.925)).normalized()
            a=V((k*x,y,z))-.014*n
            lamp.lathe(a,n,[(r,.012),(r,.048),(r*.87,.052),(r*.71,.05)],['Onyx','Silver','Reflect'],16)
            ex,ey,_=basis(n)
            lamp.disc(a+n*.048,n,r*.86,'Lens',16)
            lamp.ellipsoid(a+n*.053,(r*.52,r*.48,.020),'Ice',10,5,Quaternion(Y,k*.24)@Quaternion(X,-.39))
        ridge(lamp,[(k*x,y,z) for x,y,z in ((.495,.652,2.063),(.58,.725,2.032),(.744,.757,1.969),(.888,.777,1.866),(.924,.741,1.908))],.015,'Ice',6)
        ridge(lamp,[(k*x,y,z) for x,y,z in ((.762,.617,2.048),(.836,.647,2.022),(.908,.681,1.973))],.009,'LED',5)
        ridge(lamp,[(k*x,y,z) for x,y,z in ((.957,.734,1.889),(.967,.749,1.826),(.971,.763,1.788))],.011,'Amber',5)
        # Hood vent blades follow the camber exactly.
        def hood(z,u,dy=0):
            return top(k,z,u,.007+dy)
        coords=[(.915,.393),(.98,.344),(1.428,.375),(1.528,.471),(1.48,.526),(1.003,.547)]
        badge.lens([hood(z,u) for z,u in coords],Y,.006,'Navy','Carbon',
                   [(u,(z-.915)*1.46) for z,u in coords],.88)
        for zz in (1.004,1.087,1.17,1.253,1.336,1.419):
            a=hood(zz,.393,.013);b=hood(zz+.014,.511,.014)
            badge.strip([a,b],[a+V((0,-.009,.034)),b+V((0,-.009,.035))],'Metal',Y)
        ridge(badge,[hood(z,.621,.006) for z in seq(14,.72,1.774)],.004,'Glint',4)
        ridge(badge,[hood(z,.649) for z in seq(14,.72,1.767)],.004,'Navy',4)
        # Side markers above the trailing wing.
        z=.836
        badge.pipe([side(k,t,.810,.015) for t in (z-.021,z,z+.147)],.011,'Amber',5)
    emblem(badge,(0,.724,1.865),1.01,(0,.976,.24))
    p.pipe([front(x,.584+.021*x*x,.051) for x in seq(10,-.479,.479)],.007,'Glint',4)
def stern():
    p=part('rear_diffuser',DETAIL)
    r=part('rear_lamp_bar',OPTICS)
    badge=part('aft_deck_trim',DETAIL)
    xs=[-1.004,-.982,-.954,-.921,-.866,-.806,-.74,-.627,-.46,-.27,0,.27,.46,.627,.74,.806,.866,.921,.954,.982,1.004]
    levels=[(.197,.007),(.229,.049),(.305,.031),(.456,.048),(.50,.051),(.605,.031),(.633,.063),(.754,.076),(.787,.067),(.815,.041),(.839,.004)]
    lines=[[rear(x,h+.046*(x*x),q) for x in xs] for h,q in levels]
    p.patch(lines,lambda j,i: ('Carbon','Onyx','Onyx','Blue','Blue','Panel','Pitch','Onyx','Blue','Blue')[j],-Z)
    p.strip(lines[0],[pt+Z*.245 for pt in lines[0]],'Carbon',-Y)
    p.pipe(lines[1],.014,'Carbon',5)
    p.pipe([q-Z*.005 for q in lines[4]],.007,'Gold',5)
    p.pipe([q-Z*.009 for q in lines[6]],.011,'Stop',6)
    p.pipe([q-Z*.011 for q in lines[7]],.010,'Red',5)
    for k in (-1,1):
        strip=[rear(k*x,.688+.075*x*x,.088) for x in (.245,.37,.584,.703,.811,.86,.923,.957)]
        r.strip([v-Y*.036 for v in strip],[v+Y*.044 for v in strip],'Stop',-Z)
        r.pipe([v+Y*.013-Z*.007 for v in strip],.0095,'Red',6)
        for x in (.69,.754,.818,.882):
            r.pipe([rear(k*(x+t*.035),.704+.064*t,.10) for t in (0,1)],.0075,'Red',5)
        # Bright reverse lens, upper indicator and a slim bumper reflector.
        r.pipe([rear(k*x,.640+.052*x*x,.093) for x in (.345,.554)],.010,'Enamel',5)
        r.pipe([rear(k*x,.814+.045*(x-.70),.098) for x in (.70,.806,.87,.914)],.0075,'Amber',5)
        r.pipe([rear(k*x,.531,.067) for x in (.63,.743,.802,.854)],.013,'Stop',6)
        for x in (.663,.827):
            pos=rear(k*x,.371,.097)
            axis=V((k*.076,0,-1)).normalized()
            p.lathe(pos,axis,[(.083,-.163),(.09,-.058),(.086,.004),(.082,.009),(.066,.006),(.064,-.048)],['Onyx','DarkSteel','Metal','Silver','Onyx'],16)
            p.disc(pos+axis*.002,axis,.068,'Pipes',16)
        p.pipe([rear(k*x,.32+.1*(x-.725)**2,.08) for x in (.533,.712,.803,.934)],.012,'Carbon',5)
        for x in (.126,.327,.508):
            p.polygon([(k*x,.158,-2.083),(k*x,.302,-2.129),(k*x,.347,-1.956),(k*x,.209,-1.734)],'Onyx',k*X)
            p.pipe([(k*x,.158,-2.083),(k*x,.302,-2.129)],.008,'DarkSteel',4)
    badge.lens([rear(x,y,.10) for x,y in ((-.289,.38),(.289,.38),(.316,.549),(-.316,.549))],-Z,.009,'Panel','Plate',
               [(1,0),(0,0),(0,1),(1,1)],.9)
    emblem(badge,(0,.721,-2.138),1.13,-Z)
    # Original perforated engine cover and two fairings behind the seat backs.
    for k in (-1,1):
        xx=[.18,.27,.39,.501,.602]
        zz=seq(9,-1.802,-1.224)
        pts=[[top(k,z,x,.016) for x in xx] for z in zz]
        badge.patch(pts,'Grille',Y)
        for z in zz[:-1]:
            e=[top(k,z,x,.024) for x in xx]
            badge.strip(e,[v+V((0,.012,.029)) for v in e],'DarkSteel',Y)
        # Raised humps transition smoothly to the wing shoulders.
        wings=[]
        for t in seq(9):
            z=-1.52+.811*t
            wing=[]
            for theta in seq(10,0,pi):
                xx=.424+(.083+.216*t)*cos(theta)
                v=top(k,z,xx,.004)
                v.y+=.19*sin(theta)*t**1.5
                wing.append(v)
            wings.append(wing)
        badge.patch(wings,'Blue',Y)
        badge.polygon(wings[-1],'Dash',Z)
    xs=seq(22,-.895,.895)
    line=[V((x,.939+.026*abs(x)**2,-1.946+.165*x*x)) for x in xs]
    badge.patch([[v+V((0,-.052,.066)) for v in line],line,[v+V((0,.018,-.044)) for v in line]],'Carbon',Y)
    for k in (-1,1):
        badge.box((k*.521,.930,-1.906),(.032,.104,.126),'Onyx',Quaternion(X,.19))
    badge.pipe(line,.008,'Glint',5)
    badge.pipe([v+Y*.021-Z*.042 for v in line],.007,'Gold',5)
