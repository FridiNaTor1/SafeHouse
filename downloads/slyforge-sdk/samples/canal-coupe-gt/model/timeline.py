"""SlyForge preview timeline. The game uses GLB door clips and runtime cockpit poses."""
from coach import *
def rotate(name,axis,keys):
    obj=OBJ[name];obj.rotation_mode='QUATERNION'
    for f,angle in keys:
        obj.rotation_quaternion=Quaternion(bl(axis),radians(angle))
        obj.keyframe_insert('rotation_quaternion',frame=f,group='GT controls')
    obj.animation_data.action.name=name+' • demonstration'
def animate():
    for s,k in (('left',1),('right',-1)):
        rotate(s+'_door_hinge',Y,[(1,0),(6,0),(28,k*68),(43,k*68),(60,0),(180,0)])
    axial=V((0,-.28,.96))
    rotate('gt_steering',axial,[(1,0),(55,0),(73,13),(92,-32),(119,32),(143,-14),(166,0),(180,0)])
    rotate('gt_speed_needle',axial,[(1,0),(68,0),(93,70),(119,151),(141,228),(153,188),(166,0),(180,0)])
    rotate('gt_rpm_needle',axial,[(1,0),(49,0),(56,59),(63,21),(76,176),(81,117),(90,175),(98,210),(107,113),(138,205),(162,37),(180,34)])
    rotate('gt_accelerator',X,[(1,0),(51,0),(56,-7),(62,0),(68,0),(76,-12),(135,-12),(140,0),(180,0)])
    rotate('gt_brake',X,[(1,0),(140,0),(146,-8),(166,-8),(174,0),(180,0)])
    rotate('gt_selector',X,[(1,0),(53,0),(59,-10),(156,-10),(172,0),(180,0)])
    for axle in ('front','rear'):
        for side in ('left','right'):
            for prefix in ('wheel_','hub_'):
                obj=OBJ[prefix+axle+'_'+side]
                obj.rotation_mode='ZXY'
                for f,turn,roll in ((1,0,0),(62,0,0),(73,-6,57),(92,20,538),(119,-20,1870),(143,9,3598),(166,0,4070),(180,0,4070)):
                    obj.rotation_euler=(radians(roll),0,radians(turn if axle=='front' else 0))
                    obj.keyframe_insert('rotation_euler',frame=f,group='Wheel')
                obj.animation_data.action.name=obj.name+' • demonstration'
    for f,label in [(1,'Parked'),(6,'Open'),(34,'Step in'),(43,'Latch'),(59,'Drive'),(92,'Left'),(119,'Right'),(140,'Brake'),(170,'Neutral')]:
        bpy.context.scene.timeline_markers.new(label,frame=f)
    bpy.context.scene.frame_set(1)
