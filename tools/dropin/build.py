"""python build.py GLSLANG OUT_DLL [--bare | --blend] [--val SPIRV_VAL] [--define NAME=VALUE ...]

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
    """The engine's own drawing (mid.comp) with its inputs taken from the slot."""
    text = (MOTION / 'mid.comp').read_text('utf-8')
    text = text[text.index('mediump float most('):text.index('void main() {')]
    text = once(text, ('vec2 fp = pos * pc.f[0].xy;\n    vec4 at = textureLod(T2, fp, 0.0);\n    vec2 d = at.xy * pc.f[0].zw,', 'vec4 m = fieldAt(pos);\n    vec2 d = m.xy * S / flow,'),
                ('textureLod(T3, fp, 0.0)', 'howAt(pos, ua, ub, m)'),
                ('if (how.w > 0.75) return textureLod(T0, pos, 0.0).rgb;', 'if (how.w > 0.75) return T > 0.5 ? textureLod(T1, pos, 0.0).rgb : textureLod(T0, pos, 0.0).rgb;'))
    return '''#define T0 sampler2D(I0, S1)
#define T1 sampler2D(I1, S1)
#define T U.timestamp
layout(local_size_x = 16, local_size_y = 16) in;
GLOBAL vec2 flow;   // size of the picture the motion was searched in
GLOBAL vec4 frame;  // steps done, cut, mean costs
vec4 part(texture2D t, vec2 at, ivec2 n) { return textureLod(sampler2D(t, S1), clamp(at, vec2(0.5), vec2(n) - 0.5) / vec2(textureSize(t, 0)), 0.0); }
vec4 fieldAt(vec2 p) { return part(I2, p * flow / (4.0 * S), gridOf(textureSize(I2, 0), S)); }
float fixedAt(vec2 p) { return part(I3, p * flow / (4.0 * S), gridOf(textureSize(I3, 0), S)).x; }
// as in motion/shaders/mix.comp, for a pixel
mediump vec4 howAt(vec2 pos, vec2 ua, vec2 ub, vec4 m) {
    float a = 1.0 - fixedAt(ua), b = 1.0 - fixedAt(ub);
    a = a * a + 0.01;
    b = b * b + 0.01;
#ifndef HUD
    return vec4(clamp((m.z - 0.4 * m.w) / (0.4 * m.w + 1e-3), 0.0, 1.0), 0.0, 0.5, frame.y > 0.5 ? 1.0 : 0.0);
#endif
    bool caption = pos.y > 0.64 && m.z > 0.32 * m.w && texelFetch(I4, min(ivec2(pos * flow / (4.0 * TILE)), gridOf(textureSize(I4, 0), TILE) - 1), 0).x > 0.05;
    return vec4(clamp((m.z - 0.4 * m.w) / (0.4 * m.w + 1e-3), 0.0, 1.0), fixedAt(pos), a / (a + b), frame.y > 0.5 ? 1.0 : caption ? 0.5 : 0.0);
}
''' + text + '''
void main() {
    ivec2 g = ivec2(gl_GlobalInvocationID.xy), size = imageSize(O0);
    if (any(greaterThanEqual(g, size))) return;
    float scale = U.inverse_scale >= 1.0 ? 1.0 / U.inverse_scale : U.inverse_scale;  // one program hands over the scale itself
    flow = max(floor(vec2(size) * scale + 0.001), vec2(1.0));
    frame = texelFetch(I2, textureSize(I2, 0) - 1, 0);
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
    empty = name in EMPTY or blend and name != 'generate'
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
    ap.add_argument('--bare', action='store_true', help='without the protection of HUD and captions, to compare with')
    ap.add_argument('--blend', action='store_true')
    ap.add_argument('--val')
    ap.add_argument('--no-dxbc', action='store_true')
    ap.add_argument('--define', action='append', default=[])
    a = ap.parse_args()
    a.out.write_bytes(build(a.glslang, not a.bare, a.blend, a.val, a.define, not a.no_dxbc))
    print(a.out, a.out.stat().st_size, 'bytes')
