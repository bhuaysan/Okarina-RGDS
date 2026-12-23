#version 450
layout(binding = 0) uniform sampler2D source;
layout(location = 0) out vec4 colour;
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    at.y = textureSize(source, 0).y - 1 - at.y;
    colour = vec4(texelFetch(source, at, 0).rgb, 1.0);
}
