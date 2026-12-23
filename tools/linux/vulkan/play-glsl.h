// Keep offline and live Vulkan stage conversion identical.
#pragma once
#include "scene.h"
#include <string>

inline std::string play_glsl(const char *text, bool vertex) {
  std::string body = R"(#version 450
layout(std140, binding=3) uniform DrawData {
  vec4 c[96], pica_const[6], pica_fog_lut[64], pica_fog_colour;
  float pica_bias[3];
  vec2 pica_depth, pad0, pica_squash, pad1;
  int pica_b, pad2, pad3, pad4;
  float pica_alpha_ref;
  vec4 pica_buffer, pica_lit, pica_light[16], pica_spec[16], pica_lut_d0[64];
};
)";
  TEST(!strncmp(text, "#version 310 es\n", 16));
  for (const char *p = text + 16; *p;) {
    const char *end = strchr(p, '\n');
    std::string line(p, end ? size_t(end - p) : strlen(p));
    p += line.size() + (end != nullptr);
    if (line.find("pica_tag") != std::string::npos)
      continue;
    if (line.starts_with("uniform sampler2D pica_sampler")) {
      TEST(line.ends_with(";") && line.size() == 32);
      body += "layout(binding=" + line.substr(30, 1) + ") ";
    } else if (line.starts_with("uniform ")) {
      TEST(line.starts_with("uniform vec4 c[96]") ||
           line.find(" pica_") != std::string::npos);
      continue;
    } else if (line.starts_with("in vec4 pica_o") || line.starts_with("out vec4 pica_o")) {
      body += "layout(location=" + line.substr(line.find("pica_o") + 6, 1) + ") ";
    } else if (vertex && line.starts_with("void main()")) {
      line.replace(5, 4, "guest_main");
    }
    body += line + "\n";
  }
  if (vertex)
    body += "void main(){ guest_main(); gl_Position.z = 0.5*(gl_Position.z+gl_Position.w); }\n";
  return body;
}
