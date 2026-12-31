"""SlyForge's private, file-based Blender worker. One isolated job per process.

Inputs are self-contained binary glTF models from the Studio viewport. No Python,
Blender startup files, paths or driver expressions come from the project.
Run with --background --factory-startup --disable-autoexec --offline-mode.
"""
from copy import deepcopy
import json
import math
import struct
import sys
from pathlib import Path

import bpy
import bmesh


def require(result, operation):
    if 'FINISHED' not in result:
        raise RuntimeError(f"{operation} failed ({', '.join(result)})")


def inspect_glb(path):
    if not 28 <= path.stat().st_size <= 32 * 1024 * 1024:
        raise ValueError("Choose a GLB up to 32 MiB.")
    with path.open('rb') as stream:
        magic, version, total, length, kind = struct.unpack('<4sIII4s', stream.read(20))
        if ((magic, version, total, kind) != (b'glTF', 2, path.stat().st_size, b'JSON')
                or not length or length % 4 or length > total - 20):
            raise ValueError("Invalid GLB header.")
        root = json.loads(stream.read(length))
    if not isinstance(root, dict):
        raise ValueError("Expected a glTF object at the root.")
    if any('uri' in entry for key in ('buffers', 'images') for entry in root.get(key, ())):
        raise ValueError("Embed resources in the GLB before importing it into Blender.")
    if not root.get('meshes') or not 1 <= len(root.get('nodes', ())) <= 25000:
        raise ValueError("Empty model or too many objects.")
    for node in root['nodes']:
        if not isinstance(node, dict):
            raise ValueError("Missing glTF object.")
        if 'matrix' in node and any(k in node for k in ('translation', 'rotation', 'scale')):
            raise ValueError("A glTF object cannot use both a matrix and TRS transforms.")
        for key, width in (('matrix', 16), ('translation', 3), ('rotation', 4), ('scale', 3)):
            if key not in node:
                continue
            values = node[key]
            if (not isinstance(values, list) or len(values) != width or
                    any(type(v) not in (int, float) or not abs(v) <= 3.402824e38 for v in values)):
                raise ValueError(f"Invalid glTF {key}.")
            if key == 'rotation' and sum(v * v for v in values) < 1e-16:
                raise ValueError("Invalid glTF rotation quaternion.")
    return root


def binary_chunk(path, root):
    with path.open('rb') as stream:
        stream.seek(12)
        length, = struct.unpack('<I', stream.read(4))
        stream.seek(20 + length)
        size, kind = struct.unpack('<I4s', stream.read(8))
        raw = stream.read()
    if (kind != b'BIN\0' or size != len(raw) or size % 4 or len(root['buffers']) != 1
            or not size - 3 <= root['buffers'][0]['byteLength'] <= size):
        raise ValueError("Expected a single embedded binary buffer.")
    return raw[:root['buffers'][0]['byteLength']]


def write_glb(path, root, binary):
    root['buffers'][0]['byteLength'] = len(binary)
    doc = json.dumps(root, ensure_ascii=False, allow_nan=False, separators=(',', ':')).encode('utf-8')
    doc += b' ' * (-len(doc) % 4)
    size = (len(binary) + 3) & ~3
    total = 28 + len(doc) + size
    if total > 32 * 1024 * 1024:
        raise ValueError("Preserving the animation would exceed the 32 MiB Studio limit.")
    with path.open('wb') as stream:
        stream.write(struct.pack('<4sIII4s', b'glTF', 2, total, len(doc), b'JSON'))
        stream.write(doc)
        stream.write(struct.pack('<I4s', size, b'BIN\0'))
        stream.write(binary)
        stream.write(b'\0' * (size - len(binary)))


def item(rows, index):
    if type(index) is not int or not 0 <= index < len(rows):
        raise ValueError("Invalid animation or node reference.")
    return rows[index]


