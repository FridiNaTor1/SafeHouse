"""Photograph the actual model using a three-point softbox rig in Blender."""
import bpy,sys,math
from mathutils import Vector
from pathlib import Path
from math import sin,cos,tau,pi
a=sys.argv[sys.argv.index('--')+1:]
path=Path(a[0]).resolve()
w,h,quality=map(int,a[1:4])
bpy.ops.wm.open_mainfile(filepath=str(path/'Astra Jetpack Pro.blend'),load_ui=False,use_scripts=False)
sc=bpy.context.scene
sc.render.engine='CYCLES'
sc.cycles.samples=quality
sc.cycles.use_denoising=True
sc.cycles.max_bounces=4
sc.render.threads_mode='FIXED'
sc.render.threads=1
sc.render.resolution_x=w
sc.render.resolution_y=h
sc.render.resolution_percentage=100
sc.render.image_settings.file_format='PNG'
sc.render.image_settings.color_mode='RGB'
sc.view_settings.view_transform='AgX'
sc.view_settings.look='AgX - Medium High Contrast'
sc.view_settings.exposure=-.25
world=sc.world=bpy.data.worlds.new('Midnight gallery')
world.use_nodes=True
world.node_tree.nodes.get('Background').inputs[0].default_value=(.105,.171,.29,1)
world.node_tree.nodes.get('Background').inputs[1].default_value=.65
def light(name,position,energy,color,width,z=.55,height=None):
    data=bpy.data.lights.new(name,'AREA');data.energy=energy;data.color=color
    obj=bpy.data.objects.new(name,data);sc.collection.objects.link(obj)
    obj.location=position;obj.rotation_euler=(Vector((0,0,z))-obj.location).to_track_quat('-Z','Y').to_euler()
    data.shape='RECTANGLE';data.size=width;data.size_y=height or width
    return obj
light('Key',(1.02,-1.62,1.88),92,(1,.91,.80),.74,height=1.42)
light('Silver card',(-1.11,-.86,1.05),61,(.57,.82,1),.29,height=1.65)
light('Amber edge',(-.78,.65,1.41),138,(1,.61,.29),.72)
light('Ice edge',(.82,.47,.71),102,(.26,.62,1),.18,height=1.55)
light('Readout',(0,-1.42,-.01),18,(.6,.86,1),.91)
light('Key strip',(0,.04,1.90),36,(1,.96,.93),.67)
cam=bpy.data.objects.new('Camera',bpy.data.cameras.new('Camera'))
sc.collection.objects.link(cam);sc.camera=cam
cam.data.sensor_height=36
cam.data.lens=61
cam.data.sensor_fit='VERTICAL'
cam.location=(.86,-2.16,.986)
target=Vector((.002,0,.531))
cam.rotation_euler=(target-cam.location).to_track_quat('-Z','Y').to_euler()
if 'straight' in a:
    cam.location=(.08,-2.26,.54)
    cam.rotation_euler=(target-cam.location).to_track_quat('-Z','Y').to_euler()
