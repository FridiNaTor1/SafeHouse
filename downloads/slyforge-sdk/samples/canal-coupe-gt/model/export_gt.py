"""Export actual Blender mesh corners to an SlyForge-compatible glTF 2.0 binary.
A single JPEG atlas, compact UVs, no third-party extensions or linked files.
"""
from coach import *
import struct,hashlib,json
import numpy as np
from collections import defaultdict
from pathlib import Path
LIMIT=1048576
CONTROL=('gt_steering','gt_speed_needle','gt_rpm_needle','gt_accelerator','gt_brake','gt_selector')
def ndigits(arr):return [round(float(f),7) for f in arr]
def asq(q):
    return ndigits((q.x,q.y,q.z,q.w))
def bind(q):
    a=Quaternion(X,-pi/2)
    return a@q@a.inverted()
def facing_quat(pivot,angle):
    return asq(Quaternion(Y,radians(angle))@Quaternion(X,pi/2))
def gltf_mat(mat):
    if mat in ('Red','Amber','LED','Ice','Stop','Projector','Dial'):return 'Optics'
    if mat in ('Flank','Blue','Deck','Navy','Glint','Azur','Caliper','Reflect'):return 'Enamel'
    if mat in ('Cognac','Saddle','Oxblood','Cord','Seat','Dash','Thread'):return 'Leather'
    if mat in ('Alloy','Metal','Brass','Silver','Gold','DarkSteel','Rotors'):return 'Alloy'
    return 'Carbon'
def build_buffers(name,obj,grouped):
    me=obj.data
    me.calc_loop_triangles()
    uv=me.uv_layers.active.data
    corners=me.corner_normals
    outputs=defaultdict(list)
    for tri in me.loop_triangles:
        mat=me.materials[tri.material_index].name
        # The tyre, fasteners, optical units and fabrics keep separate PBR factors.
        group=gltf_mat(mat) if grouped else mat
        if group!='Optics' and name in ('instrument_panel','column_and_stalks','gearbox_trim','rockers','foredeck_trim','aft_deck_trim','front_air_dam','rear_diffuser','windscreen_surround','rollover_bridge'):group='Trim'
        if name.startswith('bucket_'):group='Leather'
        if name.endswith('_hardware') and group!='Optics':group='Enamel'
        if name.startswith('brakes_'):group='Alloy'
        if tri.area<1e-10:continue
        row=[]
        for i in tri.loops:
            xyz=gl(me.vertices[me.loops[i].vertex_index].co)
            normal=gl(corners[i].vector).normalized()
            st=uv[i].uv
            a,b=round(st.x*65535),round((1-st.y)*65535)
            row.append((*ndigits(xyz),*ndigits(normal),a,b))
        outputs[group].append(tuple(row))
    return outputs
