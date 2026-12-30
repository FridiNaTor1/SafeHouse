"""Photographic lighting and cameras stored in the editable master."""
from coach import *
def aim(o,pt):
    o.rotation_euler=(bl(pt)-o.location).to_track_quat('-Z','Y').to_euler()
def lamp(name,eye,at,power,size,sizeb,color):
    data=bpy.data.lights.new(name,'AREA')
    data.energy=power
    data.shape='RECTANGLE'
    data.size=size;data.size_y=sizeb
    data.color=color
    obj=bpy.data.objects.new(name,data)
    get_collection('08 • Studio · disabled in export').objects.link(obj)
    obj.location=bl(eye)
    aim(obj,at)
    return obj
def background():
    world=bpy.data.worlds.new('Canal • blue hour')
    world.use_nodes=True
    world.node_tree.nodes.get('Background').inputs[0].default_value=(.24,.31,.43,1)
    world.node_tree.nodes.get('Background').inputs[1].default_value=.43
    bpy.context.scene.world=world
    floor=bpy.data.meshes.new('Cyclorama')
    # The floor rolls up to meet the walls, so every camera has a continuous backdrop.
    points=[];faces=[];steps=112
    profile=[(5.8,-.001)]+[(5.8+3.1*sin(t),3.1*(1.-cos(t))-.001) for t in seq(17,0,pi/2)[1:]]+[(8.9,11.0)]
    for radius,z in profile:
        offset=len(points)
        for j in range(steps):
            t=tau*j/steps
            points.append((cos(t)*radius,sin(t)*radius,z))
            if offset:
                a=offset-steps+j;b=offset-steps+(j+1)%steps
                faces.append((a,a+steps,b+steps,b))
        if not offset:faces.append(tuple(range(steps)))
    floor.from_pydata(points,[],faces)
    for face in floor.polygons:face.use_smooth=True
    stage=bpy.data.objects.new('Floor',floor)
    get_collection('08 • Studio · disabled in export').objects.link(stage)
    mat=bpy.data.materials.new('Studio • satin slate')
    mat.use_nodes=True
    p=mat.node_tree.nodes.get('Principled BSDF')
    p.inputs['Roughness'].default_value=.34
    p.inputs['Base Color'].default_value=(.041,.066,.102,1)
    p.inputs['Metallic'].default_value=.28
    stage.data.materials.append(mat)
    lamp('01   Paint box',(-4.3,4.6,1.8),(0,.7,0),525,4.6,2.4,(.78,.895,1))
    lamp('02   Roof ribbon',(-.4,5.1,-.4),(0,.7,0),330,1.75,5.65,(1,.96,.89))
    lamp('03   Warm rim',(1.66,2.45,-4.7),(0,.5,-.4),750,3.8,1.15,(1,.595,.286))
    lamp('04   Windward rim',(4.15,2.98,2.85),(0,.3,.2),820,4.8,1.4,(.59,.78,1))
    lamp('05   Front softbox',(-1,1.84,5.81),(0,.6,.87),360,4.3,1.17,(1,.951,.87))
    lamp('06   Sill strip',(-3.48,.96,-1.37),(-.28,.6,-.5),152,.66,3.63,(.93,.978,1))
    lamp('07   Backdrop',(-.93,2.24,-3.26),(.42,0,-5),310,3.84,3.32,(.23,.527,1))
    lamp('08   Warm reflection',(2.31,1.68,-.65),(2.6,0,-1.4),91,2.8,1.9,(1,.65,.29))
VIEWS={
    'hero':((-4.44,2.09,5.91),(0,.71,.18),55,1472,884),
    'reverse':((-4.35,2.28,-5.70),(0,.73,-.16),53,1440,870),
    'profile':((-7.55,1.33,.012),(0,.728,0),57,1472,822),
    'face':((-.102,1.09,6.127),(0,.762,.70),64,1280,779),
    'top':((-3.2,5.21,4.8),(0,.75,.22),49,1232,851),
    'cockpit':((-1.80,1.871,-1.062),(-.145,.998,.169),42,1320,864),
    'interior':((-.225,1.269,-.499),(-.207,.990,.413),29,1400,876),
    'open':((-4.85,2.791,4.25),(-.27,.766,.16),50,1420,875),
    'wheel':((-2.407,.78,1.952),(-.956,.536,1.217),47,981,842),
    'cover':((-4.24,2.13,5.25),(0,.789,.149),49,960,600),
}
def rig(out,view='hero',scale=70,samples=6):
    scene=bpy.context.scene
    scene.render.engine='CYCLES'
    scene.cycles.device='CPU'
    scene.cycles.samples=samples
    scene.cycles.max_bounces=5
    scene.cycles.use_denoising=True
    scene.cycles.use_adaptive_sampling=True
    scene.render.image_settings.file_format='PNG'
    scene.render.image_settings.color_mode='RGB'
    scene.render.resolution_percentage=scale
    scene.render.use_file_extension=True
    scene.render.film_transparent=False
    scene.view_settings.view_transform='AgX'
    scene.view_settings.look='AgX - Medium High Contrast'
    scene.view_settings.exposure=-.44
    eye,target,lens,w,h=VIEWS[view]
    camera=bpy.data.cameras.new('Coachbuilder • '+view)
    camera.lens=lens
    ob=bpy.data.objects.new('Camera • '+view,camera)
    get_collection('08 • Studio · disabled in export').objects.link(ob)
    ob.location=bl(eye)
    aim(ob,target)
    scene.camera=ob
    scene.render.resolution_x=w
    scene.render.resolution_y=h
    scene.render.filepath=str(out/(view+'.png'))
    return ob
