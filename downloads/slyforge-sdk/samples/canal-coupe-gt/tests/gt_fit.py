"""Read-only GT rig checks on a GLB and vehicles.json, without a running game."""
import argparse
import json
import math
from pathlib import Path
import struct
from gt_nodes import bindings, read_glb


def local(node):
    """glTF stores matrices in column-major order and composes T * R * S."""
    if 'matrix' in node:
        m = node['matrix']
        return tuple(tuple(m[4 * c + r] for c in range(4)) for r in range(4))
    q = node.get('rotation', [0, 0, 0, 1])
    norm = math.hypot(*q)
    if not abs(norm - 1.) <= .001:
        raise ValueError(f'Invalid quaternion on {node.get("name")}')
    x, y, z, w = [n / norm for n in q]
    a, b, c = node.get('scale', [1., 1., 1.])
    u, v, t = node.get('translation', [0., 0., 0.])
    return (
        (a * (1 - 2*y*y - 2*z*z), b * (2*x*y - 2*z*w), c * (2*x*z + 2*y*w), u),
        (a * (2*x*y + 2*z*w), b * (1 - 2*x*x - 2*z*z), c * (2*y*z - 2*x*w), v),
        (a * (2*x*z - 2*y*w), b * (2*y*z + 2*x*w), c * (1 - 2*x*x - 2*y*y), t),
        (0., 0., 0., 1.),
    )


def world_matrices(doc):
    stack = [(i, local({})) for i in doc['scenes'][doc.get('scene', 0)]['nodes']]
    seen = set()
    while stack:
        index, parent = stack.pop()
        if index in seen:
            raise ValueError(f'Duplicate node or cycle at {index}')
        seen.add(index)
        node = doc['nodes'][index]
        columns = list(zip(*local(node)))
        world = tuple(tuple(sum(a * b for a, b in zip(row, col)) for col in columns) for row in parent)
        stack.extend((child, world) for child in node.get('children', []))
        yield node, world


def points(doc, glb, dash=None, lamps=None):
    """Read closed-door rest geometry, including the authored hinge basis."""
    data = memoryview(glb)[28 + struct.unpack_from('<I', glb, 12)[0]:]
    wheels = {prefix + axle + side for prefix in ('wheel_', 'hub_')
              for axle in ('front_', 'rear_') for side in ('left', 'right')}
    for node, world in world_matrices(doc):
        if 'mesh' not in node:
            continue
        name = node.get('name', '')
        if name in wheels:
            continue
        vertices = []
        for prim in doc['meshes'][node['mesh']]['primitives']:
            first = len(vertices)
            acc = doc['accessors'][prim['attributes']['POSITION']]
            if acc['componentType'] != 5126 or acc['type'] != 'VEC3' or 'sparse' in acc:
                raise ValueError(f'Expected contiguous floating positions on {name}')
            view = doc['bufferViews'][acc['bufferView']]
            start = view.get('byteOffset', 0) + acc.get('byteOffset', 0)
            for j in range(acc['count']):
                x, y, z = struct.unpack_from('<fff', data, start + j * view.get('byteStride', 12))
                vertices.append(tuple(a*x + b*y + c*z + t for a, b, c, t in world[:3]))
            target = {'instrument_panel': dash, 'matrix_headlamps': lamps}.get(name)
            if target is not None:
                if 'indices' in prim:
                    idx = doc['accessors'][prim['indices']]
                    source = doc['bufferViews'][idx['bufferView']]
                    fmt = {5121: '<B', 5123: '<H', 5125: '<I'}[idx['componentType']]
                    start = source.get('byteOffset', 0) + idx.get('byteOffset', 0)
                    step = source.get('byteStride', struct.calcsize(fmt))
                    order = [struct.unpack_from(fmt, data, start + j * step)[0] for j in range(idx['count'])]
                else:
                    order = range(len(vertices) - first)
                for j in range(0, len(order), 3):
                    target.append(tuple(vertices[first + order[j + k]] for k in range(3)))
        yield name, vertices


def shaft(v):
    x, y, z = v
    return x, .96 * y + .28 * z, -.28 * y + .96 * z


def depth_at(x, y, a, b, c, det):
    """Z of a triangle at (x, y), or None outside the projected triangle."""
    u = ((b[1]-c[1])*(x-c[0]) + (c[0]-b[0])*(y-c[1])) / det
    v = ((c[1]-a[1])*(x-c[0]) + (a[0]-c[0])*(y-c[1])) / det
    w = 1-u-v
    if min(u, v, w) >= -1e-6:
        return u*a[2]+v*b[2]+w*c[2]


