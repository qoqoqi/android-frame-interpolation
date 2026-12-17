#version 450
// Mobile variant: images + hardware bilinear sampling. Colour/cost maths is mediump (FP16 where the
// GPU has it), coordinates stay highp.
// Motion fields are rgba16f on a block grid: xy = displacement (x, y) in pixels of their pyramid
// level, z = raw matching cost of that vector, w = raw cost of the zero vector.
// A field texel g describes the block centred on level position (g + 0.5) * S.
#ifdef FRAG
precision highp float;
precision highp int;
#else
layout(local_size_x = 8, local_size_y = 8) in;
#endif
layout(set = 0, binding = 0) uniform highp sampler2D T0;
layout(set = 0, binding = 1) uniform highp sampler2D T1;
layout(set = 0, binding = 2) uniform highp sampler2D T2;
layout(set = 0, binding = 3) uniform highp sampler2D T3;
layout(push_constant) uniform PC { ivec4 i[4]; vec4 f[4]; } pc;
#define LUMA vec3(0.299, 0.587, 0.114)
