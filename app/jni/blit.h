// The app's blit (round 149, ROADMAP item 103): where a 3DS screen's image goes on its window
// surface and the shaders that draw it there. app.cpp's present() uses them; tests/app/g_blit.cpp
// runs the same text on the host's GLES 3.2 (Mesa, ROADMAP D15) and reads the pixels back, and
// tests/app/t_app.cpp checks the placement the run logs.
#ifndef APP_JNI_BLIT_H
#define APP_JNI_BLIT_H

namespace blit {

// Where an image of `width` x 240 pixels is drawn on a surface of `surface_w` x `surface_h`:
// x, y its corner counted from the surface's bottom left (GL's viewport), w x h its size.
struct Place {
  int x, y, w, h;
};

// Decision of round 149 (the integrator, PLAN.md section 5's two-display table): each screen at
// the largest size that fits its surface keeping its shape - scale = min(surface_w / width,
// surface_h / 240), no longer capped at 1 - centred. On the RG DS's 640x480 surfaces that is
// exactly the table's 1.6 for the top screen (400x240 -> 640x384, 48 px bars above and below)
// and 2.0 for the bottom one (320x240 -> 640x480, the whole panel). The sizes are computed in
// integers (w = width * surface_h / 240 when the height limits, else h = 240 * surface_w / width,
// each rounded down), so that an exact factor gives the exact size, never one pixel less.
inline Place place(int surface_w, int surface_h, int width) {
  Place p;
  if (surface_w <= 0 || surface_h <= 0 || width <= 0) return {0, 0, 0, 0};
  if (long(surface_w) * 240 >= long(surface_h) * width) {  // the height limits (or both)
    p.h = surface_h, p.w = int(long(width) * surface_h / 240);
  } else {  // the width limits
    p.w = surface_w, p.h = int(240L * surface_w / width);
  }
  p.x = (surface_w - p.w) / 2, p.y = (surface_h - p.h) / 2;
  return p;
}

// The upscale filters (round 149, --ei upscale; the owner picks the default, ROADMAP H10, until
// then sharp). Sharp: each surface pixel shows the image pixel its centre falls in (nearest) -
// at 2.0 exact pixel doubling. Smooth: the bilinear mix of the four image pixels around its
// centre (GL_LINEAR, edges clamped), PLAN.md section 5's "linear".
enum Upscale { kSharp = 0, kSmooth = 1 };

// One quad covering the viewport; uv (0, 0) the image's top left, (1, 1) its bottom right.
constexpr const char* kVertex =
    "#version 300 es\n"
    "out vec2 uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  uv = vec2(p.x, 1.0 - p.y);\n"  // image row 0 at the top of the viewport
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
// Sharp: each fragment is the image pixel (x, y) (y from the top, `rows` x 240) that
// screen_shown() makes of the framebuffer's row x, pixel 239 - y, and fetches that texel of the
// screen's texture (session_screen_texture: texel (p, r) pixel p of row r). The pixel is the one
// GL_NEAREST picks from uv on a rows x 240 image (round 079's blit).
constexpr const char* kFragmentSharp =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "uniform highp sampler2D image;\n"
    "uniform int rows;\n"
    "in vec2 uv;\n"
    "out vec4 colour;\n"
    "void main() {\n"
    "  ivec2 i = clamp(ivec2(floor(uv * vec2(float(rows), 240.0))), ivec2(0), ivec2(rows - 1, 239));\n"
    "  colour = vec4(texelFetch(image, ivec2(239 - i.y, i.x), 0).rgb, 1.0);\n"
    "}\n";
// Smooth: the same turn as a texture coordinate. Image pixel (x, y)'s centre (x + 0.5, y + 0.5)
// is texel (239 - y, x)'s centre (240 - (y + 0.5), x + 0.5), so image point uv * (rows, 240) is
// texture point (1 - uv.y, uv.x) in [0, 1]; the sampler (GL_LINEAR, CLAMP_TO_EDGE) mixes there.
constexpr const char* kFragmentSmooth =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform highp sampler2D image;\n"
    "in vec2 uv;\n"
    "out vec4 colour;\n"
    "void main() {\n"
    "  colour = vec4(texture(image, vec2(1.0 - uv.y, uv.x)).rgb, 1.0);\n"
    "}\n";

}  // namespace blit

#endif  // APP_JNI_BLIT_H