def map_tracks(clips, remap):
    # Keep shared samplers and Studio's reset-to-original references intact.
    for clip in clips:
        for sampler in clip['samplers']:
            for name in ('input', 'output'):
                sampler[name] = remap(sampler[name])
        for channel in clip['channels']:
            extras = channel.get('extras')
            if isinstance(extras, dict):
                for key in ('KeyTime', 'Rotation', 'Scale', 'Translation'):
                    name = f'slySdkOriginal{key}Accessor'
                    if name in extras:
                        extras[name] = remap(extras[name])


def animation_data(root, binary):
    """Canonical clip records and exact float bytes, independent of geometry offsets."""
    clips = deepcopy(root.get('animations', []))
    table, indexes = [], {}
    remaining = 32 * 1024 * 1024

    def collect(index):
        nonlocal remaining
        accessor = item(root['accessors'], index)
        if index in indexes:
            return indexes[index]
        meta = deepcopy(accessor)
        view = item(root['bufferViews'], meta.pop('bufferView'))
        width = {'SCALAR': 4, 'VEC3': 12, 'VEC4': 16}.get(meta['type'])
        if (not width or meta['componentType'] != 5126 or 'sparse' in meta or 'extensions' in meta
                or view['buffer'] != 0 or 'extensions' in view):
            raise ValueError("Studio requires ordinary float keyframes.")
        offset, step = meta.pop('byteOffset', 0), view.get('byteStride', width)
        start, size, count = view.get('byteOffset', 0), view['byteLength'], meta['count']
        if (not 1 <= count <= 500000 or not width <= step <= 252 or step % 4 or min(offset, start) < 0
                or offset + (count - 1) * step + width > size or start + size > len(binary)):
            raise ValueError("Invalid animation buffer or key count.")
        remaining -= count * width
        if remaining < 0:
            raise ValueError("Animation exceeds the Studio buffer limit.")
        start += offset
        if step == width:
            raw = binary[start:start + count * width]
        else:
            raw = b''.join(binary[p:p + width] for p in range(start, start + count * step, step))
        previous = -1.
        for value, in struct.iter_unpack('<f', raw):
            if not math.isfinite(value) or (width == 4 and (value < 0 or value <= previous)):
                raise ValueError("Expected finite values and increasing key times.")
            previous = value
        indexes[index] = len(table)
        table.append((meta, raw))
        return indexes[index]

    map_tracks(clips, collect)
    for clip in clips:
        targets, samples = set(), 0
        if not 1 <= len(clip['channels']) <= 4096:
            raise ValueError("Invalid number of animation channels.")
        for channel in clip['channels']:
            target = channel['target']
            key = target['node'], target['path']
            node = item(root['nodes'], key[0])
            shape = {'rotation': 'VEC4', 'translation': 'VEC3', 'scale': 'VEC3'}.get(key[1])
            sampler = item(clip['samplers'], channel['sampler'])
            times, values = (table[sampler[k]][0] for k in ('input', 'output'))
            samples += times['count']
            if samples > 500000:
                raise ValueError("The clip exceeds Studio's keyframe limit.")
            if (key in targets or 'matrix' in node or times['type'] != 'SCALAR'
                    or values['type'] != shape or times['count'] != values['count']
                    or sampler.get('interpolation', 'LINEAR') not in ('LINEAR', 'STEP')):
                raise ValueError("Expected one LINEAR or STEP track per object and transform.")
            targets.add(key)
    return clips, table