def build(out,source_image,grouped=True):
    data=bytearray()
    doc={'asset':{'version':'2.0','generator':'SlyForge Studio • Canal GT by Mr-Shakos / Blender 4.5'},
        'scenes':[{'nodes':[]}],'scene':0,'nodes':[],'meshes':[],'animations':[],
        'materials':[],'samplers':[{'magFilter':9729,'minFilter':9987,'wrapS':33071,'wrapT':33071}],
        'textures':[{'source':0,'sampler':0}],'images':[],'bufferViews':[],'accessors':[]}
    def add(section,value):
        idx=len(doc[section]);doc[section].append(value);return idx
    def append(blob,target=0,stride=0):
        data.extend(b'\0'*(-len(data)%4))
        obj={'buffer':0,'byteOffset':len(data),'byteLength':len(blob)}
        data.extend(blob)
        if target:obj['target']=target
        if stride:obj['byteStride']=stride
        return add('bufferViews',obj)
    def acc(buf,kind,count,ct=5126,offset=0,normalized=False,limits=None):
        obj={'bufferView':buf,'componentType':ct,'count':count,'type':kind}
        if offset:obj['byteOffset']=offset
        if normalized:obj['normalized']=True
        if limits:obj['min'],obj['max']=limits
        return add('accessors',obj)
    insert=source_image.read_bytes()
    add('images',{'name':'Coachwork','mimeType':'image/jpeg','bufferView':append(insert)})
    mats={}
    def surface(k):
        if k not in mats:
            if grouped:
                m,r,e={'Trim':(.42,.34,0),'Optics':(.25,.2,.34),'Carbon':(.13,.5,0),'Alloy':(.86,.27,0),'Enamel':(.56,.23,0),'Leather':(.02,.53,0)}[k]
            else:m,r,e=finishes.FINISH[k]
            mat={'name':k,'doubleSided':True,'pbrMetallicRoughness':{'metallicFactor':m,'roughnessFactor':r,'baseColorTexture':{'index':0}}}
            if e:mat.update(emissiveFactor=[min(e,1)]*3,emissiveTexture={'index':0})
            mats[k]=add('materials',mat)
        return mats[k]
    meshes={};counts=[]
    def mesh(name,obj):
        grouped_faces=build_buffers(name,obj,grouped)
        pp=[];total=faces=0
        for mat,part in grouped_faces.items():
            vertices={};idx=[]
            for tri in part:
                for p in tri:
                    index=vertices.setdefault(p,len(vertices))
                    idx.append(index)
            if not idx:continue
            n=len(vertices)
            assert 0<n<65536
            src=b''.join(struct.pack('<6fHH',*v) for v in vertices.keys())
            points=np.array(list(vertices.keys()),dtype='f')[:,:3]
            view=append(src,34962,28)
            a=acc(view,'VEC3',n,limits=(points.min(axis=0).tolist(),points.max(axis=0).tolist()))
            b=acc(view,'VEC3',n,offset=12)
            c=acc(view,'VEC2',n,5123,24,True)
            indices=acc(append(np.array(idx,dtype='<u2').tobytes(),34963),'SCALAR',len(idx),5123)
            pp.append({'attributes':{'POSITION':a,'NORMAL':b,'TEXCOORD_0':c},'indices':indices,'material':surface(mat)})
            total+=n;faces+=len(idx)//3
        counts.append([name,total,faces,len(pp),total*28+faces*6])
        return add('meshes',{'name':name,'primitives':pp})
    ordered=list(CONTROL)+[n for n in OBJ if n not in CONTROL]
    mounts=[]
    for name in ordered:
        obj=OBJ[name];node={'name':name}
        index=add('nodes',node)
        assert index==ordered.index(name)
        if not obj.parent:doc['scenes'][0]['nodes'].append(index)
        node['translation']=ndigits(gl(obj.location))
        if obj.type=='EMPTY':
            kind=obj['slyForgeAttachmentType']
            if kind=='hinge':
                children=[ordered.index(c.name) for c in obj.children]
                node.update(rotation=facing_quat(None,0),children=children)
            else:
                node['rotation']=asq(bind(obj.rotation_euler.to_quaternion()))
            assert kind in ('seat','interaction','light','hinge')
            node['extras']={'slyForgeAttachmentType':kind}
            mounts.append({'name':name,'type':kind,'position':node['translation'],'rotation':node['rotation']})
        else:
            if obj.parent:
                assert obj.parent.type=='EMPTY' and obj.parent['slyForgeAttachmentType']=='hinge'
                assert obj.location.length<.00001
                node['rotation']=asq(Quaternion(X,-pi/2))
            if name.startswith(('wheel_','hub_')):
                # Each of four nodes references the same rigid mesh. No instancing extension.
                key=name.split('_')[0]+'_rear_left'
                if name.endswith('_right'):node['rotation']=[0,1,0,0]
            elif name.startswith('brakes_'):
                key=name if name.endswith('_left') else ('brakes_front_left' if name=='brakes_rear_right' else 'brakes_rear_left')
                if name.endswith('_right'):node['rotation']=[0,1,0,0]
            else:key=name
            if key not in meshes:meshes[key]=mesh(key,OBJ[key])
            node['mesh']=meshes[key]
    duration=.72
    times=acc(append(struct.pack('<ff',0,duration)),'SCALAR',2,limits=([0],[duration]))
    for side,sgn in (('left',1),('right',-1)):
        hinge=ordered.index(side+'_door_hinge')
        for action in ('open','close'):
            frames=[doc['nodes'][hinge]['rotation'],facing_quat(None,sgn*68)]
            if action=='close':frames.reverse()
            keys=acc(append(np.array(frames,dtype='<f4').tobytes()),'VEC4',2)
            doc['animations'].append({'name':'front_'+side+'_door_'+action,'samplers':[{'input':times,'output':keys,'interpolation':'LINEAR'}],
                                      'channels':[{'sampler':0,'target':{'node':hinge,'path':'rotation'}}]})
    data.extend(b'\0'*(-len(data)%4))
    doc['buffers']=[{'byteLength':len(data)}]
    text=json.dumps(doc,ensure_ascii=False,separators=(',',':'),allow_nan=False).encode()
    text+=b' '*(-len(text)%4)
    output=struct.pack('<4sIII4s',b'glTF',2,28+len(text)+len(data),len(text),b'JSON')+text+struct.pack('<I4s',len(data),b'BIN\0')+data
    (out/'body.glb').write_bytes(output)
    mass={'bytes':len(output),'atlas':len(insert),'json':len(text),'totalVertices':sum(r[1] for r in counts),'trisInBuffer':sum(r[2] for r in counts),
          'totalTriangles':sum(sum(doc['accessors'][p['indices']]['count']//3 for p in doc['meshes'][n['mesh']]['primitives']) for n in doc['nodes'] if 'mesh' in n),
          'sha256':hashlib.sha256(output).hexdigest(),'meshes':sorted(counts,key=lambda r:-r[-1])}
    print('GAME MODEL',','.join(f'{k}={v}' for k,v in mass.items() if k!='meshes'),flush=True)
    (out/'statistics.json').write_text(json.dumps(mass,indent=2))
    return mounts,len(output)
def package(out):
    mounts,size=build(out,out/'Coachwork.jpg')
    vehicle={'id':'canal-coupe-gt','displayName':'Canal Coupe GT','world':'c_tilt_hall','oid':38546,'model':'assets/models/vehicles/body.glb',
             'mounts':mounts,'water':{'behavior':'sinkWithDriverDeath','depthThreshold':.5},
             'headlights':{'enabledAtSpawn':True,'rangeMetres':12,'beamIntensity':1.0},'camera':{'pitchOffsetDegrees':18,'distanceScale':1.10},
             'health':{'maximum':100,'impactThresholdKmh':12,'impactDamagePerKmh':1.25,'hardImpactsOnly':True},
             'guardImpact':{'impactThresholdKmh':6,'damagePerKmh':0,'pushOnly':True},
             'drive':{'speedKmh':40,'reverseKmh':18,'steerDegrees':20,'accelerationMps2':12,'brakeMps2':28,'ragdollExitKmh':22},'spawn':{'enabled':True}}
    # A model-only copy uses the defaults above. When rebuilding the sample,
    # keep the values edited in Studio, including an explicit opt-out.
    template = Path(__file__).resolve().parents[1] / 'files' / 'vehicles.json'
    if template.is_file():
        authored, = json.loads(template.read_text(encoding='utf-8-sig'))['vehicles']
        vehicle = {**authored, 'mounts': mounts}
    (out/'vehicles.json').write_text(json.dumps({'schemaVersion':1,'vehicles':[vehicle]},indent=2)+'\n',encoding='utf-8')
    if size>LIMIT:print('OVER BUDGET',size-LIMIT)
