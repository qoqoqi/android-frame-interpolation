#version 450
// The frame rate window: its pixels as the app side drew them (RGBA, colour times alpha), over the picture.
layout(std430, set = 0, binding = 0) readonly buffer B { uint px[]; };
layout(push_constant) uniform P { ivec4 at; };  // pixel of the window's first corner, step to the right, step down: any quarter turn
layout(location = 0) out mediump vec4 colour;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    // A GPU also works out pixels next to the window and throws them away (Mesa's lavapipe whole blocks): those must not read outside.
    colour = unpackUnorm4x8(px[clamp(at.x + p.x * at.y + p.y * at.z, 0, px.length() - 1)]);
}
