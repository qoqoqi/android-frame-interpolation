#version 450
// A real frame, as it is.
layout(set = 0, binding = 0) uniform sampler2D T0;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out mediump vec4 colour;
void main() { colour = vec4(textureLod(T0, uv, 0.0).rgb, 1.0); }