def lens_clearances(lamps, mounts):
    """Cast toward GLB -Z to the actual glass surface at each light mount."""
    gaps = {}
    for side, sign in [('left', -1), ('right', 1)]:
        main = 'headlight_' + side
        if not 0 < sign * mounts[main][0] < sign * mounts[main + '_aux'][0]:
            raise ValueError(f'Swapped or overlapping lights at {side}')
        for name in (main, main + '_aux'):
            x, y, z = mounts[name]
            front = -math.inf
            for a, b, c in lamps:
                det = (b[1]-c[1])*(a[0]-c[0]) + (c[0]-b[0])*(a[1]-c[1])
                if abs(det) < 1e-12:
                    continue
                hit = depth_at(x, y, a, b, c, det)
                if hit is not None:
                    front = max(front, hit)
            # A small offset prevents depth fighting. A buried source, a
            # detached source or a ray that misses the housing must fail.
            gaps[name] = z-front
            if not 0 <= gaps[name] <= .012:
                raise ValueError(f'{name} is {gaps[name]*1000:.2f} mm from the front lens')
    return gaps


def occluded(dash, pivot, tip):
    """Orthographic rays along the gauge shaft, excluding the moving needle."""
    projected = []
    for triangle in dash:
        a, b, c = [shaft(tuple(x-y for x, y in zip(v, pivot))) for v in triangle]
        if min(a[2], b[2], c[2]) >= tip[2] - .0001:
            continue
        det = (b[1]-c[1])*(a[0]-c[0]) + (c[0]-b[0])*(a[1]-c[1])
        if abs(det) > 1e-12:
            projected.append((a, b, c, det))
    radius = math.hypot(*tip[:2])
    blocked = []
    for angle in range(0, 241, 2):
        t = math.radians(angle)
        for r in (.65, .95):
            x = r * (tip[0] * math.cos(t) - tip[1] * math.sin(t))
            y = r * (tip[0] * math.sin(t) + tip[1] * math.cos(t))
            for a, b, c, det in projected:
                hit = depth_at(x, y, a, b, c, det)
                if hit is not None and hit < tip[2] - .0001:
                    blocked.append(angle)
                    break
    return dict(radiusM=radius, rays=242, blocked=len(blocked), affectedAnglesDeg=sorted(set(blocked)))


def check_mounts(doc, records):
    """Studio reads root GLB transforms, the game reads the JSON copy."""
    roots = set(doc['scenes'][doc.get('scene', 0)]['nodes'])
    records_by_name = {m['name']: m for m in records}
    if len({name.casefold() for name in records_by_name}) != len(records) or len(records) > 64:
        raise ValueError('Too many or non-unique vehicle mounts')
    seen = set()
    for i, node in enumerate(doc['nodes']):
        kind = node.get('extras', {}).get('slyForgeAttachmentType')
        if kind is None:
            continue
        name = node['name']
        if (kind not in ('interaction', 'seat', 'hinge', 'light') or i not in roots or
                'matrix' in node or name in seen or name not in records_by_name):
            raise ValueError(f'Unsupported or duplicate GLB attachment {name} ({kind})')
        seen.add(name)
        item = records_by_name[name]
        pos = item['position']
        rotation = item['rotation']
        other = node.get('rotation', [0., 0., 0., 1.])
        if (item['type'] != kind or len(pos) != 3 or not all(abs(v) <= 10 for v in pos)
                or not math.dist(pos, node.get('translation', [0., 0., 0.])) < .00001
                or len(rotation) != 4 or not abs(math.hypot(*rotation) - 1.) <= .01
                or not min(math.dist(rotation, other), math.dist(rotation, [-x for x in other])) < .00001):
            raise ValueError(f'Inconsistent GLB and vehicles.json mount {name}')
    if seen != records_by_name.keys():
        raise ValueError(f'Missing GLB mounts {records_by_name.keys() - seen}')
    for limb in ('left_grip', 'right_grip', 'left_foot', 'right_foot'):
        if records_by_name['driver_' + limb]['type'] != 'interaction':
            raise ValueError(f'Invalid contact type on {limb}')
    return {name: m['position'] for name, m in records_by_name.items()}


