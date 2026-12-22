#version 450
// The frame rate window: its pixels as the app side drew them (RGBA, colour times alpha), over the picture.
layout(std430, set = 0, binding = 0) readonly buffer B { uint px[]; };
layout(push_constant) uniform P { ivec4 at; };  // left, top, width, first pixel
layout(location = 0) out mediump vec4 colour;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy) - at.xy;
    colour = unpackUnorm4x8(px[at.w + p.y * at.z + p.x]);
}
