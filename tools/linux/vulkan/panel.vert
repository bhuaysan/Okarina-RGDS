#version 450
layout(location = 0) out vec2 tc;
void main() {
    vec2 p = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    tc = p.yx;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
