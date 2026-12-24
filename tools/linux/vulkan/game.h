#pragma once
#include "replay.h"

#include "fight.h"
#include "panel-size.h"

namespace boss {
#ifdef __ANDROID__
void android_ready();
void android_game(int scale, const char *files, const char *libs, const char *elf,
                  const char *romfs, bool warm);
#endif
inline int panel_width() { return 240 * PanelScale; }
// The direct attachments keep Vulkan row order. Fold the vertical
// reversal of the DisplayTransfer into the sharp panel blit.
constexpr const char *kDirectVertex = R"(#version 300 es
uniform highp float visible_width;
out vec2 uv;
out vec2 tc;
void main() {
  vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  uv = vec2(1.0 - p.x, 1.0 - p.y);
  tc = vec2(p.y * visible_width, 1.0 - p.x);
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
// Only the nearest-filter branch of blit::kFragment, with the same
// precision and opaque alpha. Reject other filters in present().
constexpr const char *kSharpFragment = R"(#version 300 es
precision highp float;
uniform highp sampler2D image;
in vec2 tc;
out vec4 colour;
void main() {
  colour = vec4(texture(image, tc).rgb, 1.0);
}
)";
#ifdef PLUS_VULKAN
void reset_game();
#endif
void with_game(void (*play)(void *), void *arg);
int game_frame(Session *session, const uint8_t *record, uint32_t size,
               uint32_t k);
uint32_t game_texture(int screen, uint32_t *rows, uint32_t *width,
                      uint32_t *height);
} // namespace boss
