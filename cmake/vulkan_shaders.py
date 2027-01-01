#!/usr/bin/env python3
"""Compiles Sly 2's GLSL to SPIR-V for its Vulkan renderer (platform/vulkan/gl_vulkan.cpp), at build time.

    vulkan_shaders.py --source REPO --output DIR --glslang PATH/glslangValidator

The Vulkan renderer runs the game's OpenGL calls on Vulkan (the same split as the Switch's deko3d layer), so it needs
every program the game builds (its GLSHADER Init / FInit calls, with the variants it asks for) as SPIR-V, and the
tables the GL layer stands in for the driver's linker with. This script shares cmake/switch_shaders.py's parsing (the
loose uniforms' std140 layout, the stage interfaces matched by name) and writes DIR/vk_shaders.cpp, which defines the
table platform/vulkan/vk_shaders.h declares:

- the loose uniforms become one push-constant block (std140 offsets, after the samplers' slots): glUniform* write the
  program's copy, each draw pushes what changed;
- each sampler becomes a pair of indices into the global descriptor arrays (set 0: every texture and sampler, bound
  once), pushed at offset 8 x its binding: `texture(tex, uv)` reads sampler2D(caneTex2D[i], caneSamplers[j]);
- ARB_bindless_texture's sampler2D(handle) (glob's BINDLESS variant) reads the same arrays with the handle's halves
  (the layer's handles are those indices), nonuniform;
- the storage buffers keep their bindings in set 1 (push descriptors);
- gl_VertexID is gl_VertexIndex (both include the base vertex);
- the same arithmetic as Mesa's GLSL compiler makes of the OpenGL sources, so both renderers compute the same bits: a
  matrix times a vector is summed column by column from the first (Mesa's SPIR-V path sums from the last, with fused
  multiply-adds), normalize() is v * inversesqrt(dot(v, v)) (the SPIR-V path divides by the length), and inverse() of a
  mat3 is Mesa's GLSL built-in (cofactors, then each column / the determinant). The pictures then match bit for bit;
  without it a pixel here and there differs by one (floor() of a product near a whole number).

Per-state specialization (the glob programs): the loose uniforms a draw packet's state sets once for a run (SPEC: the
texture function, colour source, blend-pair mode, alpha test, fog black) are read through specialization constants:
`name` becomes a global set at main()'s start from the constant `caneS_name` (constant_id = its SPEC index + 1) where
bit i of `caneSpecMask` (constant_id 0) is set, else from the push block's member (renamed `caneU_name`). A pipeline
made without specialization info (mask 0) reads the push block as before, computing the same bits; one made with a
state's values (the layer's PacketState spec, SLY2N_VKSPEC) has those branches folded away by the driver. `specMask`
in the table: the SPEC uniforms the program's stages read.

The variants are switch_shaders.py's plus BINDLESS (the game asks for it with the extension's #extension line, which
the layer reads as the define). VULKAN is defined for every program.

Two views (VR multiview, VK_KHR_multiview: both eyes in one render pass): each stage whose result depends on the eye is
compiled a second time with CANE_MULTIVIEW defined (`spirvMv`; the layer takes it for a pipeline of a two-view pass).
The eye's own values come from the storage block CaneViews (set 1, binding 11), indexed by gl_ViewIndex: the frame
matrix and camera position for every program that reads them (MV_UNIFORMS), the frame copies' texel offsets for the
fragment programs that read texDate / texAlpha (render.cpp keeps both views' copies side by side), and per-program
values (MV_PROGRAM); a stage may also have code of its own under #ifdef CANE_MULTIVIEW. The variant reads exactly
the values the eye-by-eye pass pushes, so both make the same bits.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import switch_shaders as sw  # noqa: E402
import glsl_fuse  # noqa: E402

SLY2 = 'Sly2-Release'
SLY2_ONLY = 'Sly2-Release only'   # (programs of Sly 2's own files, not built for another game's --game: VR's)
SLY2_SHARED = 'Sly2-Release shared'   # (Sly 2's files every game builds from that folder: platform/render's FSR 1)
_glob = [
    # key suffix, geometry, defines
    ('', None, {}),
    ('_geom', 'glob.geom', {'GEOM': '1'}),
    ('_nokill', None, {'NOKILL': '1'}),
    ('_geom_nokill', 'glob.geom', {'GEOM': '1', 'NOKILL': '1'}),
]
PROGRAMS = []
for suffix, geom, defs in _glob:
    PROGRAMS.append(('glob' + suffix, 'glob.vert', geom, 'glob.frag', dict(defs), SLY2))
    PROGRAMS.append(('glob' + suffix + '_bindless', 'glob.vert', geom, 'glob.frag', dict(defs, BINDLESS='1'), SLY2))
    # (vertex pulling and the one blend pipeline, gl.cpp g_fDrawUniform / g_fBlend1: the Vulkan renderer on Android)
    PROGRAMS.append(('glob' + suffix + '_pull', 'glob.vert', geom, 'glob.frag', dict(defs, CANE_PULL='1', CANE_BLEND1='1'), SLY2))
    PROGRAMS.append(('glob' + suffix + '_bindless_pull', 'glob.vert', geom, 'glob.frag',
                     dict(defs, BINDLESS='1', CANE_PULL='1', CANE_BLEND1='1'), SLY2))
# (the same, without CANE_BLEND1's second output: gl.cpp glGlobShaderVol, the projected volumes' colour draws; with the
# second output the Quest 3S's Adreno hangs drawing them while its video capture preempts the GPU)
for suffix, geom, defs in _glob:
    if 'NOKILL' in defs:
        PROGRAMS.append(('glob' + suffix + '_pullvol', 'glob.vert', geom, 'glob.frag', dict(defs, CANE_PULL='1'), SLY2))
        PROGRAMS.append(('glob' + suffix + '_bindless_pullvol', 'glob.vert', geom, 'glob.frag',
                         dict(defs, BINDLESS='1', CANE_PULL='1'), SLY2))
# (throwaway experiment, SLY2N_VKFP16=1 / 2: glob's fragment maths partly / fully in float16; see notes/VKGPU section 3)
for k, v, g, f, d, dr in list(PROGRAMS):
    for level in ('1', '2'):
        PROGRAMS.append((k + '_fp16_' + level, v, g, f, dict(d, CANE_FP16=level), dr))
PROGRAMS += [
    ('celborder', 'celborder.vert', None, 'celborder.frag', {}, SLY2),
    ('hud', 'hud.vert', None, 'hud.frag', {}, SLY2),
    ('overlay', 'overlay.vert', None, 'overlay.frag', {}, SLY2),
    ('particle', 'particle.vert', None, 'particle.frag', {}, SLY2),
    ('screen', 'screen.vert', None, 'screen.frag', {}, SLY2),
    ('shadowcombine', 'shadowcombine.vert', None, 'shadowcombine.frag', {}, SLY2),
    ('shadowdate', 'shadowcombine.vert', None, 'shadowdate.frag', {}, SLY2),
    # (the shadow phases' frame alpha read in place: the colour attachment as input attachment, set 1 binding 16; the
    # layer offers them with VK_KHR_dynamic_rendering_local_read)
    ('shadowcombine_fetch', 'shadowcombine.vert', None, 'shadowcombine.frag', {'CANE_FETCH': '1'}, SLY2),
    ('shadowdate_fetch', 'shadowcombine.vert', None, 'shadowdate.frag', {'CANE_FETCH': '1'}, SLY2),
    ('shadowvol', 'shadowvol.vert', None, 'shadowvol.frag', {}, SLY2),
    ('shadowvol_nokill', 'shadowvol.vert', None, 'shadowvol.frag', {'NOKILL': '1'}, SLY2),
    # (VR, vr.cpp: the panel's copy, the comfort vignette, the RC table's aim mark)
    ('vrcopy', 'vrfull.vert', None, 'vrcopy.frag', {}, SLY2_ONLY),
    ('vrcopy_array', 'vrfull.vert', None, 'vrcopy.frag', {'CANE_ARRAY': '1'}, SLY2_ONLY),
    ('vrvignette', 'vrfull.vert', None, 'vrvignette.frag', {}, SLY2_ONLY),
    ('vrmark', 'vrmark.vert', None, 'vrmark.frag', {}, SLY2_ONLY),
    # (upscaling, fsr.h: FSR 1's two passes; the EASU from a two-layer eye target too, a layer a draw)
    ('fsreasu', 'vrfull.vert', None, 'fsreasu.frag', {}, SLY2_SHARED),
    ('fsreasu_array', 'vrfull.vert', None, 'fsreasu.frag', {'CANE_ARRAY': '1'}, SLY2_SHARED),
    ('fsrrcas', 'vrfull.vert', None, 'fsrrcas.frag', {}, SLY2_SHARED),
]
def material_programs(table):
    """Sly 3's glob programs for the runs with a mod's material (gl.cpp FBuildGlobMaterial): their cutout discards."""
    return [(key + '_material', vert, geom, frag, dict(defines, SLY_MATERIAL='1'), directory)
            for key, vert, geom, frag, defines, directory in table
            if frag == 'glob.frag' and 'NOKILL' not in defines and 'CANE_FP16' not in defines]


# Sly 1 (--game Sly1/Sly1-Release: the submodule's game folder): its GLSHADER programs (gl.cpp GL::InitGL) and the
# shadow layers' copy (shadow.cpp). Their std140 uniform blocks (the camera CMGL, blip's BlipGroup) are read as storage
# blocks in set 1 at UBO_SLOT + their binding: the layer binds GL_UNIFORM_BUFFER index i there.
SLY1 = 'Sly1 game'
SLY1_PROGRAMS = [
    ('glob', 'glob.vert', None, 'glob.frag', {}, SLY1),
    # (devices without vertexPipelineStoresAndAtomics: the lighting cache written by a compute stage ahead of the render
    # pass, CACHE_FILL; where that does not work either, no cache)
    ('glob_cacheread', 'glob.vert', None, 'glob.frag', {'CANE_CACHEREAD': '1'}, SLY1),
    ('glob_novtxstore', 'glob.vert', None, 'glob.frag', {'CANE_NOVTXSTORE': '1'}, SLY1),
    ('celborder', 'celborder.vert', None, 'celborder.frag', {}, SLY1),
    ('dysh', 'dysh.vert', None, 'dysh.frag', {}, SLY1),
    ('geom', 'geom.vert', None, 'geom.frag', {}, SLY1),
    ('blot', 'blot.vert', None, 'blot.frag', {}, SLY1),
    ('blip', 'blip.vert', None, 'blip.frag', {}, SLY1),
    ('screen', 'screen.vert', None, 'screen.frag', {}, SLY1),
    ('shadowalpha', 'shadowalpha.vert', None, 'shadowalpha.frag', {}, SLY1),
    # (its debug window: Dear ImGui's draw lists, platform/render/imgui_gl.cpp)
    ('cane_imgui', 'imgui.vert', None, 'imgui.frag', {}, 'platform/vulkan/shaders'),
]
UBO_SLOT = 14
# The programs with a compute stage made from their vertex stage's source: the define it is preprocessed with in place of
# the program's own.
CACHE_FILL = {'glob_cacheread': 'CANE_CACHEFILL'}
# Agl (--game ape-common/agl/shaders): the hand-written shader families (Bentley-Release/notes/
# RENDER.md) with the variants the render layer asks for (ape-common/agl/agl_families.cpp ProgramKey::defines:
# LIT 0 / 1 / 2, PROP, SPEC, NRM, SKIN) and the post chain's programs (agl_frame.cpp).
AGL_SHADER_DIR = 'ape-common/agl/shaders'
BENTLEY = 'Agl shaders'


def _bentley_programs():
    out = []

    def add(key, base, defs, vert=None, frag=None):
        out.append((key, (vert or base) + '.vert', None, (frag or base) + '.frag', defs, BENTLEY))
    for base, extra in (('sly_lit', [{}, {'PROP': '1'}]), ('sly_character', [{}])):
        for e in extra:
            for skin in ([0, 1] if base == 'sly_character' else [0]):
                for lit, spec in ((0, 0), (1, 0), (2, 0), (2, 1)):
                    d = dict(e, LIT=str(lit))
                    if spec:
                        d['SPEC'] = '1'
                    if skin:
                        d['SKIN'] = '1'
                    add('bentley_' + base + ''.join('_%s%s' % (k.lower(), v) for k, v in sorted(d.items())), base, d)
    # (Sly 4's SlyHeightFog: the plain, _W and _W_R variants)
    for w, r in ((0, 0), (1, 0), (1, 1)):
        add('bentley_sly_heightfog_lit0_r%d_w%d' % (r, w), 'sly_heightfog', {'LIT': '0', 'R': str(r), 'W': str(w)})
    # (Sly 4's SlyTextureWarp: sly_lit with WARP, unlit and per vertex)
    for lit in (0, 1):
        add('bentley_sly_lit_lit%d_warp1' % lit, 'sly_lit', {'LIT': str(lit), 'WARP': '1'})
    for fur in (0, 1):
        base = 'sly_character2'
        for skin in (0, 1):
            for lit, nrm in ((0, 0), (2, 0), (2, 1)):
                d = {'LIT': str(lit)}
                if fur:
                    d['FUR'] = '1'
                if nrm:
                    d['NRM'] = '1'
                if skin:
                    d['SKIN'] = '1'
                add('bentley_' + base + ''.join('_%s%s' % (k.lower(), v) for k, v in sorted(d.items())), base, d)
    # (SlyEnvMap's per-pixel SlyEnvMapPP_Lit(_Spec) too: the taxi's windows, Mat_TaxiGlass2, count 4: PP_Lit_Spec_1;
    # without it the Vulkan layer dropped those draws and the street showed through the glass, hp-glass)
    for base in ('sly_eye', 'sly_envmap', 'sly_shrub', 'sly_caustics', 'sly_water2', 'sly_screenwarp'):
        for lit, spec in (((0, 0), (1, 0), (2, 0), (2, 1)) if base == 'sly_envmap' else ((0, 0), (1, 0))):
            for skin in ([0, 1] if base == 'sly_eye' else [0]):
                d = {'LIT': str(lit)}
                if spec:
                    d['SPEC'] = '1'
                if skin:
                    d['SKIN'] = '1'
                add('bentley_' + base + ''.join('_%s%s' % (k.lower(), v) for k, v in sorted(d.items())), base, d)
    for frag in ('post_copy', 'post_aa', 'post_gamma', 'post_depth'):
        add('bentley_' + frag, None, {}, vert='post', frag=frag)
    # (the upscaling: FSR 1's EASU and RCAS passes, post_fsr.frag)
    for fsr in (1, 2):
        add('bentley_post_fsr_%d' % fsr, None, {'FSR': str(fsr)}, vert='post', frag='post_fsr')
    # (the level's post effects: post_fx.frag's FX passes, the depth of field's mix)
    for fx in range(1, 12):   # (10: Sly 4's dark screen, 11: its light projectors)
        add('bentley_post_fx_%d' % fx, None, {'FX': str(fx)}, vert='post', frag='post_fx')
    add('bentley_post_fx_8_dof', None, {'FX': '8', 'DOF': '1'}, vert='post', frag='post_fx')
    # (the tile GPUs' path: the desaturation and / or System Cracker's layer composite in the depth of field's pass)
    add('bentley_post_fx_8_dof_desat', None, {'FX': '8', 'DOF': '1', 'DESAT': '1'}, vert='post', frag='post_fx')
    add('bentley_post_fx_8_dof_comp', None, {'FX': '8', 'DOF': '1', 'COMP': '1'}, vert='post', frag='post_fx')
    add('bentley_post_fx_8_dof_desat_comp', None, {'FX': '8', 'DOF': '1', 'DESAT': '1', 'COMP': '1'}, vert='post', frag='post_fx')
    # (the god rays: the light mask, the scatter, the composite)
    for gr in (1, 2, 3):
        add('bentley_post_godrays_%d' % gr, None, {'GR': str(gr)}, vert='post', frag='post_godrays')
    # (the hub's shadow maps: the casters' depth, the mask, the apply pass; the engine's 2D)
    for skin in (0, 1):
        add('bentley_shadow_depth' + ('_skin1' if skin else ''), 'shadow_depth', {'SKIN': '1'} if skin else {})
    add('bentley_shadow_mask', None, {}, vert='post', frag='shadow_mask')
    add('bentley_shadow_apply', None, {}, vert='post', frag='shadow_apply')
    add('bentley_ui2d', 'ui2d', {})
    add('bentley_sprite', 'sprite', {})
    for skin in (0, 1):
        add('bentley_outline' + ('_skin1' if skin else ''), 'outline', {'SKIN': '1'} if skin else {})
    return out


BENTLEY_PROGRAMS = _bentley_programs()
# (the layer's own: the masked clears' full-frame triangle, platform/vulkan/shaders)
NATIVE = 'platform/vulkan/shaders'
PROGRAMS += [('cane_clear', 'clear.vert', None, 'clear.frag', {}, NATIVE),
             ('cane_present', 'present.vert', None, 'present.frag', {}, NATIVE)]

STAGES = sw.STAGES
NOFUSE = bool(os.environ.get('CANE_VK_NOFUSE'))
SET_TEXTURES, SET_BUFFERS = 0, 1
# (devices with only Vulkan's minimum of 128 push-constant bytes, e.g. Mali, SwiftShader: a program whose block is
# larger also gets a variant that reads the same block, at the same offsets, from a uniform buffer with a dynamic offset
# in set 2; the layer picks the variant at device creation, platform/vulkan/gl_vulkan.cpp)
SET_UNIFORMS = 2
PUSH_MINIMUM = 128
INPUT_KIND = {'float': 0, 'int': 1, 'uint': 2}
# (two views: see the module comment) the eye's values by uniform name, in every program, and per source file
MV_BLOCK = ('layout(std430, binding = 11) readonly buffer CaneViews { mat4 caneViewMat[2]; vec4 caneViewPos[2]; '
            'vec4 caneViewAux[2]; ivec4 caneViewFetch; };\n')
MV_UNIFORMS = {'matWorldToClip': 'caneViewMat[gl_ViewIndex]', 'posCamera': 'caneViewPos[gl_ViewIndex].xyz'}
MV_PROGRAM = {'vrvignette.frag': {'center': 'caneViewAux[gl_ViewIndex].xy', 'scale': 'caneViewAux[gl_ViewIndex].zw'},
              'vrcopy.frag': {'layer': 'int(gl_ViewIndex)'}}
MV_FETCH = re.compile(r'texelFetch\(\s*(texDate|texAlpha)\s*,\s*ivec2\(gl_FragCoord\.xy\)')
VERT_INPUT = re.compile(r'layout\s*\(\s*location\s*=\s*(\d+)\s*\)\s*in\s+(\w+)\s+(\w+)\s*;')
SAMPLER_CTOR = {'sampler2D': ('caneTex2D', 'texture2D'), 'sampler2DArray': ('caneTexArray', 'texture2DArray')}

# (Mesa's GLSL lowering, written out: see the module comment)
HELPERS = """vec4 caneMulMV(mat4 m, vec4 v) { return m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3] * v.w; }
vec3 caneMulMV(mat3 m, vec3 v) { return m[0] * v.x + m[1] * v.y + m[2] * v.z; }
vec2 caneNormalize(vec2 v) { return v * inversesqrt(dot(v, v)); }
vec3 caneNormalize(vec3 v) { return v * inversesqrt(dot(v, v)); }
vec4 caneNormalize(vec4 v) { return v * inversesqrt(dot(v, v)); }
mat3 caneInverse(mat3 m)
{
    float f11_22_21_12 = m[1][1] * m[2][2] - m[2][1] * m[1][2];
    float f10_22_20_12 = m[1][0] * m[2][2] - m[2][0] * m[1][2];
    float f10_21_20_11 = m[1][0] * m[2][1] - m[2][0] * m[1][1];
    mat3 adj;
    adj[0][0] = f11_22_21_12;
    adj[1][0] = -f10_22_20_12;
    adj[2][0] = f10_21_20_11;
    adj[0][1] = -(m[0][1] * m[2][2] - m[2][1] * m[0][2]);
    adj[1][1] = m[0][0] * m[2][2] - m[2][0] * m[0][2];
    adj[2][1] = -(m[0][0] * m[2][1] - m[2][0] * m[0][1]);
    adj[0][2] = m[0][1] * m[1][2] - m[1][1] * m[0][2];
    adj[1][2] = -(m[0][0] * m[1][2] - m[1][0] * m[0][2]);
    adj[2][2] = m[0][0] * m[1][1] - m[1][0] * m[0][1];
    float det = m[0][0] * f11_22_21_12 - m[0][1] * f10_22_20_12 + m[0][2] * f10_21_20_11;
    return mat3(adj[0] / det, adj[1] / det, adj[2] / det);
}
"""
HELPER_MAT2 = "vec2 caneMulMV(mat2 m, vec2 v) { return m[0] * v.x + m[1] * v.y; }\n"
TOKEN = re.compile(r'\s+|(?P<tok>[A-Za-z_]\w*|\d+\.?\d*(?:[eE][-+]?\d+)?[uUfF]?|\.\d+(?:[eE][-+]?\d+)?[fF]?|\*=|[-+*/%<>=!&|^]=?|[()\[\]{}.,;?:~])')
KEYWORDS = {'return', 'if', 'else', 'for', 'while', 'do', 'switch', 'case', 'default', 'break', 'continue', 'discard',
            'in', 'out', 'inout', 'const', 'uniform', 'flat', 'noperspective', 'smooth'}
MATRIX_CALLS = {'inverse', 'caneInverse', 'transpose', 'mat2', 'mat3', 'mat4'}


# (per-state specialization) the glob uniforms a packet state fixes for its run; the order is the layer's (gl_vulkan.cpp
# kSpecNames) and the constant ids are index + 1 (0: caneSpecMask)
SPEC = ['fTextured', 'icolor', 'caneBlend1', 'ate', 'atst', 'aref', 'afailMode', 'fFogBlack']


def tokens(src):
    out = []
    for m in TOKEN.finditer(src):
        if m.group('tok'):
            out.append((m.group('tok'), m.start('tok'), m.end('tok')))
    return out


def gl_arithmetic(src, structs, mats):
    """Matrix x vector products, normalize() and inverse() rewritten as Mesa's GLSL compiler lowers them."""
    src = re.sub(r'\bnormalize\s*\(', 'caneNormalize(', src)
    src = re.sub(r'\binverse\s*\(', 'caneInverse(', src)
    fields = {f for body in structs.values() for kind, f, _ in body if kind.startswith('mat')}
    floats = set(re.findall(r'\bfloat\s+(\w+)', src))
    is_ident = lambda t: bool(re.fullmatch(r'[A-Za-z_]\w*', t)) and t not in KEYWORDS
    is_operand = lambda t: is_ident(t) or bool(re.fullmatch(r'[\d.]\S*', t))

    def match(toks, i, step):
        open_, close = ('(', ')') if toks[i][0] in '()' else ('[', ']')
        depth = 0
        while True:
            t = toks[i][0]
            if t == (close if step < 0 else open_):
                depth += 1
            elif t == (open_ if step < 0 else close):
                depth -= 1
                if depth == 0:
                    return i
            i += step

    def is_matrix(toks, a, b):   # the operand toks[a:b]
        t = [x[0] for x in toks[a:b]]
        if len(t) == 1:
            return t[0] in mats
        if t[-1] == ')' and t[0] in MATRIX_CALLS and t[1] == '(':
            return True
        if t[-1] == ']' and t[1] == '[' and match(toks, a + 1, 1) == b - 1:
            return t[0] in mats
        if len(t) >= 3 and t[-2] == '.':
            return t[-1] in fields
        return False

    while True:
        toks = tokens(src)
        done = True
        for k, (t, _, _) in enumerate(toks):
            if t != '*':
                continue
            # the left operand: a postfix expression ending just before the '*'
            i = k - 1
            while i >= 0:
                tt = toks[i][0]
                if tt in (')', ']'):
                    i = match(toks, i, -1) - 1
                    if i >= 0 and (is_ident(toks[i][0]) or toks[i][0] in (')', ']')):
                        continue
                    break
                if is_operand(tt):
                    i -= 1
                    if i >= 0 and toks[i][0] == '.':
                        i -= 1
                        continue
                    break
                break
            a = i + 1
            if a >= k or not is_matrix(toks, a, k):
                continue
            # the right operand: unary signs, a primary, its postfix parts
            j = k + 1
            while toks[j][0] in ('-', '+', '!'):
                j += 1
            if toks[j][0] == '(':
                j = match(toks, j, 1) + 1
            elif is_operand(toks[j][0]):
                j += 1
                if toks[j][0] == '(':
                    j = match(toks, j, 1) + 1
            else:
                fail(f'cannot read the operand after a matrix product: {src[toks[k][1]:toks[k][1] + 40]!r}')
            while toks[j][0] in ('[', '.'):
                j = match(toks, j, 1) + 1 if toks[j][0] == '[' else j + 2
            if is_matrix(toks, k + 1, j):
                continue   # (a matrix product: not lowered here)
            rt = [x[0] for x in toks[k + 1:j]]
            if (len(rt) == 1 and (rt[0] in floats or re.fullmatch(r'[\d.]\S*', rt[0]))) or \
               (len(rt) >= 3 and rt[-2] == '.' and re.fullmatch(r'[xyzwrgba]', rt[-1])):
                continue   # (a matrix times a scalar: not a matrix x vector product)
            left, right = src[toks[a][1]:toks[k - 1][2]], src[toks[k + 1][1]:toks[j - 1][2]]
            src = src[:toks[a][1]] + f'caneMulMV({left}, {right})' + src[toks[j - 1][2]:]
            done = False
            break
        if done:
            return src