def restore_tracks(original, tracks, edited, binary):
    """Use only the edited geometry. Never sample source keys on Blender's frame grid."""
    nodes = original['nodes']
    tags = {f'SlyForgeNode{i}': i for i in range(len(nodes))}
    order = [tags.get(n.get('name')) for n in edited['nodes']]
    if len(order) != len(nodes) or set(order) != set(range(len(nodes))):
        raise ValueError("Blender merged, lost or renamed a bound object. The animation cannot be restored.")
    output = deepcopy(nodes)
    defaults = {'translation': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]}
    for index, result in zip(order, edited['nodes']):
        old = nodes[index]
        if (sorted(old.get('children', [])) != sorted(item(order, c) for c in result.get('children', []))
                or old.get('matrix') != result.get('matrix')):
            raise ValueError("Blender changed the animation hierarchy or a parent matrix.")
        for key, fallback in defaults.items():
            a, b = old.get(key, fallback), result.get(key, fallback)
            signs = (1, -1) if key == 'rotation' else (1,)
            if not any(all(math.isclose(x, s * y, rel_tol=1e-5, abs_tol=1e-6) for x, y in zip(a, b)) for s in signs):
                raise ValueError("Blender changed the rest pose of an animated model.")
        for key in ('mesh', 'skin'):
            if (key in old) != (key in result):
                raise ValueError("Blender changed a mesh or rig binding.")
            if key in result:
                output[index][key] = result[key]
    for skin in edited.get('skins', []):
        skin['joints'] = [item(order, j) for j in skin['joints']]
        if 'skeleton' in skin:
            skin['skeleton'] = item(order, skin['skeleton'])
    for old, new in zip(nodes, output):
        if 'skin' in old and (item(original['skins'], old['skin'])['joints'] !=
                              item(edited['skins'], new['skin'])['joints']):
            raise ValueError("Blender changed the rig's joint bindings.")
    if 'extras' in original:
        edited['extras'] = deepcopy(original['extras'])
    edited['nodes'] = output
    edited['scenes'] = deepcopy(original['scenes'])
    edited['scene'] = original.get('scene', 0)
    clips, table = tracks
    edited['animations'] = deepcopy(clips)
    base = len(edited['accessors'])
    map_tracks(edited['animations'], lambda index: base + index)
    data = bytearray(binary)
    for meta, raw in table:
        data.extend(b'\0' * (-len(data) % 4))
        edited['accessors'].append(dict(meta, bufferView=len(edited['bufferViews'])))
        edited['bufferViews'].append(dict(buffer=0, byteOffset=len(data), byteLength=len(raw)))
        data.extend(raw)
    return data


def check_tracks(original, tracks, result, binary):
    def bindings(root):
        return [{k: v for k, v in node.items() if k not in ('mesh', 'skin')} for node in root['nodes']]
    if (bindings(original) != bindings(result) or tracks != animation_data(result, binary)):
        raise ValueError("Blender changed a clip, target, key time or value. No changes were applied.")


def select(objects):
    bpy.ops.object.select_all(action='DESELECT')
    for item in objects:
        item.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]


def unwrap(objects, operation, value):
    select(objects)
    if operation == 'pack' and any(not item.data.uv_layers for item in objects):
        raise ValueError("Unwrap the model first.")
    for item in objects:
        if not item.data.uv_layers:
            item.data.uv_layers.new(name='UVMap')
        item.data.uv_layers.active_index = 0
    bpy.context.scene.tool_settings.use_uv_select_sync = True
    require(bpy.ops.object.mode_set(mode='EDIT'), 'Mesh edit')
    try:
        bpy.ops.mesh.select_all(action='SELECT')
        if operation == 'unwrap':
            require(bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=.001,
                                             correct_aspect=True, scale_to_bounds=False), 'Smart UV')
        if operation == 'cube':
            require(bpy.ops.uv.cube_project(cube_size=1, correct_aspect=True,
                                           scale_to_bounds=True), 'Cube mapping')
        require(bpy.ops.uv.pack_islands(rotate=True, scale=True, margin_method='SCALED',
                                        margin=value / 1024., shape_method='CONVEX'), 'Pack UV islands')
    finally:
        bpy.ops.object.mode_set(mode='OBJECT')


