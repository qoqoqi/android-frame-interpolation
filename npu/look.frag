#version 450
// The small picture the NPU searches in (640x360: luma and three differences), in the same whole numbers as dsp/motion.h computes it from the big one.
// With PANEL 960: 640x480 out of 1280x960.
#if PANEL == 960
const ivec2 END = ivec2(1279, 959), NEAR1 = ivec2(-1), FAR1 = ivec2(-3, 3), FAR2 = ivec2(3, -3);
const int LESS = 2, F1 = 124, F2 = 4;
#else
const ivec2 END = ivec2(1919, 1079), NEAR1 = ivec2(0), FAR1 = ivec2(-4, 5), FAR2 = ivec2(5, -4);
const int LESS = 3, F1 = 26, F2 = 102;
#endif
layout(set = 0, binding = 0) uniform highp sampler2D T;
layout(push_constant) uniform P { int turn; } pc;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out highp vec4 o;
// A picture of another size: as plain.frag will draw it large.
ivec3 far(ivec2 i) { vec2 p = (vec2(i) + 0.5) / vec2(END + 1); if (pc.turn == 5) p = vec2(1.0 - p.y, p.x); if (pc.turn == 6) p = vec2(p.y, 1.0 - p.x); return ivec3(textureLod(T, p, 0.0).rgb * 255.0 + 0.5); }
ivec3 px(ivec2 p) { p = clamp(p, ivec2(0), END); if (pc.turn > 3) return far(p); if (pc.turn == 1) p = ivec2(END.y - p.y, p.x); if (pc.turn == 2) p = ivec2(p.y, END.x - p.x); return ivec3(texelFetch(T, p, 0).rgb * 255.0 + 0.5); }
ivec3 tap(ivec2 p, int f) { ivec3 a = px(p) * (128 - f) + px(p + ivec2(1, 0)) * f, b = px(p + ivec2(0, 1)) * (128 - f) + px(p + ivec2(1, 1)) * f; return a + (((b - a) * f + 64) >> 7); }
int lum(ivec3 v) { return (v.r * 9798 + v.g * 19235 + v.b * 3736) >> 15; }
void main() { ivec2 p = ivec2(gl_FragCoord.xy) * LESS; ivec3 a = (tap(p + NEAR1, F1) + tap(p + ivec2(1, 1), F2) + 1) >> 1, b = (tap(p + FAR1, 64) + tap(p + FAR2, 64) + 1) >> 1; int y = lum(a), h = 16384;
  o = vec4((y + 64) >> 7, (((a.b - a.r) >> 2) + h) >> 7, (((a.g + a.g - a.r - a.b) >> 3) + h) >> 7, (((y - lum(b)) >> 1) + h) >> 7) / 255.0; }
