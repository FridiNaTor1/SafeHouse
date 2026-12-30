"""SlyForge's private, file-based Blender worker. One isolated job per process.

Inputs are self-contained binary glTF models from the Studio viewport. No Python,
Blender startup files, paths or driver expressions come from the project.
Run with --background --factory-startup --disable-autoexec --offline-mode.
"""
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
        if (magic, version, total, kind) != (b'glTF', 2, path.stat().st_size, b'JSON') or length > total - 20:
            raise ValueError("Invalid GLB header.")
        root = json.loads(stream.read(length))
    if any('uri' in entry for key in ('buffers', 'images') for entry in root.get(key, ())):
        raise ValueError("Embed resources in the GLB before importing it into Blender.")
    if not root.get('meshes') or len(root.get('nodes', ())) > 25000:
        raise ValueError("Empty model or too many objects.")
    return root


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
    require(bpy.ops.wm.read_factory_settings(use_empty=True), 'Clean scene')
    bpy.context.scene.render.fps = 30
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
        path = directory / 'result.glb'
        # Match actions on separate objects by their original glTF NLA track.
        require(bpy.ops.export_scene.gltf(
            filepath=str(path), export_format='GLB', check_existing=False, export_yup=True,
            export_animations=bool(original.get('animations')) or op == 'pulse',
            export_animation_mode='ACTIVE_ACTIONS' if op == 'pulse' else 'NLA_TRACKS',
            export_nla_strips_merged_animation_name='Boost',
            export_force_sampling=True, export_frame_range=False, export_extras=True,
            export_cameras=False, export_lights=False, export_texcoords=True,
            export_normals=True, export_skins=True, export_materials='EXPORT'), 'GLB export')
        edited = inspect_glb(path)
        if len(edited.get('animations', ())) < max(int(op == 'pulse'), len(original.get('animations', ()))):
            raise ValueError("Some animation clips could not survive this operation.")
        if len(edited.get('images', ())) < len(original.get('images', ())):
            raise ValueError("One or more textures would be lost.")
        if len(edited.get('skins', ())) < len(original.get('skins', ())):
            raise ValueError("The rig could not be preserved.")
        if op in ('unwrap', 'pack', 'cube') and any('TEXCOORD_0' not in p['attributes']
             for m in edited['meshes'] for p in m['primitives']):
            raise ValueError("The unwrap did not cover all mesh parts.")
    print("SLYFORGE_OK", bpy.app.version_string, op, len(meshes), flush=True)


if __name__ == '__main__':
    try:
        run(Path(sys.argv[sys.argv.index('--') + 1]).resolve(strict=True))
    except Exception as error:
        print("SLYFORGE_ERROR", str(error).replace('\n', ' ')[:500], flush=True)
        raise