def modify(objects, operation, value):
    if any(obj.data.shape_keys or obj.find_armature() for obj in objects):
        raise ValueError("Geometry modifiers are only available on rigid parts.")
    for item in objects:
        select([item])
        # Do not let the first object change subsequent linked instances twice.
        if item.data.users > 1:
            item.data = item.data.copy()
        if operation == 'repair':
            mesh = bmesh.new()
            try:
                mesh.from_mesh(item.data)
                bmesh.ops.remove_doubles(mesh, verts=mesh.verts[:], dist=0.000001)
                bmesh.ops.recalc_face_normals(mesh, faces=mesh.faces[:])
                mesh.to_mesh(item.data)
                item.data.update()
            finally:
                mesh.free()
            continue
        if operation == 'bevel':
            # The stock builder emits separate vertices at hard edges and UV seams.
            mesh = bmesh.new()
            try:
                mesh.from_mesh(item.data)
                bmesh.ops.remove_doubles(mesh, verts=mesh.verts[:], dist=0.000001)
                mesh.to_mesh(item.data)
            finally:
                mesh.free()
            mod = item.modifiers.new('Studio • edge bevel', 'BEVEL')
            mod.limit_method = 'ANGLE'
            mod.angle_limit = math.radians(35)
            mod.width = value * max(item.dimensions) / 1000 / max(.0001, max(abs(k) for k in item.scale))
            mod.segments = 2
            mod.use_clamp_overlap = True
            mod.harden_normals = True
        elif operation == 'reduce':
            if len(item.data.polygons) < 8:
                continue
            mod = item.modifiers.new('Studio • decimate', 'DECIMATE')
            mod.ratio = value / 100.
            mod.use_collapse_triangulate = True
        elif operation == 'mirror':
            mod = item.modifiers.new('Studio • symmetry', 'MIRROR')
            mod.use_axis = (True, False, False)
            mod.use_bisect_axis = (True, False, False)
            mod.use_clip = True
            mod.use_mirror_merge = True
        else:
            raise ValueError("Unknown geometry operation.")
        require(bpy.ops.object.modifier_apply(modifier=mod.name), operation)
        if not item.data.polygons:
            raise ValueError(f"{item.name} would be empty.")


def add_pulse(objects, strength):
    # Animate the existing nozzles, exhaust lips and ignition rings relative
    # to their own pivots. glTF Y up becomes Blender Z up.
    moving = [obj for obj in objects if obj.name.startswith(('Nozzle_', 'Exhaust lip_', 'Ignition_'))]
    if not moving:
        raise ValueError("Select the Jetpack template with Nozzle_L and Nozzle_R parts.")
    for obj in moving:
        base = obj.location.copy()
        quat = obj.rotation_euler.to_quaternion() if obj.rotation_mode != 'QUATERNION' else obj.rotation_quaternion.copy()
        from mathutils import Quaternion
        obj.rotation_mode = 'QUATERNION'
        sign = 1 if obj.name.endswith('_L') else -1
        for frame, amount in ((0, 0), (5, .86), (10, .45), (15, 1), (21, .5), (26, .72), (32, 0)):
            obj.location = base
            obj.location.z -= strength * .016 * amount
            obj.rotation_quaternion = Quaternion((0, 1, 0), sign * strength * .12 * amount) @ quat
            obj.keyframe_insert(data_path='location', frame=frame)
            obj.keyframe_insert(data_path='rotation_quaternion', frame=frame)
        obj.animation_data.action.name = "Boost " + obj.name
    scene = bpy.context.scene
    scene.frame_start, scene.frame_end = 0, 32
    scene.render.fps = 30
    scene.frame_set(0)


