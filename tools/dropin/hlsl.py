"""The shaders as DXBC (shader model 5), for programs that translate it themselves: GLSL to HLSL by a few rules that fit our own
sources, then the compiler that comes with Windows (d3dcompiler_47.dll)."""
import ctypes as C
from functools import lru_cache
from math import sin
import re
import struct

PRELUDE = '''
#define GLOBAL static
#define mediump
#define highp
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define ivec3 int3
#define ivec4 int4
#define uvec2 uint2
#define uvec4 uint4
#define mix lerp
#define fract frac
#define shared groupshared
#define lessThan(a, b) ((a) < (b))
#define greaterThan(a, b) ((a) > (b))
#define greaterThanEqual(a, b) ((a) >= (b))
#define equal(a, b) ((a) == (b))
#define texelFetch(t, p, l) t.Load(int3(p, l))
#define imageLoad(o, p) o[p]
#define imageStore(o, p, v) o[p] = v
int2 textureSize(Texture2D<float4> t, int l) { uint w, h; t.GetDimensions(w, h); return int2(w, h); }
int2 imageSize(RWTexture2D<float4> t) { uint w, h; t.GetDimensions(w, h); return int2(w, h); }
'''


def header(bindings, called):
    lines, n = [], {'S': 0, 'I': 0, 'O': 0}
    for kind, name in zip(bindings, called):
        if kind == 'U':
            lines.append('struct Settings { uint2 input_offset; uint first_iter, first_iter_s, color, hdr; float inverse_scale, timestamp, ui; };\n'
                         'cbuffer Constants : register(b0) { Settings U; }')
            continue
        k = kind[0]
        lines.append({'S': 'SamplerState', 'I': 'Texture2D<float4>', 'O': 'RWTexture2D<float4>'}[k] + f' {name} : register({dict(S="s", I="t", O="u")[k]}{n[k]});')
        n[k] += 1
    return '\n'.join(lines)


def closing(text, at):
    """Index of the bracket that closes the one at `at`, and the commas between."""
    depth, commas = 0, []
    for i in range(at, len(text)):
        depth += (text[i] in '([{') - (text[i] in ')]}')
        if depth == 0: return i, commas
        if depth == 1 and text[i] == ',': commas.append(i)
    raise ValueError(text[at:at + 80])


def translate(body):
    body = re.sub(r'//.*', '', body).replace('barrier()', 'GroupMemoryBarrierWithGroupSync()')
    at = 0
    while m := re.compile(r'\b([iu]?vec[234]|int|uint|float)\(').search(body, at):  # one argument: a cast, which also repeats a number
        end, commas = closing(body, m.end() - 1)
        at = m.end()
        if not commas:
            body = f'{body[:m.start()]}(({m[1]})({body[m.end():end]})){body[end + 1:]}'
            at = m.start() + len(m[1]) + 4
    body = re.sub(r'#define (T\d) sampler2D\((\w+), (\w+)\)', r'#define \1_t \2\n#define \1_s \3', body)
    while m := re.search(r'\btextureLod\(', body):
        end, commas = closing(body, m.end() - 1)
        what, where, level = body[m.end():commas[0]].strip(), body[commas[0] + 1:commas[1]], body[commas[1] + 1:end]
        pair = re.fullmatch(r'sampler2D\((\w+), (\w+)\)', what)
        t, s = pair.groups() if pair else (what + '_t', what + '_s')
        body = f'{body[:m.start()]}{t}.SampleLevel({s}, {where}, {level}){body[end + 1:]}'
    body = re.sub(r'= [iu]?vec[234]\[\]\((.*?)\);', r'= {\1};', body, flags=re.S)  # a list of constants
    body = re.sub(r'\btextureGather\(sampler2D\((\w+), (\w+)\), ', r'\1.GatherRed(\2, ', body)  # both name the four in the same order
    body = re.sub(r'\btexture2D (\w+)', r'Texture2D<float4> \1', body)
    body = re.sub(r'^const ', 'static const ', body, flags=re.M)
    group = re.search(r'layout\(local_size_x = (\d+), local_size_y = (\d+)\) in;', body)
    body = body.replace(group[0], '')
    return body.replace('void main() {', f'[numthreads({group[1]}, {group[2]}, 1)]\nvoid main(uint3 gl_GlobalInvocationID : SV_DispatchThreadID, uint3 gl_WorkGroupID : SV_GroupID,\n'
                        '          uint3 gl_LocalInvocationID : SV_GroupThreadID, uint gl_LocalInvocationIndex : SV_GroupIndex) {')


@lru_cache(None)
def compiler():
    return C.WinDLL('d3dcompiler_47.dll')


def take(blob):
    """The bytes of an ID3DBlob, which is then released."""
    if not blob: return b''
    table = C.cast(C.cast(blob, C.POINTER(C.c_void_p))[0], C.POINTER(C.c_void_p))
    call = lambda i, result: C.WINFUNCTYPE(result, C.c_void_p)(table[i])(blob)
    data = C.string_at(call(3, C.c_void_p), call(4, C.c_size_t))
    call(2, C.c_ulong)
    return data


