"""python build.py GLSLANG OUT_DLL [--hud | --blend] [--val SPIRV_VAL] [--define NAME=VALUE ...]

Writes a file with our own shaders that takes the place of the LSFG file in Eden, Skull RF and GameNative (docs/DROPIN.md).
It is a Windows library in form only: resources, no code. The DXBC set needs the compiler that comes with Windows; --no-dxbc
leaves it out.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct
import subprocess
import tempfile

import hlsl
from slots import EMPTY, IDS, IDS_QUALITY, OFFSET, OFFSET_DXBC, OFFSET_RF, QUALITY, SLOTS, header, names

HERE = Path(__file__).resolve().parent
MOTION = HERE.parents[1] / 'motion/shaders'
ABOUT = 'Android Frame Interpolation, own shaders for the LSFG 3.1 slots. Not Lossless Scaling. GPL-3.0-or-later.'


def once(text, *pairs):
    for a, b in pairs:
        assert text.count(a) == 1, (text.count(a), a)
        text = text.replace(a, b)
    return text


def generate():
    """The engine's own synthesis with its inputs taken from the slot."""
    text = (MOTION / 'synth.comp').read_text('utf-8')
    text = text[text.index('// A persistent edge must'):text.index('void main() {')]
    text = once(text, ('vec4 m = textureLod(T2, pos * pc.f[0].xy, 0.0);', 'vec4 m = fieldAt(pos);'),
                ('ua = pos - d, ub = pos + d;', 'ua = pos - 2.0 * U.timestamp * d, ub = pos + (2.0 - 2.0 * U.timestamp) * d;'),
                ('texelFetch(T3, ivec2(0), 0).x > 0.5) return textureLod(T0, pos, 0.0).rgb;',
                 'frame.y > 0.5) return U.timestamp > 0.5 ? textureLod(T1, pos, 0.0).rgb : textureLod(T0, pos, 0.0).rgb;'),
                ('textureLod(T3, pos * pc.f[1].xy, 0.)', 'maskAt(pos)'),
                ('textureLod(T3, pos * pc.f[0].xy, 0.0).w', 'captionAt(pos)'),
                ('if (pc.i[0].z != 0 && outsideA == outsideB) {', 'if (false) {'),
                ('textureLod(T3, ua * pc.f[1].xy, 0.0).x', '0.0'), ('textureLod(T3, ub * pc.f[1].xy, 0.0).y', '0.0'))
    text = text.replace('pc.f[3].w', '(U.timestamp >= 0.5 ? 1.0 : 0.0)')
    return '''#define T0 sampler2D(I0, S1)
#define T1 sampler2D(I1, S1)
layout(local_size_x = 16, local_size_y = 16) in;
// i and f as in motion/shaders/synth.comp; the values are the defaults of motion/mplan.py
struct Values { ivec4 i[2]; vec4 f[4]; };
GLOBAL Values pc;
GLOBAL vec2 flow;   // size of the picture the motion was searched in
GLOBAL vec4 frame;  // steps done, cut, mean costs
vec4 part(texture2D t, vec2 at, ivec2 n) { return textureLod(sampler2D(t, S1), clamp(at, vec2(0.5), vec2(n) - 0.5) / vec2(textureSize(t, 0)), 0.0); }
vec4 fieldAt(vec2 p) { return part(I2, p * flow / (4.0 * PITCH), gridOf(textureSize(I2, 0), PITCH)); }
#ifdef HUD
float captionAt(vec2 p) { return part(I4, p * flow / (4.0 * PITCH), gridOf(textureSize(I4, 0), PITCH)).x; }
#else
float captionAt(vec2 p) { return 0.0; }
#endif
vec4 maskAt(vec2 p) { return vec4(part(I3, p * flow / 12.0, cellsOf(textureSize(I3, 0))).xyz, captionAt(p)); }
''' + text + '''
void main() {
    ivec2 g = ivec2(gl_GlobalInvocationID.xy), size = imageSize(O0);
    if (any(greaterThanEqual(g, size))) return;
    float scale = U.inverse_scale >= 1.0 ? 1.0 / U.inverse_scale : U.inverse_scale;  // one program hands over the scale itself
    flow = max(floor(vec2(size) * scale + 0.001), vec2(1.0));
    frame = texelFetch(I2, textureSize(I2, 0) - 1, 0);
    pc.i[0] = ivec4(size, 0, 1);
    pc.i[1] = ivec4(1, 0, 0, 0);
    pc.f[0] = vec4(0.0, 0.0, 4.0 / flow);
    pc.f[1] = vec4(0.0, 0.0, 0.06, 0.45);
    pc.f[2] = vec4(0.4, 0.001, 0.0, 0.1);
    pc.f[3] = vec4(0.0, 2.0, 0.75, 1.0);
    imageStore(O0, g, vec4(synthesize((vec2(g) + 0.5) / vec2(size)), 1.0));
}
'''


