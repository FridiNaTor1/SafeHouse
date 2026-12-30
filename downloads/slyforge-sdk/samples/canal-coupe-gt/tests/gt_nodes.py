"""Verify the six dashboard nodes or emit include/gt_nodes.h without a toolchain."""
import argparse
import json
import math
from pathlib import Path
import struct
import sys


PIVOTS = {
    'gt_steering': (-.330, 1.055, .315),
    'gt_speed_needle': (-.388, 1.123, .505),
    'gt_rpm_needle': (-.272, 1.123, .505),
    'gt_accelerator': (-.232, .770, .415),
    'gt_brake': (-.414, .770, .415),
    'gt_selector': (0., .665, -.105),
}


def read_glb(path):
    data = path.read_bytes()
    magic, version, size, length, kind = struct.unpack_from('<4sIII4s', data)
    if (magic, version, size, kind) != (b'glTF', 2, len(data), b'JSON') or 20 + length > size:
        raise ValueError(f'{path} is not a binary glTF 2.0 model')
    return json.loads(data[20:20 + length])


def bindings(doc):
    """Validate the authored GT rig. Stock Studio can regenerate model_body.hpp after editing."""
    nodes = doc['nodes']
    parents = {child: i for i, node in enumerate(nodes) for child in node.get('children', [])}
    roots = doc['scenes'][doc.get('scene', 0)]['nodes']
    for name, pivot in PIVOTS.items():
        indices = [i for i, node in enumerate(nodes) if node.get('name') == name]
        if len(indices) != 1:
            raise ValueError(f'Expected exactly one {name} node, found {len(indices)}')
        index = indices[0]
        node = nodes[index]
        if 'skin' in node or 'mesh' not in node:
            raise ValueError(f'{name} needs a rigid mesh of its own')
        primitives = doc['meshes'][node['mesh']]['primitives']
        if not any(doc['accessors'][prim['attributes']['POSITION']]['count'] >= 3 for prim in primitives):
            raise ValueError(f'{name} has no drawable geometry')
        # The GT export uses translation-only nodes. Accept identity grouping
        # and translated parents, but never silently guess a rotated pivot.
        xyz = [0., 0., 0.]
        cursor = index
        seen = set()
        while True:
            if cursor in seen:
                raise ValueError(f'Cycle on the path to {name}')
            seen.add(cursor)
            part = nodes[cursor]
            if ('matrix' in part or part.get('scale', [1, 1, 1]) != [1, 1, 1]
                    or part.get('rotation', [0, 0, 0, 1]) != [0, 0, 0, 1]):
                raise ValueError(f'{name} needs translation-only model axes')
            xyz = [a + b for a, b in zip(xyz, part.get('translation', [0., 0., 0.]), strict=True)]
            if cursor not in parents:
                break
            cursor = parents[cursor]
        if cursor not in roots or not math.dist(xyz, pivot) < .00001:
            raise ValueError(f'{name} inactive or misplaced, got {xyz}, expected {pivot} metres')
        yield name, index, xyz


def render(doc):
    lines = [
        '#pragma once',
        '// GT cockpit bindings. To update after a model edit, generate the',
        '// Studio model header named body. gt_cockpit.h uses it automatically.',
        'namespace model_body {',
        'struct Pivot { float x, y, z; };',
        'struct Binding { unsigned index; Pivot model_pivot; };',
    ]
    for name, index, xyz in bindings(doc):
        coords = ', '.join(f'{v:.7f}f' for v in xyz)
        lines.append(f'inline constexpr Binding node_{name}{{{index}u, {{{coords}}}}};')
    return '\n'.join([*lines, '}', ''])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('glb', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', metavar='HEADER', type=Path)
    mode.add_argument('--write', action='store_true', help='update the adjacent project include/gt_nodes.h')
    args = parser.parse_args()
    body = render(read_glb(args.glb))
    if args.check:
        if args.check.read_text(encoding='ascii') != body:
            raise SystemExit('GT node indices or pivots have changed, update gt_nodes.h')
        print('GT model and all six part bindings match')
    elif args.write:
        header = Path(__file__).resolve().parents[1] / 'include' / 'gt_nodes.h'
        header.write_bytes(body.encode('ascii'))
        print(header)
    else:
        sys.stdout.write(body)


if __name__ == '__main__':
    main()