if 'icon' in a:
    target=Vector((.008,0,.409))
    cam.location=(.79,-2.071,.911)
    cam.rotation_euler=((target-cam.location).to_track_quat('-Z','Y')@
        __import__('mathutils').Quaternion((0,0,1),.976)).to_euler()
    sc.frame_set(9)
    # The cover uses the same two-gimbal positions as the flight mesh.
    def radiant(label,rgb,power):
        mat=bpy.data.materials.new(label)
        mat.use_nodes=True
        ns=mat.node_tree.nodes
        emit=ns.new('ShaderNodeEmission')
        emit.inputs[0].default_value=(*rgb,1);emit.inputs[1].default_value=power
        mat.node_tree.links.new(emit.outputs[0],ns.get('Material Output').inputs[0])
        return mat
    blue=radiant('Ion halo',(.018,.21,1),4.8)
    white=radiant('White hot',(.38,.93,1),11)
    orange=radiant('Brass sparks',(1,.35,.052),4)
    for i,side in enumerate(['_L','_R']):
        lip=bpy.data.objects['Exhaust lip'+side]
        pt=lip.matrix_world @ Vector((0,0,-.179))
        for mat,outline in [(blue,[(.003,.064),(.09,.077),(.246,.031),(.42,.002)]),
                            (white,[(.009,.076),(.067,.080),(.178,.057),(.234,.030),(.336,.004)])]:
            verts=[];faces=[]
            for j,(z,r) in enumerate(outline):
                for k in range(32):
                    th=k*tau/32
                    jet=r*(1+.072*sin(th*7+j*2))
                    v=Vector((jet*cos(th),jet*sin(th),-z*(1+.068*cos(9*th+j+i))))
                    verts.append(pt+lip.matrix_world.to_quaternion() @ v)
                    if j:
                        z0=(j-1)*32
                        x=z0+k;y=z0+(k+1)%32
                        faces.append((x,x+32,y+32,y))
            d=bpy.data.meshes.new(mat.name)
            d.from_pydata(verts,[],faces);d.materials.append(mat)
            obj=bpy.data.objects.new(mat.name,d);sc.collection.objects.link(obj)
        flash=bpy.data.lights.new('Ignition','POINT');flash.color=(.048,.43,1);flash.energy=2.4
        obj=bpy.data.objects.new('Ignition',flash);sc.collection.objects.link(obj);obj.location=pt+Vector((0,-.085,-.075))
    import random
    rnd=random.Random(44)
    for index in range(79):
        x=rnd.uniform(-1.3,1.3);y=rnd.uniform(.33,1.1);z=rnd.uniform(-1,1.86)
        if abs(x)<.30 and -.2<z<1.10:continue
        length=rnd.uniform(.018,.25)
        w=rnd.uniform(.0005,.0039)
        streak=bpy.data.meshes.new('Streak')
        streak.from_pydata([(x-w,y,z),(x+w,y,z),(x+.014*length,y,z-length)],[],[(0,1,2)])
        streak.materials.append(orange if index%5==1 else blue)
        obj=bpy.data.objects.new('Streak',streak);sc.collection.objects.link(obj)
    sc.use_nodes=True
    ns=sc.node_tree.nodes;ns.clear()
    a1=ns.new('CompositorNodeRLayers')
    g1=ns.new('CompositorNodeGlare');g1.glare_type='FOG_GLOW';g1.quality='HIGH'
    if g1.inputs.get('Size'):g1.inputs['Size'].default_value=.60
    if g1.inputs.get('Threshold'):g1.inputs['Threshold'].default_value=1.6
    sc.node_tree.links.new(a1.outputs[0],g1.inputs[0])
    sc.node_tree.links.new(g1.outputs[0],ns.new('CompositorNodeComposite').inputs[0])
# A softly graduated radial cyclorama, built in camera coordinates.
bpy.ops.mesh.primitive_plane_add(size=7,location=target+(target-cam.location).normalized()*1.7)
bg=bpy.context.object;bg.rotation_euler=cam.rotation_euler
m=bpy.data.materials.new('Soft horizon');m.use_nodes=True
ns=m.node_tree.nodes;ls=m.node_tree.links
emit=ns.new('ShaderNodeEmission')
ramp=ns.new('ShaderNodeValToRGB')
r=ramp.color_ramp
r.elements[0].color=(.055,.141,.231,1)
r.elements[1].color=(.003,.009,.023,1)
r.elements[1].position=.235
r.elements.new(.108).color=(.014,.042,.082,1)
r.interpolation='EASE'
dist=ns.new('ShaderNodeVectorMath');dist.operation='DISTANCE'
dist.inputs[1].default_value=(.498,.52,0)
ls.new(ns.new('ShaderNodeTexCoord').outputs['UV'],dist.inputs[0])
ls.new(dist.outputs['Value'],ramp.inputs[0])
ls.new(ramp.outputs[0],emit.inputs[0]);ls.new(emit.outputs[0],ns.get('Material Output').inputs[0])
bg.data.materials.append(m)
sc.frame_set(9)
sc.render.use_stamp_filename=False
sc.render.use_stamp_note=False
sc.render.filepath=str(path/(a[4]+'.png'))
bpy.ops.render.render(write_still=True)
