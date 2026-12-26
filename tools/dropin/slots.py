"""The slots of an LSFG 3.1 file: under which number a program looks for each shader, and what it binds to it, in this order:
settings, samplers, images it reads, images it writes.

The facts come from the MIT-licensed lsfg-vk for Android (THIRD_PARTY.md), https://github.com/GameNative/lsfg-vk-android at 437208a:
numbers   src/extract/extract.cpp, nameIdxTable ("p_..." is the performance setting)
bindings  framegen/v3.1p_src/shaders/*.cpp (performance) and v3.1_src/shaders/*.cpp (quality), the lists given to getShader
formats   the images made in the same files: RGBA8 unless another one is named
settings  framegen/src/pool/resourcepool.cpp, ConstantBuffer
Only this interface is described here; no shader of Lossless Scaling was read or copied. (quality.py can run an installed copy for a comparison.)
"""
# What a program adds to the numbers. Facts about the programs, needed to be found by them at all
OFFSET = 49      # Eden, for SPIR-V
OFFSET_RF = 98   # Skull RF, for SPIR-V
OFFSET_DXBC = 0  # GameNative (lsfg-vk for Android), for DXBC

# Our name, theirs, number, settings, samplers, images read, images written and their format ('any': the shader need not know it).
# Where two values stand, the first is for the performance setting and the second for quality.
TABLE = """
mipmaps   mipmaps         255      1  1  1     7    any
alpha0    alpha[0]        290/267  0  1  1     1/2  rgba8
alpha1    alpha[1]        291/268  0  1  1/2   1/2  rgba8
alpha2    alpha[2]        292/269  0  1  1/2   2/4  rgba8
alpha3    alpha[3]        293/270  0  1  2/4   2/4  rgba8
beta0     beta[0]         298/275  0  1  6/12  2    rgba8
beta1     beta[1]         299/276  0  1  2     2    rgba8
beta2     beta[2]         300/277  0  1  2     2    rgba8
beta3     beta[3]         301/278  0  1  2     2    rgba8
beta4     beta[4]         302/279  1  1  2     6    any
match     gamma[0]        280/257  1  2  5/9   3    rgba8
gamma1    gamma[1]        282/259  0  1  3     2/4  rgba8
gamma2    gamma[2]        283/260  0  1  2/4   2/4  rgba8
gamma3    gamma[3]        284/261  0  1  2/4   2/4  rgba8
gamma4    gamma[4]        285/262  1  2  4/6   1    rgba16f
delta1    delta[1]        286/263  0  1  3     2/4  rgba8
delta2    delta[2]        287/264  0  1  2/4   2/4  rgba8
delta3    delta[3]        288/265  0  1  2/4   2/4  rgba8
delta4    delta[4]        289/266  1  2  4/6   1    rgba16f
delta5    delta[5]        281/258  1  2  6/10  1/2  rgba8
delta6    delta[6]        294/271  0  1  1/2   1/2  rgba8
delta7    delta[7]        295/272  0  1  1/2   1/2  rgba8
delta8    delta[8]        296/273  0  1  1/2   1/2  rgba8
delta9    delta[9]        297/274  1  2  2/3   1    rgba16f
generate  generate        256      1  2  5     1    any
"""  # delta[0] is the same shader as gamma[0]


def table(quality):
    """number: (our name, kinds). A kind is U settings, S sampler, I image to read, O:<format> image to write."""
    out = {}
    for name, _, *counts, form in map(str.split, TABLE.strip().splitlines()):
        number, settings, samplers, read, written = (int(x.split('/')[-1 if quality else 0]) for x in counts)
        out[number] = name, ['U'] * settings + ['S'] * samplers + ['I'] * read + ['O:' + form] * written
    return out


SLOTS, QUALITY = table(False), table(True)  # quality runs the same passes with twice the images; our shaders use half of them
IDS, IDS_QUALITY = ({name: number for number, (name, _) in t.items()} for t in (SLOTS, QUALITY))

# From here on it is about our own shaders.
EMPTY = {'beta0', 'beta1', 'beta2', 'beta3', 'beta4', 'delta7', 'delta8'}  # nothing to do here
# Which of our inputs the images of a quality slot are, in their order; '-' is one we do not use
INPUTS = {'alpha1': '0-', 'alpha2': '0-', 'alpha3': '01--', 'match': '01--23--4', 'gamma2': '01--', 'gamma3': '01--', 'gamma4': '01--23',
          'delta2': '01--', 'delta3': '01--', 'delta4': '01--23', 'delta5': '01--23--45', 'delta6': '0-', 'delta9': '0-1'}
SETTINGS = 'uvec2 input_offset; uint first_iter, first_iter_s, color, hdr; float inverse_scale, timestamp, ui;'
DECLARE = {'U': 'uniform Settings { %s } {name};' % SETTINGS, 'S': 'uniform sampler {name};', 'I': 'uniform highp texture2D {name};',
           'O': 'uniform highp image2D {name};', 'O:any': 'uniform writeonly highp image2D {name};'}


def names(name, kinds, quality=False):
    """What our shaders call each binding: U, then S0, S1, I0, I1, O0, O1 and so on."""
    out, used = [], INPUTS.get(name) if quality else None
    for i, kind in enumerate(kinds):
        place = sum(k[0] == kind[0] for k in kinds[:i])  # among those of its kind
        if kind == 'U': out.append('U')
        elif kind != 'I' or not used: out.append(f'{kind[0]}{place}')
        else: out.append(f'unused{place}' if used[place] == '-' else 'I' + used[place])
    return out


def header(kinds, called):
    """The GLSL declarations of a slot."""
    text = ''
    for i, (kind, name) in enumerate(zip(kinds, called)):
        extra = ', std140' if kind == 'U' else ', ' + kind[2:] if kind[0] == 'O' and kind != 'O:any' else ''
        text += f'layout(set = 0, binding = {i}{extra}) ' + DECLARE.get(kind, DECLARE[kind[0]]).replace('{name}', name) + '\n'
    return text + '#define GLOBAL\n'
