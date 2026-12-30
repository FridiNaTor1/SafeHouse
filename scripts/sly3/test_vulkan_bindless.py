#!/usr/bin/env python3
"""Check the SPIR-V resource operand consumed by Sly 3's bindless reads."""

import argparse
from pathlib import Path
import shutil
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'cmake'))
import vulkan_shaders as vk


def sampled_operands(data):
    """Count NonUniform decorations on the actual image sampling operands."""
    words = struct.unpack(f'<{len(data) // 4}I', data)
    decorated = set()
    samples = []
    at = 5
    while at < len(words):
        count, op = words[at] >> 16, words[at] & 0xffff
        if not count or at + count > len(words):
            raise ValueError('invalid SPIR-V instruction')
        if op == 71 and words[at + 2] == 5300:  # OpDecorate NonUniform
            decorated.add(words[at + 1])
        if op in (87, 88):  # OpImageSampleImplicitLod, OpImageSampleExplicitLod
            samples.append((op, words[at + 3]))
        at += count
    return sorted((op, operand in decorated) for op, operand in samples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--glslang', default=shutil.which('glslangValidator') or shutil.which('glslang'))
    args = parser.parse_args()
    if not args.glslang:
        parser.error('specify --glslang or put glslangValidator on PATH')
    cases = ['glob_bindless', 'glob_bindless_pull', 'glob_geom_nokill_bindless_pullvol',
             'glob_bindless_material', 'glob_geom_bindless_pull_material']
    programs = {key: (v, g, f, defs) for key, v, g, f, defs, _ in vk.PROGRAMS + vk.material_programs(vk.PROGRAMS)}
    failures = []
    with tempfile.TemporaryDirectory() as work:
        for key in cases:
            v, g, f, defs = programs[key]
            result = vk.build_program(ROOT, key, (v, g, f), defs, 'Sly3-Release', Path(work), args.glslang)
            # Every texture lookup has one varying handle and one ordinary bound fallback.
            # Only the mod materials' own variants also sample a fixed LOD: the others must not carry that code.
            expected = [(87, False), (87, True)]
            if 'SLY_MATERIAL' in defs:
                expected += [(88, False), (88, True)]
            for variant in ('data', 'ubo', 'mv'):
                binary = result['stages']['frag'][variant]
                if binary is not None and sampled_operands(binary) != expected:
                    failures.append(f'{key}/{variant}: {sampled_operands(binary)} expected {expected}')
    if failures:
        raise SystemExit('\n'.join(failures))
    print('Vulkan bindless sampling passed for', ', '.join(cases))


if __name__ == '__main__':
    main()
