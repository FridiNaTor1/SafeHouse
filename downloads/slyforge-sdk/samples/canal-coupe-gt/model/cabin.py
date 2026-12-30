"""Cockpit trim, bucket seats, and the six real motion channels."""
from coach import *
from lighting import emblem
INNER='04 • Cabin'
KIN='07 • Instruments'
def bucket(k):
    x=-.32 if k<0 else .344
    p=part('bucket_'+('driver' if k<0 else 'passenger'),INNER)
    # Padded inset, exposed runners and lower bolsters. The compressed centre is the seat anchor.
    for sign in (-1,1):
        p.box((x+sign*.148,.666,-.236),(.041,.104,.558),'DarkSteel')
    p.softbox((x,.71,-.287),(.509,.124,.568),'Oxblood',.046,main=1)
    us=seq(9,-1,1)
    zs=seq(7,-.528,-.012)
    cushion=[[V((x+.187*u,.781+.017*u*u+.035*(z+.53)**2/.25,z)) for u in us] for z in zs]
    p.patch(cushion,'Seat',Y)
    p.strip(cushion[-1],[v-Y*.102-Z*.027 for v in cushion[-1]],'Cognac',Z)
    # Continuous leather shell and a narrow contrast piping line.
    lats=[(.725,-.515,.2),(.82,-.523,.224),(.915,-.548,.22),(1.035,-.579,.215),(1.126,-.606,.227),(1.176,-.635,.186),(1.195,-.647,.142)]
    lay=[[V((x+u*w,y,z+.046*u*u)) for u in us] for y,z,w in lats]
    hull=[[a-Z*.073 for a in row] for row in lay]
    p.patch(lay,'Seat',Z)
    p.patch(hull,'Onyx',-Z)
    p.strip(lay[-1],hull[-1],'Cognac',Y)
    for s in (-1,1):
        n=X*s
        idx=-1 if s>0 else 0
        out=[row[idx] for row in lay]
        inside=[row[idx] for row in hull]
        p.strip(out,inside,'Saddle',n)
        p.pipe([pt+V((s*.005,.0,.036)) for pt in out],[.047,.062,.060,.056,.052,.045,.032],'Cognac',8,cap=True)
        p.pipe([pt+V((-s*.021,.0,.086)) for pt in out],.0035,'Thread',4)
        lower=[(x+s*.21,y,z) for z,y in ((-.477,.805),(-.302,.816),(-.101,.826),(-.038,.785))]
        p.pipe(lower,[.055,.065,.061,.043],'Cognac',8,cap=True)
        p.pipe([V(a)+V((-.038*s,.032,0)) for a in lower],.0034,'Thread',4)
        p.post((x+s*.072,1.173,-.627),(x+s*.072,1.284,-.658),.012,'Alloy',7)
        p.lens([V((x+s*dx,y,z)) for dx,y,z in ((.035,1.075,-.579),(.127,1.076,-.561),(.134,1.129,-.578),(.044,1.127,-.598))],Z,.009,'Saddle','Pitch',shrink=.72)
    p.softbox((x,1.297,-.65),(.303,.167,.11),'Cognac',.049,Quaternion(X,-.148),segments=2)
    p.softbox((x,1.306,-.701),(.264,.141,.037),'Panel',.017,Quaternion(X,-.149),segments=2)
    p.lens([(x+dx,y,z) for dx,y,z in ((-.066,1.281,-.588),(.066,1.281,-.588),(.068,1.317,-.591),(-.068,1.317,-.591))],
           Z,.004,'Oxblood','Script',[(0,0),(1,0),(1,1),(0,1)],.944)
    p.pipe([(x+k*.235,.748,-.513),(x+k*.24,1.025,-.59),(x+k*.263,1.19,-.678)],.016,'Panel',5)
    p.softbox((x-k*.245,.774,-.384),(.049,.073,.065),'Onyx',.011,segments=1)
    p.box((x-k*.245,.814,-.384),(.038,.011,.036),'Caliper')
def tunnel():
    p=part('gearbox_trim',INNER)
    p.softbox((0,.617,-.03),(.158,.083,.977),'Panel',.032,segments=2,main=1)
    p.softbox((0,.662,-.138),(.142,.018,.247),'Metal',.008,segments=1,main=1)
    p.lathe((0,.662,-.105),Y,[(.057,0),(.054,.011),(.039,.032),(.033,.049),(.026,.058)],['Onyx','Dash','Panel','Dash'],12)
    p.softbox((0,.702,-.452),(.156,.148,.258),'Cognac',.029,segments=1,main=1)
    p.pipe([(.042,.692,.047),(.038,.763,.122),(.038,.786,.242)],.012,'Panel',6)
    p.post((.038,.785,.21),(.038,.796,.263),.011,'Silver',6)
    for y in (.70,.761,.829):
        p.softbox((0,y,.420),(.171,.056,.122),'Panel',.017,Quaternion(X,.174),segments=1)
        for k in (-1,1):
            p.post((k*.052,y,.365),(k*.052,y,.348),.016,'Metal',6)
            p.box((k*.046,y+.006,.339),(.004,.012,.006),'Ice')
    c=V((0,.665,-.105));p=part('gt_selector',KIN,c)
    p.post(c,c+Y*.149,.014,'Alloy',10)
    p.ellipsoid(c+Y*.155,(.041,.039,.037),'Onyx',12,6)
    p.lathe(c,Y,[(.038,.143),(.042,.148),(.042,.16),(.039,.169)],'Brass',12)
    p.disc(c+Y*.193,Y,.017,'Metal',10)
