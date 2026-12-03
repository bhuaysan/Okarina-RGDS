// The app's blit (round 149, ROADMAP item 103): where a 3DS screen's image goes on its window
// surface and the shaders that draw it there. app.cpp's present() uses them; tests/app/g_blit.cpp
// runs the same text on the host's GLES 3.2 (Mesa, ROADMAP D15) and reads the pixels back, and
// tests/app/t_app.cpp checks the placement the run logs.
#ifndef APP_JNI_BLIT_H
#define APP_JNI_BLIT_H

namespace blit {

// Where an image of `width` x `height` pixels (a 3DS screen: width x 240 at 1x; at native
// resolution, ROADMAP item 109, the panel's own size) is drawn on a surface of `surface_w` x
// `surface_h`: x, y its corner counted from the surface's bottom left (GL's viewport), w x h its
// size.
struct Place {
  int x, y, w, h;
};

// Decision of round 149 (the integrator, PLAN.md section 5's two-display table): each screen at
// the largest size that fits its surface keeping its shape - scale = min(surface_w / width,
// surface_h / 240), no longer capped at 1 - centred. On the RG DS's 640x480 surfaces that is
// exactly the table's 1.6 for the top screen (400x240 -> 640x384, 48 px bars above and below)
// and 2.0 for the bottom one (320x240 -> 640x480, the whole panel). The sizes are computed in
// integers (w = width * surface_h / 240 when the height limits, else h = 240 * surface_w / width,
// each rounded down), so that an exact factor gives the exact size, never one pixel less. An image
// rendered at the panel's size (640x384, 640x480) gets the same place at scale 1: 1:1.
inline Place place(int surface_w, int surface_h, int width, int height = 240) {
  Place p;
  if (surface_w <= 0 || surface_h <= 0 || width <= 0 || height <= 0) return {0, 0, 0, 0};
  if (long(surface_w) * height >= long(surface_h) * width) {  // the height limits (or both)
    p.h = surface_h, p.w = int(long(width) * surface_h / height);
  } else {  // the width limits
    p.w = surface_w, p.h = int(long(height) * surface_w / width);
  }
  p.x = (surface_w - p.w) / 2, p.y = (surface_h - p.h) / 2;
  return p;
}

// ROADMAP item 111 (b), docs/spikes/S23-full-panel-top.md: with the guest's panel lever (bit 3 of
// --ei lever) the game draws the top screen with a view 1.25 times taller, squashed into its
// 400x240; the top is then drawn on the whole surface, stretched by each axis on its own (x 1.6,
// y 2.0 on the RG DS's 640x480 at 1x), which gives the scene back its shape and leaves no bars.
// The pixel rule below holds for each axis on its own. A surface of no size gets no place.
inline Place fill(int surface_w, int surface_h) {
  if (surface_w <= 0 || surface_h <= 0) return {0, 0, 0, 0};
  return {0, 0, surface_w, surface_h};
}

// The upscale is sharp (nearest) only: the owner's decision ROADMAP H10 (2026-11-30). Each surface
// pixel shows the image pixel its centre falls in - surface pixel (dx, dy) of a w x h placement
// shows image pixel (floor((dx + 0.5) * width / w), floor((dy + 0.5) * 240 / h)), at 2.0 exact
// pixel doubling (pixel n on surface pixels 2n and 2n + 1).

// One quad covering the viewport; uv (0, 0) the image's top left, (1, 1) its bottom right.
constexpr const char* kVertex =
    "#version 300 es\n"
    "out vec2 uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  uv = vec2(p.x, 1.0 - p.y);\n"  // image row 0 at the top of the viewport
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
// Each fragment is the image pixel (x, y) (y from the top, size.y x size.x) that screen_shown()
// makes of the framebuffer's row x, pixel size.x - 1 - y, and fetches that texel of the screen's
// texture (session_screen_texture: texel (p, r) pixel p of row r; `size` its size, 240 x rows at
// 1x). The pixel is the one GL_NEAREST picks from uv on a size.y x size.x image (round 079's
// blit); drawn at the image's own size (native resolution) that is the image's own pixel.
constexpr const char* kFragment =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "uniform highp sampler2D image;\n"
    "uniform ivec2 size;\n"
    "in vec2 uv;\n"
    "out vec4 colour;\n"
    "void main() {\n"
    "  ivec2 i = clamp(ivec2(floor(uv * vec2(float(size.y), float(size.x)))), ivec2(0),\n"
    "                  ivec2(size.y - 1, size.x - 1));\n"
    "  colour = vec4(texelFetch(image, ivec2(size.x - 1 - i.y, i.x), 0).rgb, 1.0);\n"
    "}\n";
}  // namespace blit

#endif  // APP_JNI_BLIT_H