def fail(message):
    raise SystemExit(f'vulkan_shaders.py: {message}')


def input_kind(kind):
    if kind.startswith('uvec') or kind == 'uint':
        return INPUT_KIND['uint']
    if kind.startswith('ivec') or kind == 'int':
        return INPUT_KIND['int']
    return INPUT_KIND['float']


def atmosphere_sources(game_dir):
    """Assemble exactly the same embedded stages as slyforge::atmosphere_detail::makeProgram."""
    def stage(header, variable):
        source = (game_dir / header).read_text(encoding='utf-8-sig')
        found = re.search(r'\b' + variable + r'(?:\[\])?\s*=\s*R"GLSL\((.*?)\)GLSL"', source, re.S)
        if not found:
            fail(f'{header}: missing atmosphere shader {variable}')
        return found.group(1)

    header = 'mod_atmosphere.h'
    return {'atmosphere.vert': stage(header, 'vertex'),
            'atmosphere.frag': stage(header, 'common') + stage(header, 'fogShader')
                               + stage('mod_surface_water.h', 'fragment') + stage(header, 'composite')}


def gl_clip_range(src):
    """A vertex stage written for OpenGL's clip volume (z in -w..w; Sly 1 never calls glClipControl), for Vulkan's (0..w):
    z' = (z + w) / 2 at every exit of main. The same near and far plane and the same depth values as OpenGL's; without it
    everything nearer than about twice the near clip is cut away."""
    src, n = re.subn(r'\bvoid\s+main\s*\(\s*(?:void)?\s*\)', 'void caneMain()', src)
    if n != 1:
        fail('gl_clip_range: no main()')
    return src + '\nvoid main()\n{\n    caneMain();\n    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n}\n'


