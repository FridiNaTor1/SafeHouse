"""Build the editable, self-contained Astra Jetpack Pro in Blender 4.5.
blender -b --factory-startup --offline-mode -t 1 --python-exit-code 1 -P make_jetpack.py -- OUTPUT
"""
from pathlib import Path
import sys,struct,json,math
from math import pi,tau,cos,sin,radians
import bpy
from mathutils import Vector,Quaternion
source=Path(__file__).resolve().parent
sys.path.insert(0,str(source))
from forge import Mesh,init,make
out=Path(sys.argv[sys.argv.index('--')+1]).resolve()
out.mkdir(parents=True,exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.preferences.filepaths.save_version=0
scene=bpy.context.scene
scene.name='Astra Pro | A-02'
scene.render.fps=30
scene.frame_start=1
scene.frame_end=37
scene.render.threads_mode='FIXED'
scene.render.threads=1
scene.unit_settings.system='METRIC'
init(out)

# Harness. Axes in metres. The player's back is against the positive Y pads.
frame=Mesh('Astra Pro chassis','black',(0,.123,.561))
frame.box((0,.135,.577),(.412,.069,.657),.067,vertical=True)
frame.box((0,.033,.554),(.148,.165,.556),.025)
frame.box((0,-.045,.592),(.126,.090,.585),.017,vertical=True)
rib=Mesh('Harness rails','steel',(0,.112,.581))
pad=Mesh('Shoulder cushions','rubber',(0,.187,.565))
hard=Mesh('Latch hardware','brass',(0,.13,.568))
for sign in [-1,1]:
    rib.box((sign*.025,.124,.789),(.431,.078,.073),.021,vertical=True)
    rib.box((sign*.025,.103,.341),(.398,.064,.057),.015,vertical=True)
    pad.box((sign*.096,.186,.582),(.112,.050,.565),.039,vertical=True)
    pad.hose([(sign*.090,.19,.850),(sign*.097,.186,.899),(sign*.102,.148,.91),
              (sign*.098,.115,.905),(sign*.091,.110,.856)],.022)
    hard.box((sign*.096,.214,.717),(.087,.012,.075),.009,vertical=True)
    pad.box((sign*.096,.219,.717),(.067,.009,.040),.007,vertical=True)
    rib.box((sign*.052,-.097,.561),(.013,.016,.421),.005,vertical=True)
# Protective crosspiece and tubing.
control=Mesh('Coolant manifold','blue',(0,-.062,.78))
control.box((0,-.074,.796),(.133,.086,.222),.020,vertical=True)
hard.box((0,-.081,.910),(.118,.076,.022),.011)
bridge=Mesh('Bridge | copper lines','brass',(0,.022,.952))
bridge.hose([(-.115,.025,1.005),(-.081,.025,1.002),(-.062,.025,.995),
             (-.042,.025,.974),(-.032,.025,.945),(-.032,.025,.84)],.011,9)
bridge.hose([(.115,.025,1.005),(.081,.025,1.002),(.062,.025,.995),
             (.042,.025,.974),(.032,.025,.945),(.032,.025,.84)],.011,9)
pipe=Mesh('Supply | braided','rubber',(0,-.044,.418))
lamp=Mesh('Charge indicators','cyan',(0,-.116,.494))
for i in range(4):
    frame.box((0,-.097,.519-i*.035),(.090,.022,.031),.005,vertical=True)
    lamp.box((0,-.111,.519-i*.035),(.059-.005*i,.008,.012),.003,vertical=True)
control.box((0,-.078,.35),(.132,.073,.105),.009,vertical=True)
for sign in (-1,1):
    pipe.hose([(sign*.027,-.116,.344),(sign*.044,-.119,.303),(sign*.064,-.12,.291),
               (sign*.099,-.109,.286),(sign*.131,-.090,.282),(sign*.152,-.071,.277)],.014,8)
    hard.lathe((sign*.031,-.109,.344),[(-.010,.018),(.002,.021),(.018,.021)],8,front=True)
for i in range(3):
    rib.box((0,-.119,.841+.015*i),(.081,.011,.006))
# Rear axial compressor with swept blades, stepped rim and retainer.
hub=(0,-.080,.672)
case=Mesh('Compressor | shroud','black',hub)
case.lathe(hub,[(0,.079),(.015,.095),(.055,.105),(.081,.104),(.09,.092),
                (.085,.080),(.026,.078),(.021,.007)],32,front=True)
gasket=Mesh('Compressor | gold race','brass',hub)
gasket.lathe(hub,[(.072,.106),(.084,.106),(.092,.099),(.094,.089),
                  (.09,.084),(.084,.084)],32,front=True,closed=False)
impeller=Mesh('Compressor | rotor','steel',hub)
for n in range(12):
    a=tau*n/12
    pts=[]
    for r,da,h in [(.019,.00,.065),(.074,.21,.057),(.073,.39,.066),(.027,.25,.076)]:
        pts.append(impeller.vertex((r*cos(a+da),hub[1]-h,hub[2]+r*sin(a+da))))
    impeller.face(pts,[(.16,.00),(.79,.00),(.84,.9),(.33,1)])
impeller.lathe(hub,[(.053,.024),(.088,.032),(.104,.025)],18,front=True)
lamp.lathe(hub,[(.101,.021),(.108,.020),(.111,.014)],18,front=True)
lamp.lathe(hub,[(.082,.083),(.09,.083),(.091,.077),(.082,.077)],32,front=True,closed=False)
for j in range(8):
    a=tau*j/8
    rib.lathe((.097*cos(a),hub[1]-.091,hub[2]+.097*sin(a)),[(0,.0048),(.004,.004)],6,front=True)

# Twin high-pressure vessels. Gold piping is protected by a tubular guard
# on the outboard side, the two throats gimbal about the combustion chamber.
for s in [-1,1]:
    x=.164*s
    side='_L' if s<0 else '_R'
    center=(x,.020,0)
    label='Port' if s<0 else 'Starboard'
    def part(name,m,h=.64):
        return Mesh(name+side,m,(x,.02,h),label)
    shell=part('Tank','tank',.685)
    shell.lathe(center,[(.387,.085,0),(.409,.104,.04),(.456,.109,.115),
                 (.554,.112,.266),(.805,.112,.721),(.923,.110,.906),(.960,.104,.971),(.982,.091,1)],32)
    armour=part('Collars','black')
    rings=part('Trim','brass')
    bright=part('Indicator','cyan')
    top=part('Valve body','steel',.972)
    # stepped upper domes.
    top.lathe(center,[(.920,.104),(.932,.114),(.948,.115),(.979,.108),
                     (1.017,.086),(1.028,.069),(1.035,.051)],24)
    rings.collar(center,1.026,.028,.080,24)
    armour.lathe(center,[(1.031,.057),(1.052,.061),(1.060,.047),(1.064,.038)],20)
    top.collar(center,1.067,.016,.036,10)
    bright.lathe(center,[(1.071,.028),(1.082,.023)],16)
    armour.collar(center,.908,.063,.120,28)
    rings.collar(center,.943,.016,.120,28,.0025)
    rings.collar(center,.874,.012,.118,28,.002)
    bright.collar(center,.912,.017,.122,28,.001)
    for k in range(12):
        a=tau*k/12+.125
        armour.arc(center,.122,a,.014,.044,.008,.909)
    # Lower yoke, split ring and star-head fasteners.
    armour.collar(center,.467,.071,.121,28)
    rings.collar(center,.473,.042,.125,28,.004)
    top.collar(center,.434,.014,.118,28,.002)
    for k in range(8):
        a=tau*k/8
        armour.arc(center,.126,a,.020,.027,.007,.473)
    # Ball-joint feed and outboard hydraulic lines.
    armour.lathe(center,[(.332,.079),(.352,.105),(.385,.113),(.415,.106),(.436,.087)],22)
    rings.collar(center,.383,.017,.114,24,.002)
    top.lathe(center,[(.246,.073),(.266,.09),(.315,.090),(.335,.079),(.356,.082)],20)
    for i in range(3):
        armour.collar(center,.272+i*.024,.011,.101,22,.002)
    tube=part('Pressure cage','steel')
    def route(dx,dy,rad):
        return [(x+s*(dx+delta),dy,z) for delta,z in [(-.050,.935),(-.021,.928),(-.008,.910),
                 (0,.878),(0,.829),(.006,.745),(.006,.576),(.004,.502),(-.005,.452),(-.021,.42),(-.053,.40)]]
    tube.hose(route(.135,.038,.010),.010,8)
    rings.hose(route(.128,-.016,.008),.0075,7)
    for z in [.509,.827]:
        armour.box((x+s*.128,.014,z),(.041,.086,.026),.008)
        top.box((x+s*.131,-.026,z),(.030,.021,.015),.004)
    # Small technical fittings visible to an orbiting camera.
    for sign in (-1,1):
        a=sign*.70
        top.lathe((x+sin(a)*.078,.020-.078*cos(a),.990),[(-.004,.012),(.009,.011)],8)
    # Gimbal and thermal guard.
    armour.lathe(center,[(.166,.066),(.197,.082),(.226,.096),(.248,.085),(.261,.077)],22)
    armour.lathe(center,[(.130,.069),(.159,.073),(.187,.072)],16,closed=False)
    rings.collar(center,.234,.021,.098,24)
    bright.collar(center,.196,.023,.088,24)
    ignition=part('Ignition','cyan',.185)
    ignition.collar(center,.165,.014,.088,20,.0015)
    throttle=part('Nozzle','heat',.182)
    throttle.lathe(center,[(.007,.106,0),(.023,.111,.14),(.064,.101,.39),
                  (.117,.086,.73),(.138,.089,.86),(.154,.085,.97),(.164,.079,1)],24,closed=False)
    lip=part('Exhaust lip','black',.182)
    lip.lathe(center,[(0,.106),(.005,.112),(.023,.114),(.030,.109),(.028,.100),
                (.017,.0725),(.006,.074),(0,.083)],24,loop=True,closed=False)
    lip.lathe(center,[(.146,.053),(.082,.060),(.019,.074)],24,closed=False)
    ignition.lathe(center,[(.079,.062),(.071,.058),(.070,.045),(.073,.041)],22,closed=False)
    fins=part('Turbine vanes','steel',.182)
    for k in range(12):
        a=tau*(k+.5)/12
        # Flat leading surface and two raked sides on each nozzle petal.
        A=[]
        for da,r,z in [(-.096,.111,.026),(.096,.111,.026),(.078,.091,.119),
                       (-.078,.091,.119),(-.068,.117,.027),(.068,.117,.027),
                       (.056,.096,.119),(-.056,.096,.119)]:
            A.append(fins.vertex((x+r*cos(a+da),.02+r*sin(a+da),z)))
        for ids in [(4,5,6,7),(0,4,7,3),(5,1,2,6),(7,6,2,3)]:
            fins.face([A[i] for i in ids],[(.09,.016),(.74,.016),(.77,.96),(.28,.96)])
    rim=part('Thruster lock','brass',.182)
    rim.collar(center,.142,.028,.098,24,.004)
    rim.collar(center,.024,.009,.115,24,.0016)

objects=make()
print('Parts',len(objects))
def key(o,path,frame):
    o.keyframe_insert(data_path=path,frame=frame,group='Boost')
def curves(o):
    act=o.animation_data.action
    act.name='Boost | '+o.name
    for curve in act.fcurves:
        for pt in curve.keyframe_points:pt.interpolation='LINEAR'
for s in (-1,1):
    side='_L' if s<0 else '_R'
    for name in ['Nozzle','Exhaust lip','Turbine vanes','Thruster lock','Ignition']:
        o=objects[name+side]
        for j in range(13):
            phase=tau*j/12
            o.rotation_euler=(.036*sin(phase)+.013*sin(2*phase),s*.051*(1-cos(phase)),.011*sin(phase))
            o.location.z=.182-.006*(1-cos(phase*2))
            key(o,'rotation_euler',1+j*3);key(o,'location',1+j*3)
        curves(o)
o=objects['Compressor | rotor']
for j in range(13):
    o.rotation_euler.y=-tau*2*j/12
    key(o,'rotation_euler',1+j*3)
curves(o)
scene.frame_set(1)
bpy.context.view_layer.objects.active=objects['Nozzle_L']
for area in bpy.context.screen.areas if bpy.context.screen else []:
    if area.type!='VIEW_3D':continue
    space=area.spaces.active
    space.region_3d.view_rotation=Quaternion((1,0,0),radians(80)) @ Quaternion((0,0,1),radians(-12))
    space.region_3d.view_location=(0,0,.54)
    space.region_3d.view_distance=1.65
    space.region_3d.view_perspective='ORTHO'
    space.shading.color_type='TEXTURE'
    space.overlay.show_overlays=False
scene.view_settings.view_transform='AgX'
bpy.ops.wm.save_as_mainfile(filepath=str(out/'Astra Jetpack Pro.blend'),compress=True)
model=out/'Astra Jetpack Pro.glb'
res=bpy.ops.export_scene.gltf(filepath=str(model),export_format='GLB',export_image_format='AUTO',
        export_texcoords=True,export_normals=True,export_materials='EXPORT',export_yup=True,
        export_animations=True,export_animation_mode='ACTIVE_ACTIONS',export_force_sampling=True,
        export_frame_range=True,export_anim_single_armature=False,export_frame_step=3,
        export_nla_strips_merged_animation_name='Boost')
assert res=={'FINISHED'}
data=model.read_bytes()
doc=json.loads(data[20:20+struct.unpack_from('<I',data,12)[0]])
tri=sum(doc['accessors'][p['indices']]['count']//3 for m in doc['meshes'] for p in m['primitives'])
verts=sum(doc['accessors'][p['attributes']['POSITION']]['count'] for m in doc['meshes'] for p in m['primitives'])
print('AUTHORED',len(data),'bytes, triangles',tri,'vertices',verts,'materials',len(doc['materials']),
      'images',len(doc['images']),'clips',[(a['name'],len(a['channels'])) for a in doc['animations']])
print('Nodes',[(i,n['name']) for i,n in enumerate(doc['nodes'])])