def check(path, settings):
    vehicle, = json.loads(settings.read_text(encoding='utf-8-sig'))['vehicles']
    doc = read_glb(path)
    mounts = check_mounts(doc, vehicle['mounts'])
    pivots = {name: xyz for name, _, xyz in bindings(doc)}
    cabin, dash, lamps = {}, [], []
    door_parts = {doc['nodes'][child]['name']: node['name'] for node in doc['nodes']
                  if node.get('name') in ('left_door_hinge', 'right_door_hinge')
                  for child in node['children']}
    radii = {'left_door_hinge': 0., 'right_door_hinge': 0.}
    left, right = 0., 0.
    for name, group in points(doc, path.read_bytes(), dash, lamps):
        left = min(left, min(p[0] for p in group))
        right = max(right, max(p[0] for p in group))
        if name in pivots:
            cabin[name] = [tuple(a - b for a, b in zip(p, pivots[name])) for p in group]
        if name in door_parts:
            hinge = door_parts[name]
            ox, _, oz = mounts[hinge]
            radii[hinge] = max(radii[hinge], max(math.hypot(x-ox, z-oz) for x, _, z in group))
    # AuthoredDoorLanding measures the distance to the entire closed body,
    # including mirrors. A scripted seat request needs at least 22 cm.
    clearance = [left - mounts['driver_entry'][0], mounts['passenger_entry'][0] - right]
    if min(clearance) < .22:
        raise ValueError(f'Entry-to-body gap too small, driver/passenger {clearance} m')
    # A positive margin bounds the gap to the stationary entry point through
    # the whole swing. The native actor follows a moving curve, so a negative
    # margin alone is not proof of any rendered overlap.
    margins = []
    for seat, hinge in [('driver_entry', 'left_door_hinge'), ('passenger_entry', 'right_door_hinge')]:
        if not radii[hinge]:
            raise ValueError(f'Missing moving door meshes at {hinge}')
        x, _, z = mounts[seat]
        ox, _, oz = mounts[hinge]
        margins.append(math.hypot(x-ox, z-oz) - radii[hinge])

    # Rotate the two fixed grip targets into the rest frame, then measure
    # distance to the closest actual vertex. This upper-bounds surface gap.
    rim = [shaft(p) for p in cabin['gt_steering']]
    gaps = []
    for hand in ('driver_left_grip', 'driver_right_grip'):
        x, y, z = shaft([a - b for a, b in zip(mounts[hand], pivots['gt_steering'])])
        for degrees in range(-34, 35):
            c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
            target = (c * x + s * y, -s * x + c * y, z)
            gaps.append(min(math.dist(target, point) for point in rim))
    if max(gaps) > .035:
        raise ValueError(f'Fixed hand slips outside the steering rim by up to {max(gaps):.4f} m')

    if not dash:
        raise ValueError('Missing instrument_panel mesh for the visibility check')
    rests, visibility = {}, {}
    for name in ('gt_speed_needle', 'gt_rpm_needle'):
        tip = max(map(shaft, cabin[name]), key=lambda v: math.hypot(v[0], v[1]))
        x, y, _ = tip
        rests[name] = math.degrees(math.atan2(-x, y))
        if abs(rests[name] + 120) > 12:
            raise ValueError(f'Dial {name} starts at {rests[name]:.1f} degrees from vertical')
        visibility[name] = occluded(dash, pivots[name], tip)

    pedal_min = {}
    for name, limit in [('gt_accelerator', 12), ('gt_brake', 8)]:
        floor = []
        for degrees in range(limit + 1):
            c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
            floor.append(min(pivots[name][1] + c * y + s * z for _, y, z in cabin[name]))
        pedal_min[name] = min(floor)
    return dict(lensClearanceM=lens_clearances(lamps, mounts),
                entryGapM=clearance, entryBeyondDoorRadiusM=margins,
                gripSamples=len(gaps), maxGripVertexGapM=max(gaps),
                needleStartDeg=rests, dialVisibility=visibility, lowestPedalYM=pedal_min)


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('glb', type=Path)
    args.add_argument('vehicles', type=Path)
    files = args.parse_args()
    metrics = check(files.glb, files.vehicles)
    print(json.dumps(metrics, indent=2))
    if any(v['blocked'] for v in metrics['dialVisibility'].values()):
        raise SystemExit('A fixed dashboard triangle occludes at least one sampled needle position')
