#version 450
layout(location = 0) in vec2 tc;
layout(location = 0) out vec4 colour;
layout(binding = 0) uniform sampler2D screen;
void main() {
    colour = vec4(texture(screen, tc).rgb, 1.0);
}