def complete(code, kinds):
    """Every binding of the slot has to be in the module: the reader numbers the ones it finds. Adds what the compiler dropped."""
    w = list(struct.unpack(f'<{len(code) // 4}I', code))
    ops, at = [], 5
    while at < len(w):
        n = w[at] >> 16
        ops.append(w[at:at + n])
        at += n
    op = lambda o: o[0] & 0xffff
    have = {o[3] for o in ops if op(o) == 71 and o[2] == 33}
    assert have <= set(range(len(kinds))), have
    first_type = next(i for i, o in enumerate(ops) if 19 <= op(o) <= 39)
    first_function = next(i for i, o in enumerate(ops) if op(o) == 54)
    types, marks, bound = [], [], [w[3]]

    def new():
        bound[0] += 1
        return bound[0] - 1

    def make(code, *operands, shared=True):  # a type may be declared once only
        if shared:
            for o in ops[first_type:first_function] + types:
                if op(o) == code and o[2:] == list(operands): return o[1]
        id = new()
        types.append([len(operands) + 2 << 16 | code, id, *operands])
        return id

    DECORATE, STRUCT, IMAGE, SAMPLER, POINTER, VARIABLE = 71, 30, 25, 26, 32, 59
    for b in sorted(set(range(len(kinds))) - have):
        kind, storage = kinds[b], 0
        if kind == 'U':
            t, storage = make(STRUCT, make(21, 32, 0), shared=False), 2
            marks += [[3 << 16 | DECORATE, t, 2], [5 << 16 | 72, t, 0, 35, 0]]
        elif kind == 'S': t = make(SAMPLER)
        else:
            number = make(22, 32)
            t = make(IMAGE, number, 1, 0, 0, 0, 1, 0) if kind == 'I' else make(IMAGE, number, 1, 0, 0, 0, 2, {'O:rgba8': 4, 'O:rgba16f': 2}.get(kind, 0))
        pointer, v = make(POINTER, storage, t), new()
        types.append([4 << 16 | VARIABLE, pointer, v, storage])
        marks += [[4 << 16 | DECORATE, v, 34, 0], [4 << 16 | DECORATE, v, 33, b]]
        if kind == 'O:any': marks.append([3 << 16 | DECORATE, v, 25])  # never read
    marks += [o for o in ops if op(o) == 71 and o[2] == 33]
    ops = [o for o in ops if not (op(o) == 71 and o[2] == 33)]
    marks.sort(key=lambda o: o[3] if o[0] & 0xffff == DECORATE and o[2] == 33 else -1)  # readers may number them as they come
    first_type = next(i for i, o in enumerate(ops) if 19 <= op(o) <= 39)
    first_function = next(i for i, o in enumerate(ops) if op(o) == 54)
    ops = ops[:first_type] + marks + ops[first_type:first_function] + types + ops[first_function:]
    out = w[:3] + bound + w[4:5] + [x for o in ops for x in o]
    assert out[1] == 0x10000  # Skull RF takes no other version
    return struct.pack(f'<{len(out)}I', *out)


def source(name, quality, hud, blend, defines, dxbc=False):
    empty = name in EMPTY or blend and name != 'generate' or not hud and name in ('delta1', 'delta3', 'delta4', 'delta5', 'delta6', 'delta9')
    file = 'nothing' if empty else 'blend' if name == 'generate' else 'pyramid' if name == 'mipmaps' and dxbc else name
    body = generate() if name == 'generate' and not blend else (HERE / f'shaders/{file}.comp').read_text('utf-8')
    flags = ''.join(f'#define {d.replace("=", " ")}\n' for d in ['HUD'] * hud + ['PYRAMID'] * dxbc + defines)
    bindings = (QUALITY if quality else SLOTS)[(IDS_QUALITY if quality else IDS)[name]][1]
    return flags, bindings, names(name, bindings, quality), (HERE / 'shaders/common.glsl').read_text('utf-8') + body