# (the compute stage's own storage blocks, in the set of its own, platform/vulkan/gl_vulkan.cpp FillCache: the vertex
# buffer, what to do, the program's uniforms)
FILL_VERTICES, FILL_PARAMS, FILL_UNIFORMS, FILL_GROUP = 8, 12, 15, 64
TOP_FUNCTION = re.compile(r'^[ \t]*(?!layout\b|struct\b|uniform\b|const\b)\w+\s+(\w+)\s*\([^;{}()]*\)\s*([;{])', re.M)
TOP_BLOCK = re.compile(r'layout\s*\([^)]*\)\s*(?:\w+\s+)*?(?:uniform|buffer)\s+\w+\s*\{([^}]*)\}\s*(\w*)\s*;', re.S)


def prune(src):
    """The source without the functions main() never reaches and without the storage blocks nothing left reads."""
    parts, at = [], 0   # (name or None, text)
    for m in iter(lambda: TOP_FUNCTION.search(src, at), None):
        end = m.end()
        if m.group(2) == '{':
            depth = 1
            while depth:
                depth += {'{': 1, '}': -1}.get(src[end], 0)
                end += 1
        parts += [(None, src[at:m.start()]), (m.group(1), src[m.start():end])]
        at = end
    parts.append((None, src[at:]))
    words = lambda text: set(re.findall(r'[A-Za-z_]\w*', text))
    names = {n for n, _ in parts if n}
    reached, todo = set(), ['main']
    while todo:
        name = todo.pop()
        if name in reached:
            continue
        reached.add(name)
        for n, text in parts:
            if n == name:
                todo += words(text) & names
    src = ''.join(text for n, text in parts if n is None or n in reached)

    def block(m):
        rest = src[:m.start()] + src[m.end():]
        members = [m.group(2)] if m.group(2) else re.findall(r'(\w+)\s*(?:\[[^\]]*\])?\s*;', m.group(1))
        return m.group(0) if words(rest) & set(members) else ''
    return TOP_BLOCK.sub(block, src)