def run(directory):
    request = json.loads((directory / 'request.json').read_text(encoding='utf-8-sig'))
    op = request['op']
    bounds = {"unwrap": (0, 32), "pack": (0, 32), "cube": (0, 32), "bevel": (1, 75),
              "repair": (0, 0), "reduce": (10, 99), "mirror": (0, 0), "pulse": (.1, 2),
              "blend": (0, 0), "copy": (0, 0)}
    if op not in bounds:
        raise ValueError("Unknown Blender operation.")
    amount = float(request.get("amount", 0))
    if not bounds[op][0] <= amount <= bounds[op][1]:
        raise ValueError("Value outside the tool's range.")
    source = directory / "source.glb"
    original = inspect_glb(source)
    if op == 'pulse' and original.get('animations'):
        raise ValueError("Use the timeline for an existing animation.")
    tracks = None
    if original.get('animations') and op != 'blend':
        if (len(original['scenes']) != 1
                or any('camera' in n or 'extensions' in n or 'weights' in n for n in original['nodes'])):
            raise ValueError("Use one animated scene without cameras, morphs or node extensions.")
        binary = binary_chunk(source, original)
        tracks = animation_data(original, binary)
        # A temporary ID follows each node through Blender's object ordering. This
        # avoids matching by label or applying a clip's first key as the rest pose.
        geometry = deepcopy(original)
        del geometry['animations']
        for i, node in enumerate(geometry['nodes']):
            node['name'] = f'SlyForgeNode{i}'
        source = directory / 'geometry.glb'
        write_glb(source, geometry, binary)
    require(bpy.ops.wm.read_factory_settings(use_empty=True), 'Clean scene')
    if op == 'blend' and original.get('animations'):
        # Native .blend files use actual editable F-curves, including subframes.
        bpy.context.scene.render.fps = 60
        bpy.context.scene.render.fps_base = 1
    require(bpy.ops.import_scene.gltf(filepath=str(source), import_pack_images=True, merge_vertices=False,
                                     import_shading='NORMALS', disable_bone_shape=True), 'GLB import')
    meshes = [obj for obj in bpy.context.scene.objects if obj.type == 'MESH']
    if not meshes:
        raise ValueError("There are no meshes to edit.")
    if op in ('unwrap', 'pack', 'cube'):
        unwrap(meshes, op, amount)
    elif op in ('bevel', 'reduce', 'repair', 'mirror'):
        modify(meshes, op, amount)
    elif op == 'pulse':
        add_pulse(meshes, amount)
    select(meshes)
    if op == 'blend':
        bpy.context.preferences.filepaths.save_version = 0
        bpy.ops.file.pack_all()
        require(bpy.ops.wm.save_as_mainfile(filepath=str(directory / 'result.blend'), compress=True,
                                           check_existing=False), 'Blend export')
    else:
        path = directory / 'candidate.glb'
        require(bpy.ops.export_scene.gltf(
            filepath=str(path), export_format='GLB', check_existing=False, export_yup=True,
            export_animations=op == 'pulse', export_animation_mode='ACTIVE_ACTIONS',
            export_nla_strips_merged_animation_name='Boost',
            export_force_sampling=op == 'pulse', export_frame_range=False, export_extras=True,
            export_cameras=False, export_lights=False, export_texcoords=True,
            export_normals=True, export_skins=True, export_materials='EXPORT'), 'GLB export')
        edited = inspect_glb(path)
        if tracks is not None:
            data = restore_tracks(original, tracks, edited, binary_chunk(path, edited))
            write_glb(path, edited, data)
            edited = inspect_glb(path)
            check_tracks(original, tracks, edited, binary_chunk(path, edited))
        elif bool(edited.get('animations')) != (op == 'pulse'):
            raise ValueError("The generated animation does not match the requested operation.")
        if len(edited.get('images', ())) < len(original.get('images', ())):
            raise ValueError("One or more textures would be lost.")
        if len(edited.get('skins', ())) < len(original.get('skins', ())):
            raise ValueError("The rig could not be preserved.")
        if op in ('unwrap', 'pack', 'cube') and any('TEXCOORD_0' not in p['attributes']
             for m in edited['meshes'] for p in m['primitives']):
            raise ValueError("The unwrap did not cover all mesh parts.")
        path.replace(directory / 'result.glb')
    print("SLYFORGE_OK", bpy.app.version_string, op, len(meshes), flush=True)


if __name__ == '__main__':
    try:
        run(Path(sys.argv[sys.argv.index('--') + 1]).resolve(strict=True))
    except Exception as error:
        print("SLYFORGE_ERROR", str(error).replace('\n', ' ')[:500], flush=True)
        raise