def complete(code, bindings):
    """Declares the bindings the compiler dropped, in the order b, s, t, u: the reader numbers the ones it finds."""
    offsets = struct.unpack_from(f'<{struct.unpack_from("<I", code, 28)[0]}I', code, 32)
    parts = [(code[o:o + 4], code[o + 8:o + 8 + struct.unpack_from('<I', code, o + 4)[0]]) for o in offsets]
    counts = {k: sum(b[0] == k for b in bindings) for k in 'USIO'}
    out = []
    for tag, data in parts:
        if tag not in (b'SHEX', b'SHDR'):
            if tag in (b'ISGN', b'OSGN'): out.append((tag, data))
            continue
        w = struct.unpack(f'<{len(data) // 4}I', data)
        at, others, body, found = 2, [], [], {}
        while at < len(w):
            op, n = w[at] & 0x7ff, w[at] >> 24 & 0x7f
            if op == 53: n = w[at + 1]  # custom data
            ins, at = w[at:at + n], at + n
            kind = {89: 'U', 90: 'S', 88: 'I', 156: 'O'}.get(op)
            if kind: found[kind, ins[2]] = ins
            elif 88 <= op <= 106 or 143 <= op <= 162: others.append(ins)
            else: body.append(ins)
        # constant buffer of three rows; sampler; Texture2D<float4>; RWTexture2D<float4>
        make = {'U': lambda i: (0x04000059, 0x00208E46, i, 3), 'S': lambda i: (0x0300005A, 0x00106000, i),
                'I': lambda i: (0x04001858, 0x00107000, i, 0x5555), 'O': lambda i: (0x0400189C, 0x0011E000, i, 0x5555)}
        assert set(found) <= {(k, i) for k, n in counts.items() for i in range(n)}, found
        declared = [found.get((k, i)) or make[k](i) for k in 'USIO' for i in range(counts[k])]
        first = [o for o in others if o[0] & 0x7ff == 106]
        words = [x for ins in first + declared + [o for o in others if o not in first] + body for x in ins]
        out.append((tag, struct.pack(f'<{len(words) + 2}I', w[0], len(words) + 2, *words)))
    place, table, chunks = 32 + 4 * len(out), [], b''
    for tag, data in out:
        table.append(place + len(chunks))
        chunks += tag + struct.pack('<I', len(data)) + data
    total = place + len(chunks)
    rest = struct.pack(f'<III{len(table)}I', 1, total, len(table), *table) + chunks
    return b'DXBC' + checksum(rest) + rest


def checksum(data):
    """MD5 with another end: the length stands before the last piece of data."""
    bits, tail = 8 * len(data), len(data) % 64
    head, last, size = data[:len(data) - tail], data[len(data) - tail:] + b'\x80', (struct.pack('<I', 8 * len(data)), struct.pack('<I', bits >> 2 | 1))
    if tail >= 56: blocks = head + last.ljust(64, b'\0') + size[0] + bytes(56) + size[1]
    else: blocks = head + size[0] + last.ljust(56, b'\0') + size[1]
    full, state = 0xffffffff, [0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476]
    turns, sines = ((7, 12, 17, 22), (5, 9, 14, 20), (4, 11, 16, 23), (6, 10, 15, 21)), [int(abs(sin(i + 1)) * 2 ** 32) for i in range(64)]
    for at in range(0, len(blocks), 64):
        w = struct.unpack_from('<16I', blocks, at)
        a, b, c, d = state
        for i in range(64):
            f, g = ((b & c | ~b & d, i), (d & b | ~d & c, 5 * i + 1), (b ^ c ^ d, 3 * i + 5), (c ^ (b | ~d & full), 7 * i))[i // 16]
            f, s = (f + a + sines[i] + w[g % 16]) & full, turns[i // 16][i % 4]
            a, d, c, b = d, c, b, (b + (f << s | f >> 32 - s)) & full
        state = [x + y & full for x, y in zip(state, (a, b, c, d))]
    return struct.pack('<4I', *state)


def compile_slot(name, quality, flags, bindings, called, body):
    text = (flags + PRELUDE + header(bindings, called) + '\n' + translate(body)).encode()
    code, errors = C.c_void_p(), C.c_void_p()
    failed = compiler().D3DCompile(text, C.c_size_t(len(text)), name.encode(), None, None, b'main', b'cs_5_0', 1 << 15, 0, C.byref(code), C.byref(errors))
    code, errors = take(code), take(errors).decode(errors='replace')
    if failed < 0 or not code: raise SystemExit(f'{name}\n{errors}')
    return complete(code, bindings)


def disassemble(code):
    out = C.c_void_p()
    if compiler().D3DDisassemble(code, C.c_size_t(len(code)), 0, None, C.byref(out)) < 0: raise ValueError('not readable')
    return take(out).decode()
