"""Build with the Blender 4.5 installation in SlyForge. All distances in metres."""
import sys,json,time,math,os
from pathlib import Path
src=Path(__file__).resolve().parent
sys.path.insert(0,str(src))
sys.dont_write_bytecode=True
from coach import *
import coachwork,lighting,running_gear,stage
def prepare():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s=bpy.context.scene
    s.unit_settings.system='METRIC'
    s.render.fps=30
    s.frame_start=1;s.frame_end=180
    s.name='Canal GT • Coachbuilder'
def assemble(out,pre=False):
    prepare()
    mats=finishes.build(out)
    coachwork.shell()
    lh=coachwork.make_door(-1)
    rh=coachwork.make_door(1)
    lighting.nose()
    lighting.stern()
    running_gear.wheels()
    running_gear.cockpit_frame()
    if not pre:
        import cabin
        cabin.assemble()
    for label,sign,handle in [('driver',-1,lh),('passenger',1,rh)]:
        attach(label+'_seat',(-.32 if sign<0 else .344,.78,-.43),'seat')
        attach(label+'_entry',(sign*1.64,.48,-.28),'interaction',-sign*pi/2)
        attach(label+'_handle',handle,'interaction',sign*pi/2)
        # Record each real emitter at its glass face, in the same basis as
        # lighting.nose(). Optical axes follow the car, not the sloped cover.
        side='left' if sign<0 else 'right'
        attach('headlight_'+side,(sign*.628,.684,2.088),'light')
        attach('headlight_'+side+'_aux',(sign*.798,.709,2.041),'light')
    # Reserve a walkable strip from the rear quarter to the driver door.
    attach('driver_approach',(-1.64,.48,-2.52),'interaction',pi/2)
    attach('driver_left_grip',(-.187,1.055,.315),'interaction')
    attach('driver_right_grip',(-.473,1.055,.315),'interaction')
    attach('driver_left_foot',(-.414,.676,.354),'interaction')
    # The joint target is the ankle. Keep the toe over the accelerator face.
    attach('driver_right_foot',(-.232,.676,.279),'interaction')
    create_objects(mats)
    print('MODELED',len(MESHES),'mesh objects,',sum(len(o.data.vertices) for o in OBJ.values() if o.type=='MESH'),'vertices,',sum(len(o.data.loop_triangles) for o in OBJ.values() if o.type=='MESH'),'triangles',flush=True)
def run():
    args=sys.argv[sys.argv.index('--')+1:]
    out=src/args[0]
    out.mkdir(exist_ok=True)
    pre='rough' in args
    assemble(out,pre)
    if not pre:
        import export_gt
        export_gt.package(out)
        import timeline
        timeline.animate()
    if 'geometry' in args:return
    stage.background()
    stage.rig(out,'hero',100,24)
    scene=bpy.context.scene
    bpy.context.preferences.filepaths.save_version=0
    bpy.context.view_layer.objects.active=OBJ['chassis']
    OBJ['chassis'].select_set(True)
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type=='VIEW_3D':
                space=area.spaces.active
                space.overlay.show_overlays=False
                space.shading.type='SOLID'
                space.shading.color_type='TEXTURE'
                space.shading.light='STUDIO'
                space.shading.show_cavity=True
                space.region_3d.view_distance=6.7
                space.region_3d.view_location=bl((0,.74,0))
                space.region_3d.view_rotation=scene.camera.rotation_euler.to_quaternion()
    bpy.ops.wm.save_as_mainfile(filepath=str(out/'Canal Coupe GT.blend'),compress=True)
    for name in args[3:]:
        if name not in stage.VIEWS:continue
        scene.frame_set(34 if name in ('open','cockpit') else 1)
        stage.rig(out,name,int(args[1]),int(args[2]))
        bpy.ops.render.render(write_still=True)
run()