def vertex_to_compute(key, src):
    """A vertex stage's source as a compute stage: its inputs fetched from the vertex buffer (the layer passes each
    attribute's place), gl_VertexID counted from the draw's first vertex, its outputs plain variables. wrap: what comes
    after the multiply-adds are written out."""
    load = []
    for loc, kind, name in VERT_INPUT.findall(src):
        if name == 'drawIndex':
            load.append('    drawIndex = caneDraw;')
            continue
        n = int(kind[-1]) if kind[-1] in '234' else 1
        if kind.startswith(('mat', 'ivec')) or kind == 'int':
            fail(f'{key}: vertex input {name} ({kind}) in a compute stage')
        words = [f'caneVertexWords[at + caneAttrib[{int(loc)}] + {i}u]' for i in range(n)]
        if not kind.startswith('u'):
            words = [f'uintBitsToFloat({w})' for w in words]
        load.append(f'    {name} = {kind}({", ".join(words)});')
    src = re.sub(r'layout\s*\(\s*location\s*=\s*\d+\s*\)\s*(?:flat\s+)?(?:in|out)\s+(\w+)\s+(\w+)\s*;', r'\1 \2;', src)
    src = re.sub(r'\bgl_VertexID\b', 'caneVertexID', src)
    src = prune(src)
    decl = (f'layout(std430, binding = {FILL_VERTICES}) restrict readonly buffer CaneVertices {{ uint caneVertexWords[]; }};\n'
            f'layout(std430, binding = {FILL_PARAMS}) restrict readonly buffer CaneFill {{ int caneFirst; uint caneCount; uint caneDraw; '
            'uint caneStride; uint caneAttrib[8]; };\nint caneVertexID;\n')
    first = TOP_FUNCTION.search(src)
    wrap = ('void main()\n{\n    uint i = gl_GlobalInvocationID.x;\n    if (i >= caneCount)\n        return;\n'
            '    caneVertexID = caneFirst + int(i);\n    uint at = uint(caneVertexID) * caneStride;\n' + '\n'.join(load) +
            '\n    caneVertexMain();\n}\n')
    return src[:first.start()] + decl + src[first.start():], wrap


