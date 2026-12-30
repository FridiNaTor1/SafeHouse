"""Original seven-fork forged wheels and fixed brake hardware."""
from coachwork import *
RIM='05 • Running gear'
def wheels():
    for k in (-1,1):
        for i,z in enumerate(TRACK):
            hub=V((k*XC,RAD,z))
            suffix=('rear' if i==0 else 'front')+('_left' if k<0 else '_right')
            # Design on one side and turn assemblies through pi about the upright axis.
            n=k*X
            p=part('wheel_'+suffix,RIM,hub)
            h=part('hub_'+suffix,RIM,hub)
            m=part('brakes_'+suffix,RIM,hub)
            N=36
            # 20-inch wheel. The face is offset into the sidewall with clear space for steering.
            section=[(.242,-.132,.0),(.285,-.137,.32),(.324,-.133,.66),(.349,-.116,1),(.358,-.099,0),
                     (.36,-.04,.3),(.36,.043,.70),(.358,.099,1),(.349,.116,0),(.324,.132,.24),
                     (.292,.139,.52),(.271,.137,.86),(.258,.132,1),(.248,.119,1),(.244,-.134,0)]
            p.lathe(hub,n,section,['Rubber']*4+['Tread']*3+['Rubber']+['Tyre']*4+['Rubber','Onyx'],N)
            outer=[(.259,-.122),(.261,.112),(.261,.137),(.254,.143),(.244,.138),(.231,.122),(.224,.083),(.222,-.124)]
            h.lathe(hub,n,outer,['Onyx','DarkSteel','Silver','Gold','Metal','DarkSteel','Onyx'],N)
            h.lathe(hub,n,[(.234,.11),(.236,.114),(.235,.119),(.23,.115)],'Brass',N)
            # Directional Y-spokes. Keep brake calipers in a separate non-spinning node.
            x1,y1,_=basis(n)
            def point(q,d,t):return hub+n*d+q*(x1*cos(t)+y1*sin(t))
            for j in range(7):
                t=2*pi*j/7
                def finger(seq):
                    a=[point(r,w,t+phi-half) for r,w,phi,half in seq]
                    b=[point(r,w,t+phi+half) for r,w,phi,half in seq]
                    c=[mix(va,vb,.38)+n*.009 for va,vb in zip(a,b)]
                    lo=[v-n*.022 for v in a];hi=[v-n*.022 for v in b]
                    h.strip(a,c,'Gold',n);h.strip(c,b,'Brass',n)
                    h.strip(lo,a,'DarkSteel');h.strip(b,hi,'DarkSteel')
                    h.strip(hi,lo,'Onyx',-n)
                finger([(.035,.12,.02,.32),(.084,.106,.064,.186),(.138,.114,.118,.123)])
                for side in (-1,1):
                    finger([(.126,.114,.106+.065*side,.075),(.17,.123,.122+.12*side,.071),(.235,.12,.121+.20*side,.044)])
                if j%2==0:
                    h.post(point(.204,.121,t+.32),point(.204,.133,t+.32),.004,'Silver',5)
            h.lathe(hub,n,[(.053,.066),(.057,.104),(.058,.132),(.051,.14),(.033,.14),(.03,.143)],['Alloy','DarkSteel','Brass','DarkSteel','Silver'],20)
            h.disc(hub+n*.141,n,.047,'Onyx',20)
            h.disc(hub+n*.144,n,.026,'Brass',16)
            for a in range(5):
                t=2*pi*a/5
                h.post(point(.043,.139,t),point(.043,.146,t),.006,'Silver',6,caps=True)
            disc=hub+n*.061
            m.disc(disc,n,.212,'Rotors',28)
            m.lathe(disc,n,[(.211,-.03),(.212,0)],'DarkSteel',28)
            m.post(hub-n*.055,hub+n*.092,.092,'DarkSteel',18)
            m.softbox(hub+n*.055+Z*(-.159 if i else .159),(.061,.227,.072),'Caliper',.023,Quaternion(X,.13),2,main=0)
            for h1 in (-.039,0,.039):
                m.box(hub+n*.088+Z*(-.158 if i else .158)+Y*h1,(.003,.009,.048),'Oxblood')
