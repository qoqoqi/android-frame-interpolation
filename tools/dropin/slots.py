"""What a program that uses the LSFG 3.1 shaders binds to each of them: order, kind and format.

Read from the public GPL-3.0-or-later sources of Eden (src/video_core/renderer_vulkan/present/lsfg_*.cpp) and lsfg-vk. Only the
interface is described here; no shader of Lossless Scaling was read or copied. (quality.py can run an installed copy for a comparison.)
U uniform buffer, S sampler, I sampled image, O:<format> storage image ('any' = the format is not known here).
"""
OFFSET = 49      # Eden looks for SPIR-V at id + 49
OFFSET_RF = 98   # Skull RF at id + 98
OFFSET_DXBC = 0  # GameNative (lsfg-vk for Android) for DXBC at the id itself


def slot(u, s, i, *outputs):
    return ['U'] * u + ['S'] * s + ['I'] * i + ['O:' + f for f in outputs]


C, F = 'rgba8', 'rgba16f'
SLOTS = {
    255: ('mipmaps', slot(1, 1, 1, *['any'] * 7)),
    256: ('generate', slot(1, 2, 5, 'any')),
    290: ('alpha0', slot(0, 1, 1, C)), 291: ('alpha1', slot(0, 1, 1, C)), 292: ('alpha2', slot(0, 1, 1, C, C)), 293: ('alpha3', slot(0, 1, 2, C, C)),
    298: ('beta0', slot(0, 1, 6, C, C)), 299: ('beta1', slot(0, 1, 2, C, C)), 300: ('beta2', slot(0, 1, 2, C, C)), 301: ('beta3', slot(0, 1, 2, C, C)),
    302: ('beta4', slot(1, 1, 2, *['any'] * 6)),
    280: ('match', slot(1, 2, 5, C, C, C)),
    282: ('gamma1', slot(0, 1, 3, C, C)), 283: ('gamma2', slot(0, 1, 2, C, C)), 284: ('gamma3', slot(0, 1, 2, C, C)), 285: ('gamma4', slot(1, 2, 4, F)),
    286: ('delta1', slot(0, 1, 3, C, C)), 287: ('delta2', slot(0, 1, 2, C, C)), 288: ('delta3', slot(0, 1, 2, C, C)), 289: ('delta4', slot(1, 2, 4, F)),
    281: ('delta5', slot(1, 2, 6, C)),
    294: ('delta6', slot(0, 1, 1, C)), 295: ('delta7', slot(0, 1, 1, C)), 296: ('delta8', slot(0, 1, 1, C)), 297: ('delta9', slot(1, 2, 2, F)),
}
QUALITY = {  # the graph of the quality setting: the same passes with twice the images. Our shaders use the first half of them.
    255: SLOTS[255], 256: SLOTS[256],
    267: ('alpha0', slot(0, 1, 1, C, C)), 268: ('alpha1', slot(0, 1, 2, C, C)), 269: ('alpha2', slot(0, 1, 2, *[C] * 4)), 270: ('alpha3', slot(0, 1, 4, *[C] * 4)),
    275: ('beta0', slot(0, 1, 12, C, C)), 276: ('beta1', slot(0, 1, 2, C, C)), 277: ('beta2', slot(0, 1, 2, C, C)), 278: ('beta3', slot(0, 1, 2, C, C)),
    279: SLOTS[302],
    257: ('match', slot(1, 2, 9, C, C, C)),
    259: ('gamma1', slot(0, 1, 3, *[C] * 4)), 260: ('gamma2', slot(0, 1, 4, *[C] * 4)), 261: ('gamma3', slot(0, 1, 4, *[C] * 4)), 262: ('gamma4', slot(1, 2, 6, F)),
    263: ('delta1', slot(0, 1, 3, *[C] * 4)), 264: ('delta2', slot(0, 1, 4, *[C] * 4)), 265: ('delta3', slot(0, 1, 4, *[C] * 4)), 266: ('delta4', slot(1, 2, 6, F)),
    258: ('delta5', slot(1, 2, 10, C, C)),
    271: ('delta6', slot(0, 1, 2, C, C)), 272: ('delta7', slot(0, 1, 2, C, C)), 273: ('delta8', slot(0, 1, 2, C, C)), 274: ('delta9', slot(1, 2, 3, F)),
}
IDS = {name: id for id, (name, _) in SLOTS.items()}
IDS_QUALITY = {name: id for id, (name, _) in QUALITY.items()}
EMPTY = {'beta0', 'beta1', 'beta2', 'beta3', 'beta4', 'delta7', 'delta8'}  # nothing to do here
# Which of our inputs the sampled images of a quality slot are; the others are not used
INPUTS = {'alpha1': '0-', 'alpha2': '0-', 'alpha3': '01--', 'match': '01--23--4', 'gamma2': '01--', 'gamma3': '01--', 'gamma4': '01--23',
          'delta2': '01--', 'delta3': '01--', 'delta4': '01--23', 'delta5': '01--23--45', 'delta6': '0-', 'delta9': '0-1'}


def names(name, bindings, quality=False):
    """What our shaders call each binding of a slot."""
    n, out = {'U': 0, 'S': 0, 'I': 0, 'O': 0}, []
    inputs = INPUTS.get(name) if quality else None
    for kind in bindings:
        k = kind[0]
        i, n[k] = n[k], n[k] + 1
        out.append('U' if k == 'U' else f'unused{i}' if k == 'I' and inputs and inputs[i] == '-' else k + (inputs[i] if k == 'I' and inputs else str(i)))
    return out


def header(bindings, called):
    """GLSL declarations of a slot."""
    lines = []
    for b, (kind, name) in enumerate(zip(bindings, called)):
        at = f'layout(set = 0, binding = {b}'
        if kind == 'U': lines.append(at + ', std140) uniform Settings { uvec2 input_offset; uint first_iter, first_iter_s, color, hdr; float inverse_scale, timestamp, ui; } U;')
        elif kind == 'S': lines.append(f'{at}) uniform sampler {name};')
        elif kind == 'I': lines.append(f'{at}) uniform highp texture2D {name};')
        elif kind == 'O:any': lines.append(f'{at}) uniform writeonly highp image2D {name};')
        else: lines.append(f'{at}, {kind[2:]}) uniform highp image2D {name};')
    return '\n'.join(lines) + '\n#define GLOBAL\n'