def build_program(root, key, files, defines, directory, out_dir, glslang, gl_clip=False):
    embedded = atmosphere_sources(root / directory) if key == 'atmosphere' else {}

    def source(name):
        return embedded[name] if name in embedded else (root / directory / name).read_text(encoding='utf-8-sig')

    sources = {}
    stage_defines = dict(defines, VULKAN='1')
    for stage, name in zip(STAGES, files):
        if name is None:
            continue
        text = source(name)
        sources[stage] = sw.preprocess(sw.strip_comments(text), stage_defines)
    structs = {}
    for src in sources.values():
        structs.update(sw.parse_structs(src))
    # (the names with a matrix type: variables, parameters, uniforms, storage arrays)
    mats = set()
    for src in sources.values():
        mats.update(re.findall(r'\bmat[234]\s+(\w+)', src))

    fields, samplers, stage_uniforms, stage_samplers = {}, {}, {}, {}
    for stage, src in sources.items():
        stage_uniforms[stage] = set()
        stage_samplers[stage] = set()
        for kind, name, count in sw.UNIFORM.findall(src):
            if kind.startswith('sampler'):
                if kind not in SAMPLER_CTOR:
                    fail(f'{key}: unsupported sampler type {kind}')
                entry = samplers.setdefault(name, {'type': kind, 'binding': len(samplers), 'stages': 0})
                if entry['type'] != kind:
                    fail(f'{key}: sampler {name} differs between stages')
                entry['stages'] |= 1 << STAGES.index(stage)
                stage_samplers[stage].add(name)
                continue
            n = int(count) if count else 1
            if name in fields and fields[name] != (kind, n):
                fail(f'{key}: uniform {name} differs between stages')
            fields[name] = (kind, n)
            stage_uniforms[stage].add(name)
    # the samplers' index pairs first (8 bytes each), then the constants (std140, from a 16-byte boundary)
    base = sw.align(8 * len(samplers), 16)
    members, rows = [], []
    offset = 0
    for name, (kind, n) in fields.items():
        a, size, stride, sub = sw.std140(kind, structs)
        if n > 1:
            if sub is not None:
                fail(f'{key}: array of struct uniform {name}')
            a, size = 16, stride * n
        offset = sw.align(offset, a)
        members.append({'name': name, 'type': kind, 'offset': base + offset, 'count': n})
        if sub is None:
            rows.append({'name': name, 'type': kind, 'offset': base + offset, 'size': size, 'count': n,
                         'stride': stride if n > 1 else size})
        else:
            for fname, fkind, foff, fsize, fcount, fstride in sub:
                rows.append({'name': f'{name}.{fname}', 'type': fkind, 'offset': base + offset + foff, 'size': fsize,
                             'count': fcount, 'stride': fstride})
        offset += size
    push_size = base + sw.align(offset, 16) if fields else base
    if key == 'atmosphere' and push_size > 2048:
        fail(f'{key}: {push_size} bytes exceed the Vulkan uniform buffer limit')

    # stage interface locations (switch_shaders.py's rule: the GLSL's own first, the rest matched by name)
    occupied, locations = set(), {}
    for stage, src in sources.items():
        for m in sw.INTERFACE.finditer(src):
            if m.group('loc') is None or (stage == 'vert' and m.group('dir') == 'in') or (stage == 'frag' and m.group('dir') == 'out'):
                continue
            n = sw.slots(m.group('type'), 1 if stage == 'geom' else sw.array_count(m.group('array')), structs)
            loc = int(m.group('loc'))
            locations.setdefault(m.group('name'), loc)
            occupied.update(range(loc, loc + n))

    def allocate(n):
        loc = 0
        while any(l in occupied for l in range(loc, loc + n)):
            loc += 1
        occupied.update(range(loc, loc + n))
        return loc

    inputs = {}
    if 'vert' in sources:
        for loc, kind, _ in VERT_INPUT.findall(sources['vert']):
            inputs[int(loc)] = input_kind(kind)

    specialize = key.startswith('glob')
    spec_used = set()

    def stage_text(stage, src, mv):
        if re.search(r'\bgl_InstanceID\b', src):
            fail(f'{key}.{stage}: gl_InstanceID (Vulkan counts the base instance in) is not handled')
        src = re.sub(r'\bgl_VertexID\b', 'gl_VertexIndex', src)
        src = gl_arithmetic(src, structs, mats)
        src = sw.UNIFORM.sub('', src)
        if mv is not None:
            # (two views: the eye's values from CaneViews; the uniforms stay in the push block, unread)
            for n, v in mv.items():
                src = re.sub(r'\b' + n + r'\b', v, src)
            if stage == 'frag':
                src = MV_FETCH.sub(r'texelFetch(\1, ivec2(gl_FragCoord.xy) + ivec2(caneViewFetch.x * int(gl_ViewIndex), 0)', src)
            if 'caneView' in src:
                src = MV_BLOCK + src

        def interface(m):
            direction, kind, name, array = m.group('dir'), m.group('type'), m.group('name'), m.group('array') or ''
            qual = m.group('qual') or ''
            if m.group('loc') is not None:
                loc = int(m.group('loc'))
            elif stage == 'vert' and direction == 'in':
                fail(f'{key}: vertex input {name} has no location')
            elif stage == 'frag' and direction == 'out':
                loc = 0
            else:
                if name not in locations:
                    if direction == 'in':
                        fail(f'{key}: {stage} input {name} is written by no earlier stage')
                    locations[name] = allocate(sw.slots(kind, 1 if stage == 'geom' else sw.array_count(array), structs))
                loc = locations[name]
            return f'{m.group("lead")}layout(location = {loc}) {qual}{direction} {kind} {name}{array};'
        src = sw.INTERFACE.sub(interface, src)

        # storage blocks into set 1 (their bindings kept)
        storage = 0

        def block(m):
            nonlocal storage
            qualifiers, access, kind, name = m.group(1), m.group(2) or '', m.group(3), m.group(4)
            binding = re.search(r'\bbinding\s*=\s*(\d+)', qualifiers)
            if not binding:
                fail(f'{key}.{stage}: block {name} has no binding')
            slot = int(binding.group(1))
            if kind != 'buffer':
                # (a std140 uniform block: a read-only storage block at UBO_SLOT + its binding, same layout)
                slot += UBO_SLOT
                qualifiers = re.sub(r'\bbinding\s*=\s*\d+', f'binding = {slot}', qualifiers)
                if not re.search(r'\bstd140\b', qualifiers):
                    fail(f'{key}.{stage}: uniform block {name} is not std140')
                if re.search(r'\bbinding\s*=\s*' + str(slot) + r'\b', ''.join(m2.group(1) for m2 in sw.BLOCK.finditer(src) if m2.group(3) == 'buffer')):
                    fail(f'{key}.{stage}: uniform block {name}: storage binding {slot} is taken')
                access, kind = 'readonly ', 'buffer'
            if slot >= 16:
                fail(f'{key}.{stage}: storage block {name} binding {slot} above 15')
            storage |= 1 << slot
            return f'layout({qualifiers}, set = {SET_BUFFERS}) {access}{kind} {name} {{'
        src = sw.BLOCK.sub(block, src)

        uses_samplers = bool(stage_samplers[stage]) or 'BINDLESS' in defines
        decl = []
        if uses_samplers:
            decl += [f'layout(set = {SET_TEXTURES}, binding = 0) uniform texture2D caneTex2D[];',
                     f'layout(set = {SET_TEXTURES}, binding = 1) uniform sampler caneSamplers[];',
                     f'layout(set = {SET_TEXTURES}, binding = 2) uniform texture2DArray caneTexArray[];']
        block_members = []
        for name, s in samplers.items():
            if name in stage_samplers[stage]:
                block_members.append(f'    layout(offset = {8 * s["binding"]}) uvec2 caneTex_{s["binding"]};')
        spec_here = [f for f in members if f['name'] in stage_uniforms[stage] and specialize and f['name'] in SPEC and f['count'] == 1]
        for f in members:
            if f['name'] in stage_uniforms[stage]:
                suffix = f'[{f["count"]}]' if f['count'] > 1 else ''
                member = ('caneU_' if f in spec_here else '') + f['name']
                block_members.append(f'    layout(offset = {f["offset"]}) {f["type"]} {member}{suffix};')
        if block_members:
            decl += ['layout(push_constant, std140) uniform CanePush', '{'] + block_members + ['};']
        for name, s in samplers.items():
            if name in stage_samplers[stage]:
                array, _ = SAMPLER_CTOR[s['type']]
                b = s['binding']
                decl.append(f'#define {name} {s["type"]}({array}[caneTex_{b}.x], caneSamplers[caneTex_{b}.y])')
        if 'BINDLESS' in defines:
            # Keep both slot indices non-uniform. The sampled image operand itself also
            # needs NonUniform when a merged draw uses different texture/sampler pairs.
            src = re.sub(r'\bsampler2D\(\s*(\w+)\s*\)',
                         r'nonuniformEXT(sampler2D(caneTex2D[nonuniformEXT(\1.x)], caneSamplers[nonuniformEXT(\1.y)]))', src)
        if 'CANE_FETCH' in defines and stage == 'frag':
            decl.append(f'layout(input_attachment_index = 0, set = {SET_BUFFERS}, binding = 16) uniform subpassInput caneFbFetch;')
        if spec_here:
            decl.append('layout(constant_id = 0) const uint caneSpecMask = 0u;')
            for f in spec_here:
                i = SPEC.index(f['name'])
                zero = '0.0' if f['type'] == 'float' else '0u' if f['type'] == 'uint' else '0'
                decl.append(f'layout(constant_id = {i + 1}) const {f["type"]} caneS_{f["name"]} = {zero};')
                decl.append(f'{f["type"]} {f["name"]};')
            spec_used.update(SPEC.index(f['name']) for f in spec_here)
        decl.append(glsl_fuse.fma_helpers() + HELPERS + (HELPER_MAT2 if re.search(r'\bmat2\b', src) else ''))
        if decl:
            func = re.search(r'^[ \t]*(?:void|bool|float|int|uint|vec[234]|ivec[234]|uvec[234]|mat[34]|\w+)\s+\w+\s*\([^;{]*\)\s*\{',
                             src, re.M)
            if not func:
                fail(f'{key}.{stage}: no function to place the declarations before')
            src = src[:func.start()] + '\n'.join(decl) + '\n' + src[func.start():]

        if spec_here:
            sets = ''.join(f'    {f["name"]} = (caneSpecMask & {1 << SPEC.index(f["name"])}u) != 0u ? caneS_{f["name"]} : caneU_{f["name"]};\n'
                           for f in spec_here)
            m = re.search(r'\bvoid\s+main\s*\(\s*(?:void)?\s*\)\s*\{[ \t]*\n?', src)
            if not m:
                fail(f'{key}.{stage}: no main() for the specialization constants')
            src = src[:m.end()] + sets + src[m.end():]
        if stage in ('vert', 'geom', 'comp') and not NOFUSE:
            src = glsl_fuse.fuse_source(src)   # (the OpenGL compiler's fused multiply-adds: cmake/glsl_fuse.py)
        if gl_clip and stage == 'vert':
            if 'geom' in sources:
                fail(f'{key}: gl_clip_range handles programs without a geometry stage only')
            src = gl_clip_range(src)
        if stage == 'comp':
            src = f'layout(local_size_x = {FILL_GROUP}) in;\n' + re.sub(r'\bvoid\s+main\s*\(', 'void caneVertexMain(', src) + '\n' + comp_wrap
        header = '#version 460\n#extension GL_EXT_nonuniform_qualifier : require\n'
        if 'CANE_FP16' in defines and stage == 'frag':
            header += '#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require\n'
        if mv is not None:
            header += '#extension GL_EXT_multiview : require\n'
        return header + src, storage

    def view_source(stage, name):
        """The stage's two-view source (None: the same as the one view's): preprocessed with CANE_MULTIVIEW, the eye's
        values from CaneViews."""
        text = source(name)
        src = sw.preprocess(sw.strip_comments(text), dict(stage_defines, CANE_MULTIVIEW='1'))
        changed = src != sources[stage]
        if sorted(sw.UNIFORM.findall(src)) != sorted(sw.UNIFORM.findall(sources[stage])):
            fail(f'{key}.{stage}: CANE_MULTIVIEW changes the uniforms (the push block must stay the same)')
        names = set(sw.UNIFORM.findall(src))
        subst = {n: v for n, v in dict(MV_UNIFORMS, **MV_PROGRAM.get(name, {})).items() if any(u[1] == n for u in names)}
        if subst or (stage == 'frag' and MV_FETCH.search(src)):
            changed = True
        if not changed:
            return None, subst
        return src, subst

    def compile_stage(stage, text, suffix):
        glsl = out_dir / f'{key}{suffix}.{stage}.glsl'
        binary = out_dir / f'{key}{suffix}.{stage}.spv'
        glsl.write_text(text, encoding='utf-8')
        proc = subprocess.run([str(glslang), '-V', '--target-env', 'vulkan1.1', '--quiet', '-S', stage, '-o', str(binary),
                               str(glsl)], capture_output=True, text=True)
        if proc.returncode != 0:
            sys.stderr.write(proc.stdout + proc.stderr)
            fail(f'glslangValidator failed on {glsl}')
        data = binary.read_bytes()
        if len(data) < 20 or len(data) % 4 or data[:4] != b'\x03\x02\x23\x07':
            fail(f'invalid SPIR-V output: {binary}')
        return data

    # the compute stage made from the vertex stage's source (CACHE_FILL)
    comp_wrap, comp = '', None
    if key in CACHE_FILL:
        src = sw.preprocess(sw.strip_comments(source(files[0])), dict(VULKAN='1', **{CACHE_FILL[key]: '1'}))
        if sw.UNIFORM.findall(src) != sw.UNIFORM.findall(sources['vert']):
            fail(f'{key}: {CACHE_FILL[key]} changes the uniforms (the block must stay the same)')
        src, comp_wrap = vertex_to_compute(key, src)
        stage_uniforms['comp'], stage_samplers['comp'] = stage_uniforms['vert'], set()
        text, storage = stage_text('comp', src, None)
        text = text.replace('layout(push_constant, std140) uniform CanePush',
                            f'layout(set = {SET_BUFFERS}, binding = {FILL_UNIFORMS}, std140) restrict readonly buffer CanePush')
        text = re.sub(rf'\bset = {SET_BUFFERS}\b', 'set = 0', text)   # (its only set)
        comp = {'data': compile_stage('comp', text, ''), 'storage': storage | 1 << FILL_UNIFORMS}

    result = {}
    for stage, name in zip(STAGES, files):
        if stage not in sources:
            continue
        text, storage = stage_text(stage, sources[stage], None)

        def compile_text(text, suffix):
            return compile_stage(stage, text, suffix)
        result[stage] = {'data': compile_text(text, ''), 'storage': storage, 'ubo': None, 'mv': None, 'storage_mv': storage}
        if push_size > PUSH_MINIMUM:
            push_decl = 'layout(push_constant, std140) uniform CanePush'
            ubo_text = text.replace(push_decl, f'layout(set = {SET_UNIFORMS}, binding = 0, std140) uniform CanePush')
            result[stage]['ubo'] = compile_text(ubo_text, '_ubo')
        mv_src, subst = view_source(stage, name)
        if mv_src is not None:
            mv_text, mv_storage = stage_text(stage, mv_src, subst)
            result[stage]['mv'] = compile_text(mv_text, '_mv')
            result[stage]['storage_mv'] = mv_storage

    sampler_list = sorted(samplers.items(), key=lambda kv: kv[1]['binding'])
    return {'key': key, 'files': files, 'defines': defines, 'rows': rows, 'push_size': push_size,
            'samplers': sampler_list, 'stages': result, 'inputs': inputs, 'comp': comp,
            'spec_mask': sum(1 << i for i in spec_used)}