def instrument_panel():
    p=part('instrument_panel',INNER)
    p.softbox((0,.834,.539),(1.45,.204,.295),'Dash',.066,segments=2,main=0)
    p.softbox((0,.815,.412),(1.382,.118,.100),'Cognac',.035,segments=1,main=2)
    p.softbox((0,.914,.576),(1.476,.127,.212),'Panel',.051,segments=1,main=0)
    for k in (-1,1):
        line=[(k*x,.865,.347+.016*x*x) for x in (.12,.45,.611,.68)]
        p.pipe(line,.008,'Brass',5)
        for x in (.135,.606):
            c=V((k*x,.89,.385))
            p.lathe(c,-Z,[(.046,0),(.049,.014),(.045,.033),(.041,.036),(.038,.025)],['Onyx','Metal','Silver','Panel'],16)
            p.disc(c-Z*.026,-Z,.041,'Pitch',16)
            for i in (-1,0,1):
                p.box(c+Y*(.014*i)-Z*.034,(.062,.003,.012),'Alloy')
    p.lens([(-.085,.864,.350),(.085,.864,.350),(.086,.95,.383),(-.086,.95,.383)],-Z,.01,'Metal','Script',[(1,0),(0,0),(0,1),(1,1)],.87)
    for i in range(5):p.box(((i-2)*.028,.831,.361),(.018,.009,.009),'Caliper' if i==2 else 'Onyx')
    # One curved hood surrounds a left and right chronometer.
    center=V((-.33,.965,.527))
    axis=V((0,-.28,.96))
    up=V((0,.96,.28))
    rr=seq(14,0,pi)
    for x in (-.388,-.272):
        a=V((x,1.123,.505))
        p.post(a+axis*.112,a+axis*.012,.056,'Onyx',24)
        p.lathe(a,-axis,[(.054,-.063),(.056,-.014),(.056,.003),(.051,.003),(.048,-.005)],['Onyx','Metal','Brass','DarkSteel'],24)
        p.disc(a+axis*.005,-axis,.05,'Dial',24,ex=X,ey=up)
        p.post(a+axis*.012,a-axis*.006,.008,'Metal',10)
        name='gt_speed_needle' if x<-.33 else 'gt_rpm_needle'
        arrow=part(name,KIN,a)
        radial=X*(sqrt(3)/2)-up*.5
        side=up*(sqrt(3)/2)+X*.5
        arrow.polygon([a-radial*.009-side*.004-axis*.003,a+radial*.043-axis*.003,a-radial*.009+side*.004-axis*.003],'Red' if x<-.33 else 'LED',-axis)
    pts=[[center+V((.177*cos(t),.262*sin(t),0))+Z*z for t in rr] for z in (-.023,.133)]
    p.patch(pts,'Dash',lambda j,i:V((cos((rr[i]+rr[i+1])*.5),sin((rr[i]+rr[i+1])*.5),0)))
    p.pipe(pts[0],.011,'Onyx',6)
    p.polygon(pts[-1],'Panel',Z)
    p.polygon([pt+Z*.064 for pt in pts[0]],'Panel',-Z)
    # Pull the gauge faces clear of the binnacle.
    p.box((-.33,1.003,.57),(.293,.143,.143),'Panel')
def controls():
    axis=V((0,-.28,.96));up=V((0,.96,.28))
    center=V((-.33,1.055,.315))
    fixed=part('column_and_stalks',INNER)
    fixed.post(center,center+axis*.212,.051,'Panel',18,.076)
    fixed.post(center+axis*.023,center+axis*.082,.074,'Dash',16,.071)
    for i in (-1,1):
        q=center+axis*.064+X*(i*.165)+up*.021
        fixed.pipe([center+axis*.05+X*(i*.04),q],[.012,.013],'Panel',7)
        fixed.post(q-X*i*.016,q+X*i*.029,.017,'Panel',7)
    p=part('gt_steering',KIN,center)
    def point(phi,r=.143,depth=0):return center+(cos(phi)*X+sin(phi)*up)*r+axis*depth
    p.pipe([point(t) for t in seq(40,0,2*pi)[:-1]],.0177,'Onyx',7,loop=True)
    for i in (-1,1):
        theta=pi*.5*(1-i)
        p.pipe([point(t) for t in seq(9,theta-.522,theta+.522)],.0196,'Cognac',8)
        for sg in (-1,1):
            p.pipe([point(t) for t in (theta+sg*.519,theta+sg*.561)],.0195,'Gold',8)
    for t in (.23,pi-.23,-pi/2):
        pts=[point(t+sg*.42,.042,-.011) for sg in (-1,1)]+[point(t+sg*.134,.139,.002) for sg in (1,-1)]
        p.lens(pts,-axis,.006,'Metal','Carbon',shrink=.77)
    p.pipe([point(t) for t in (pi*.5-.056,pi*.5+.056)],.0185,'Amber',8)
    p.post(center+axis*.02,center-axis*.018,.053,'Onyx',20,.043)
    p.lathe(center,-axis,[(.045,.014),(.045,.019),(.041,.023)],'Gold',18)
    p.disc(center-axis*.024,-axis,.041,'Panel',20)
    emblem(p,center-axis*.027,.5,-axis)
    for x,f in ((-.232,'gt_accelerator'),(-.414,'gt_brake')):
        c=V((x,.77,.415));q=part(f,KIN,c)
        p0=c+V((0,-.094,-.06))
        q.post(c,p0,.009,'DarkSteel',6)
        size=.052 if x>-.30 else .073
        q.softbox(p0,(size,.057,.015),'Alloy',.006,Quaternion(X,.06),1)
        for t in (-.016,0,.016):
            q.box(p0+V((0,t,-.008)),(size*.77,.005,.006),'Onyx')
def assemble():
    for k in (-1,1):bucket(k)
    tunnel()
    instrument_panel()
    controls()
