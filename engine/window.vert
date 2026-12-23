#version 450
// One triangle that covers the window; uv = 0..1 over the picture. The first instance says how many quarter turns to the right
// the picture is drawn, so that it lies as the panel does (engine.hpp, turn).
layout(location = 0) out vec2 uv;
void main() {
    uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec2 p = uv * 2.0 - 1.0;
    gl_Position = vec4(gl_InstanceIndex == 1 ? vec2(-p.y, p.x) : gl_InstanceIndex == 2 ? -p : gl_InstanceIndex == 3 ? vec2(p.y, -p.x) : p, 0.0, 1.0);
}
