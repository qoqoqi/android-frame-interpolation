#version 450
// The game's own picture (compressed, any size, turned or not) to a plain 1920x1080 one for the NPU. Drawn, not computed: a process with compute work only makes the driver hold the GPU at its highest clock.
layout(set = 0, binding = 0) uniform highp sampler2D T;
layout(push_constant) uniform P { int turn; } pc;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out vec4 c;
void main() { vec2 p = uv; if (pc.turn == 1) p = vec2(1.0 - p.y, p.x); if (pc.turn == 2) p = vec2(p.y, 1.0 - p.x); c = vec4(textureLod(T, p, 0.0).rgb, 1.0); }