def compile_slot(glslang, val, work, name, quality, *how):
    flags, bindings, called, body = source(name, quality, *how)
    text = '#version 450\n#extension GL_EXT_samplerless_texture_functions : require\n' + flags + header(bindings, called) + body
    src, spv = work / f'{name}{quality:d}.comp', work / f'{name}{quality:d}.spv'
    src.write_text(text, 'utf-8')
    r = subprocess.run([glslang, '-V', '--target-env', 'vulkan1.0', '-S', 'comp', '-Os', '-o', str(spv), str(src)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(name + '\n' + r.stdout + r.stderr)
    spv.write_bytes(complete(spv.read_bytes(), bindings))
    if val:
        r = subprocess.run([val, '--target-env', 'vulkan1.0', str(spv)], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(name + '\n' + r.stdout + r.stderr)
    return spv.read_bytes()


def library(resources):
    """A 64 bit PE file with one section of RT_RCDATA resources."""
    base, ids = 0x1000, sorted(resources)
    head = lambda n: struct.pack('<IIHHHH', 0, 0, 0, 0, 0, n)
    names = 24 + 16 + 8 * len(ids)
    leaves = names + 24 * len(ids)
    data = leaves + 16 * len(ids)
    out, blobs = head(1) + struct.pack('<II', 10, 0x80000000 | 24) + head(len(ids)), b''
    for k, i in enumerate(ids):
        out += struct.pack('<II', i, 0x80000000 | names + 24 * k)
    for k in range(len(ids)):
        out += head(1) + struct.pack('<II', 1033, leaves + 16 * k)
    places = {}  # the same bytes under several numbers are stored once
    for i in ids:
        code = resources[i]
        if code not in places:
            blobs += bytes(-(data + len(blobs)) % 16)
            places[code] = base + data + len(blobs)
            blobs += code
        out += struct.pack('<IIII', places[code], len(code), 0, 0)
    section = out + blobs
    raw = section + bytes(-len(section) % 512)
    virtual = (len(section) + 4095) // 4096 * 4096
    dos = b'MZ' + bytes(58) + struct.pack('<I', 0x80) + ABOUT.encode()[:64].ljust(64)
    coff = b'PE\0\0' + struct.pack('<HHIIIHH', 0x8664, 1, 0, 0, 0, 240, 0x2022)
    optional = struct.pack('<HBBIIIIIQIIHHHHHHIIIIHHQQQQII', 0x20b, 0, 0, 0, len(raw), 0, 0, 0, 0x180000000, 4096, 512, 6, 0, 0, 0, 6, 0, 0,
                           base + virtual, 512, 0, 2, 0x140, 0x100000, 4096, 0x100000, 4096, 0, 16)
    optional += b''.join(struct.pack('<II', base, len(section)) if i == 2 else bytes(8) for i in range(16))
    table = b'.rsrc\0\0\0' + struct.pack('<IIIIIIHHI', len(section), base, len(raw), 512, 0, 0, 0, 0, 0x40000040)
    return (dos + coff + optional + table).ljust(512, b'\0') + raw


def build(glslang, hud=True, blend=False, val=None, defines=(), dxbc=True):
    defines = list(defines)
    if not any(d.startswith('STROKE_GAIN') for d in defines): defines.append('STROKE_GAIN=1.0')
    every = [(name, quality) for quality in (False, True) for name in IDS]
    id_of = lambda name, quality: (IDS_QUALITY if quality else IDS)[name]
    out = {1: ABOUT.encode()}
    with tempfile.TemporaryDirectory() as td, ThreadPoolExecutor(8) as pool:
        for (name, quality), code in zip(every, pool.map(lambda x: compile_slot(glslang, val, Path(td), *x, hud, blend, defines), every)):
            out[id_of(name, quality) + OFFSET] = out[id_of(name, quality) + OFFSET_RF] = code
        if dxbc:
            for (name, quality), code in zip(every, pool.map(lambda x: hlsl.compile_slot(*x, *source(*x, hud, blend, defines, True)), every)):
                out[id_of(name, quality) + OFFSET_DXBC] = code
    return library(out)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('glslang')
    ap.add_argument('out', type=Path)
    ap.add_argument('--hud', action='store_true')
    ap.add_argument('--blend', action='store_true')
    ap.add_argument('--val')
    ap.add_argument('--no-dxbc', action='store_true')
    ap.add_argument('--define', action='append', default=[])
    a = ap.parse_args()
    a.out.write_bytes(build(a.glslang, a.hud, a.blend, a.val, a.define, not a.no_dxbc))
    print(a.out, a.out.stat().st_size, 'bytes')