def cockpit_frame():
    s=part('windscreen_surround','02 • Exterior details')
    frame=part('rollover_bridge','02 • Exterior details')
    def wind(k,t,q=0):
        return V((k*mix(.788,.702,t),mix(.912,1.399,t)+.025*q,mix(.675,.198,t)+.049*q))
    rim=[wind(k,1,1-k*k) for k in seq(14,-1,1)]
    s.pipe(rim,.025,'Panel',8)
    s.pipe([v+Y*.018+Z*.009 for v in rim],.011,'Metal',6)
    for k in (-1,1):
        a,b=wind(k,0),wind(k,1)
        s.pipe([a-Y*.052-Z*.025,a,mix(a,b,.38)+Y*.018,b], [.050,.054,.037,.026],'Navy',8)
        s.pipe([a+Z*.052,mix(a,b,.36)+Y*.028+Z*.024,b+V((k*.012,.013,.012))],[.019,.016,.011],'Metal',6)
        s.pipe([a-Y*.011-Z*.028,b-Z*.018],.012,'Rubber',6)
        # Rear kick up on each side under the shallow targa cap.
        arc=[V((k*x,y,z)) for x,y,z in ((.809,.945,-.945),(.786,1.099,-.86),(.724,1.346,-.745),(.660,1.482,-.669),(.555,1.491,-.667))]
        frame.pipe(arc,[.083,.076,.061,.041,.039],'Navy',9)
        frame.pipe([pt+V((k*.042,.025,.031)) for pt in arc],[.032,.024,.021,.014,.012],'Metal',6)
        frame.lens([V((k*x,y,z)) for x,y,z in ((.876,.973,-1.272),(.839,.981,-.754),(.69,1.445,-.637),(.726,1.371,-.822))],k*X,.009,'Blue','Carbon',
                   [(0,0),(1,.05),(.91,1),(.613,.872)],.8)
        frame.pipe([(k*.78,1.016,-.70),(k*.667,1.416,-.624)],.038,'Onyx',6)
    # Open cockpit by design, since the current gameplay pass is fully opaque.
    # A thin solid wind deflector sits below the player's line of sight.
    profile=[wind(x,.01,1-x*x) for x in seq(16,-1,1)]
    s.pipe(profile,.034,'Onyx',7)
    s.strip(profile,[wind(x,.115,1-x*x) for x in seq(16,-1,1)],'Lens',Z+Y*.5)
    s.pipe([wind(x,.115,1-x*x) for x in seq(16,-1,1)],.005,'Alloy',4)
    for x in (-.63,.085):
        s.pipe([(x,.925,.726),(x+.173,.954,.722),(x+.514,.957,.704)],[.013,.009,.006],'Onyx',5)
    bridge=[[V((x,1.526-.054*(x/.68)**4+y,z)) for x in seq(12,-.66,.66)] for z,y in ((-.805,-.026),(-.782,-.008),(-.692,.008),(-.556,.001),(-.53,-.018))]
    frame.patch(bridge,'Blue',Y)
    frame.strip(bridge[-1],bridge[0],'Panel',-Y)
    for k in (-1,1):
        frame.polygon([row[0 if k<0 else -1] for row in bridge],'Blue',X*k)
    frame.pipe(bridge[-1],.012,'Alloy',6)
    frame.pipe([v-Z*.005 for v in bridge[0][3:10]],.012,'Red',6)
    # Small centre mirror and its pivot.
    s.post((0,1.424,.234),(0,1.327,.158),.011,'Onyx',6)
    s.softbox((0,1.344,.161),(.247,.066,.049),'Panel',.015,Quaternion(X,.131),segments=1)
    s.box((0,1.346,.136),(.222,.043,.006),'Reflect',Quaternion(X,.131))