def c_words(name, data):
    words = [int.from_bytes(data[i:i + 4], 'little') for i in range(0, len(data), 4)]
    lines = [f'const uint32_t {name}[] = {{']
    for i in range(0, len(words), 12):
        lines.append(','.join(f'0x{w:08x}u' for w in words[i:i + 12]) + ',')
    lines.append('};')
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--glslang', type=Path, required=True)
    parser.add_argument('--game', default=SLY2, help='the game folder whose GLSL sources are compiled (default Sly2-Release)')
    parser.add_argument('--shader-pair', nargs=2, action='append', metavar=('VERTEX', 'FRAGMENT'),
                        help='compile explicit pairs from --game alongside the renderer’s built-in programs')
    args = parser.parse_args()

    work = args.output / 'vk_shaders'
    work.mkdir(parents=True, exist_ok=True)
    gl_clip_programs = set()   # (the programs written for OpenGL's clip range: gl_clip_range)
    if args.shader_pair:
        table = [(f'custom_{i}', vert, None, frag, {}, args.game)
                 for i, (vert, frag) in enumerate(args.shader_pair)]
        table += [p for p in PROGRAMS if p[5] == NATIVE]
    elif args.game.replace('\\', '/') == AGL_SHADER_DIR:
        # (Bentley's Hackpack: its families and the layer's own programs)
        table = [(k, v, g, f, d, args.game if dr == BENTLEY else dr) for k, v, g, f, d, dr in BENTLEY_PROGRAMS
                 if (args.source / args.game / v).exists() and (args.source / args.game / f).exists()] + \
                [p for p in PROGRAMS if p[5] == NATIVE]
    elif args.game.replace('\\', '/').endswith('Sly1-Release') and args.game != SLY2:
        # (Sly 1: its own programs and the layer's)
        table = [(k, v, g, f, d, args.game if dr == SLY1 else dr) for k, v, g, f, d, dr in SLY1_PROGRAMS] + \
                [p for p in PROGRAMS if p[5] == NATIVE]
        gl_clip_programs = {p[0] for p in SLY1_PROGRAMS if p[5] == SLY1}
    else:
        table = [(k, v, g, f, d, args.game if dr in (SLY2, SLY2_ONLY) else SLY2 if dr == SLY2_SHARED else dr) for k, v, g, f, d, dr in PROGRAMS
                 if dr != SLY2_ONLY or args.game == SLY2]
        if args.game == 'Sly3-Release':
            table += material_programs(table)
            table.append(('shader_api', 'shader_api.vert', None, 'shader_api.frag', {}, args.game))
            table.append(('atmosphere', 'atmosphere.vert', None, 'atmosphere.frag', {}, args.game))
            table.append(('brightness', 'shader_api.vert', None, 'brightness.frag', {}, args.game))
    programs = [build_program(args.source, key, (vert, geom, frag), defines, directory, work, args.glslang,
                              key in gl_clip_programs)
                for key, vert, geom, frag, defines, directory in table]

    c = ['// Generated by cmake/vulkan_shaders.py from the GLSL sources: do not edit.',
         '#include "vk_shaders.h"', 'namespace CaneVk::Shaders {', 'namespace {']
    entries = []
    for p in programs:
        key = p['key']
        blobs, ubo_blobs, mv_blobs = [], [], []
        for stage in STAGES:
            if stage in p['stages'] and p['stages'][stage]['mv']:
                c.extend(c_words(f'{key}_{stage}_mv', p['stages'][stage]['mv']))
                mv_blobs.append((f'{key}_{stage}_mv', f'sizeof({key}_{stage}_mv)'))
            else:
                mv_blobs.append(('nullptr', '0'))
            if stage in p['stages']:
                c.extend(c_words(f'{key}_{stage}', p['stages'][stage]['data']))
                blobs.append((f'{key}_{stage}', f'sizeof({key}_{stage})'))
            else:
                blobs.append(('nullptr', '0'))
            if stage in p['stages'] and p['stages'][stage]['ubo']:
                c.extend(c_words(f'{key}_{stage}_ubo', p['stages'][stage]['ubo']))
                ubo_blobs.append((f'{key}_{stage}_ubo', f'sizeof({key}_{stage}_ubo)'))
            else:
                ubo_blobs.append(('nullptr', '0'))
        comp = ''
        if p['comp']:
            c.extend(c_words(f'{key}_comp', p['comp']['data']))
            comp = f', {key}_comp, sizeof({key}_comp), {p["comp"]["storage"]}'
        rows = [f'    {{"{f["name"]}", {f["offset"]}, {f["size"]}, {f["count"]}, {f["stride"]}, {sw.TYPE_CODES[f["type"]]}, 0, 0}},'
                for f in p['rows']]
        rows += [f'    {{"{name}", {8 * s["binding"]}, 8, 1, 8, {sw.TYPE_CODES[s["type"]]}, {s["binding"]}, {s["stages"]}}},'
                 for name, s in p['samplers']]
        uniforms = 'nullptr'
        if rows:
            c.append(f'const Uniform {key}_uniforms[] = {{')
            c.extend(rows)
            c.append('};')
            uniforms = f'{key}_uniforms'
        storage = ', '.join(str(p['stages'][s]['storage']) if s in p['stages'] else '0' for s in STAGES)
        storage_mv = ', '.join(str(p['stages'][s]['storage_mv']) if s in p['stages'] else '0' for s in STAGES)
        input_mask = sum(1 << loc for loc in p['inputs'])
        input_kinds = sum(kind << (2 * loc) for loc, kind in p['inputs'].items())
        defines = ';'.join(f'{k}={v}' for k, v in sorted(p['defines'].items()))
        vert, geom, frag = p['files']
        geom_c = f'"{geom}"' if geom else 'nullptr'
        entries.append(f'    {{"{p["key"]}", "{vert}", {geom_c}, "{frag}", "{defines}", '
                       f'{{{", ".join(b[0] for b in blobs)}}}, {{{", ".join(b[1] for b in blobs)}}}, '
                       f'{uniforms}, {len(rows)}, {p["push_size"]}, {{{storage}}}, {len(p["samplers"])}, '
                       f'{input_mask}u, {input_kinds}u, '
                       f'{{{", ".join(b[0] for b in ubo_blobs)}}}, {{{", ".join(b[1] for b in ubo_blobs)}}}, '
                       f'{{{", ".join(b[0] for b in mv_blobs)}}}, {{{", ".join(b[1] for b in mv_blobs)}}}, {{{storage_mv}}}, '
                       f'{p["spec_mask"]}u{comp}}},')
    c.append('}  // namespace')
    c.append('const Program programs[] = {')
    c.extend(entries)
    c.append('};')
    c.append('const size_t programCount = sizeof(programs) / sizeof(programs[0]);')
    c.append('}')
    text = '\n'.join(c) + '\n'
    out = args.output / 'vk_shaders.cpp'
    if not out.exists() or out.read_text(encoding='utf-8') != text:
        out.write_text(text, encoding='utf-8')


if __name__ == '__main__':
    main()
