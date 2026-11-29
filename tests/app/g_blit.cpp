// The app's blit on the host's GLES 3.2 (round 149, ROADMAP item 103; app/jni/blit.h, the text
// app.cpp's present() compiles): blit::place on the RG DS's 640x480 surfaces and on others, and
// each destination pixel of the drawn image against the source pixel it must show - sharp
// exactly (the image pixel its centre falls in), smooth within 3 of the bilinear mix of the four
// around its centre (edges clamped) - at 1.6x (the top screen, 400x240 -> 640x384) and 2.0x (the
// bottom, 320x240 -> 640x480), on an image of random pixels, so that any pixel taken from the
// wrong place shows. The texture is laid out as session_screen_texture's (texel (p, r) pixel p
// of the framebuffer's row r: image pixel (r, 239 - p)), with the sampler app.cpp binds.
// With a directory argument it also writes there, for app/screen-check.py's scaled compare
// (tests/app/run.sh), host-<filter>-<rows>.png (the image, rows x 240) and
// <filter>-<rows>.png (the 640x480 buffer drawn), filter sharp or smooth. Prints "PASS blit" at the end.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GLES3/gl32.h>

#include <vector>

#include "blit.h"
#include "egl.h"
#include "png.h"

namespace {

int failures = 0;
const char* g_out = nullptr;  // where the PNGs go, or none
void check(bool ok, const char* what) {
  if (ok) return;
  printf("FAIL %s\n", what);
  ++failures;
}

uint32_t g_seed = 0x14900001;
uint8_t rnd() {
  g_seed = g_seed * 1664525u + 1013904223u;
  return uint8_t(g_seed >> 24);
}

GLuint compile(GLenum kind, const char* text) {
  const GLuint s = glCreateShader(kind);
  glShaderSource(s, 1, &text, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[1024] = "";
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    printf("compile: %s\n", log);
  }
  check(ok == GL_TRUE, "a blit shader does not compile");
  return s;
}

bool same_place(const blit::Place& p, int x, int y, int w, int h) {
  return p.x == x && p.y == y && p.w == w && p.h == h;
}

// Draws an image of `rows` x 240 random pixels at blit::place on a 640x480 colour buffer with
// filter `mode`, reads it back and compares every pixel. Returns the pixels that differ.
void write_png(const char* name, int rows, int w, int h, const uint8_t* top_first) {
  if (g_out == nullptr) return;
  char path[1200];
  snprintf(path, sizeof path, "%s/%s-%d.png", g_out, name, rows);
  png::Image im;
  im.width = uint32_t(w), im.height = uint32_t(h);
  im.rgba = const_cast<uint8_t*>(top_first);
  const char* why = nullptr;
  if (!png::write(path, im, &why)) {
    printf("FAIL cannot write %s: %s\n", path, why);
    ++failures;
  }
}

int run(int mode, int rows) {
  constexpr int kW = 640, kH = 480;
  std::vector<uint8_t> img(size_t(rows) * 240 * 4);  // image pixel (x, y) at (y * rows + x) * 4
  for (uint8_t& b : img) b = rnd();
  for (int i = 3; i < int(img.size()); i += 4) img[size_t(i)] = 255;
  std::vector<uint8_t> tex(img.size());  // texel (p, r) at (r * 240 + p) * 4 = image (r, 239 - p)
  for (int r = 0; r < rows; ++r)
    for (int p = 0; p < 240; ++p)
      memcpy(&tex[(size_t(r) * 240 + size_t(p)) * 4], &img[(size_t(239 - p) * rows + size_t(r)) * 4], 4);
  GLuint t;
  glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 240, rows, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex.data());
  // As the replay leaves its screen textures (targets.cpp): nearest, wrap left at REPEAT, so
  // that only the blit's own sampler can make smooth filter or clamp.
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  GLuint rb, fb;
  glGenRenderbuffers(1, &rb);
  glBindRenderbuffer(GL_RENDERBUFFER, rb);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, kW, kH);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
  check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "no framebuffer");

  const GLuint program = glCreateProgram();
  glAttachShader(program, compile(GL_VERTEX_SHADER, blit::kVertex));
  glAttachShader(program, compile(GL_FRAGMENT_SHADER, mode == blit::kSmooth ? blit::kFragmentSmooth
                                                                            : blit::kFragmentSharp));
  glLinkProgram(program);
  GLint linked = 0;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  check(linked == GL_TRUE, "the blit program does not link");
  glUseProgram(program);
  glUniform1i(glGetUniformLocation(program, "image"), 0);
  glUniform1i(glGetUniformLocation(program, "rows"), rows);
  GLuint sampler = 0;  // app.cpp's: none for sharp
  if (mode == blit::kSmooth) {
    glGenSamplers(1, &sampler);
    glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  GLuint vao;
  glGenVertexArrays(1, &vao);
  const blit::Place p = blit::place(kW, kH, rows);
  glViewport(0, 0, kW, kH);
  glClearColor(1, 0, 1, 1);  // a colour no blit pixel has (alpha 255, the image's random)
  glClear(GL_COLOR_BUFFER_BIT);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, t);
  glBindSampler(0, sampler);
  glViewport(p.x, p.y, p.w, p.h);
  glBindVertexArray(vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  std::vector<uint8_t> got(size_t(kW) * kH * 4);  // rows bottom first (GL)
  glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, got.data());
  check(glGetError() == GL_NO_ERROR, "GL failed");

  if (g_out != nullptr) {
    std::vector<uint8_t> flip(got.size());
    for (int y = 0; y < kH; ++y)
      memcpy(&flip[size_t(y) * kW * 4], &got[size_t(kH - 1 - y) * kW * 4], size_t(kW) * 4);
    write_png(mode == blit::kSmooth ? "smooth" : "sharp", rows, kW, kH, flip.data());
    write_png(mode == blit::kSmooth ? "host-smooth" : "host-sharp", rows, rows, 240, img.data());
  }
  const int top = kH - p.y - p.h;  // the image's first row, counted from the top
  int bad = 0, smoothed = 0;
  for (int dy = 0; dy < kH; ++dy) {
    for (int dx = 0; dx < kW; ++dx) {
      const uint8_t* g = &got[(size_t(kH - 1 - dy) * kW + size_t(dx)) * 4];
      float want[3];
      const bool inside = dx >= p.x && dx < p.x + p.w && dy >= top && dy < top + p.h;
      if (!inside) {
        want[0] = 255, want[1] = 0, want[2] = 255;
      } else {
        const double u = (dx - p.x + 0.5) / p.w, v = (dy - top + 0.5) / p.h;  // the centre in the image
        const int nx = int(floor(u * rows)), ny = int(floor(v * 240));
        const uint8_t* n = &img[(size_t(ny) * rows + size_t(nx)) * 4];
        if (mode == blit::kSharp) {
          for (int c = 0; c < 3; ++c) want[c] = n[c];
        } else {
          const double fx = u * rows - 0.5, fy = v * 240 - 0.5;
          const int x0 = int(floor(fx)), y0 = int(floor(fy));
          const double ax = fx - x0, ay = fy - y0;
          auto at = [&](int x, int y, int c) {
            x = x < 0 ? 0 : x >= rows ? rows - 1 : x;
            y = y < 0 ? 0 : y > 239 ? 239 : y;
            return double(img[(size_t(y) * rows + size_t(x)) * 4 + size_t(c)]);
          };
          for (int c = 0; c < 3; ++c)
            want[c] = float((1 - ay) * ((1 - ax) * at(x0, y0, c) + ax * at(x0 + 1, y0, c)) +
                            ay * ((1 - ax) * at(x0, y0 + 1, c) + ax * at(x0 + 1, y0 + 1, c)));
          for (int c = 0; c < 3; ++c)
            if (fabsf(float(n[c]) - want[c]) > 3.0f) {
              ++smoothed;
              break;
            }
        }
      }
      const float tol = inside && mode == blit::kSmooth ? 3.0f : 0.0f;
      bool ok = true;
      for (int c = 0; c < 3; ++c) ok = ok && fabsf(float(g[c]) - want[c]) <= tol;
      if (!ok) {
        if (bad < 4)
          printf("  %s %dx240 pixel (%d, %d): got %u %u %u, want %.1f %.1f %.1f\n",
                 mode == blit::kSmooth ? "smooth" : "sharp", rows, dx, dy, g[0], g[1], g[2],
                 double(want[0]), double(want[1]), double(want[2]));
        ++bad;
      }
    }
  }
  // Smooth must not be nearest in disguise: on random pixels most positions mix.
  if (mode == blit::kSmooth) check(smoothed > p.w * p.h / 2, "smooth: the expected mix is mostly nearest");
  if (sampler != 0) glDeleteSamplers(1, &sampler);
  glDeleteVertexArrays(1, &vao);
  glDeleteProgram(program);
  glDeleteFramebuffers(1, &fb);
  glDeleteRenderbuffers(1, &rb);
  glDeleteTextures(1, &t);
  return bad;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1) g_out = argv[1];
  // blit::place: the RG DS's two screens, then other surfaces (height or width limiting, scale 1,
  // a scale below 1, a degenerate surface).
  check(same_place(blit::place(640, 480, 400), 0, 48, 640, 384), "top on 640x480 is not 640x384 at y 48");
  check(same_place(blit::place(640, 480, 320), 0, 0, 640, 480), "bottom on 640x480 is not 640x480");
  check(same_place(blit::place(400, 240, 400), 0, 0, 400, 240), "top on 400x240 is not 1:1");
  check(same_place(blit::place(1280, 720, 400), 40, 0, 1200, 720), "top on 1280x720 is not 3x");
  check(same_place(blit::place(640, 1000, 320), 0, 260, 640, 480), "bottom on 640x1000 is not 2x");
  check(same_place(blit::place(200, 240, 400), 0, 60, 200, 120), "top on 200x240 is not 0.5x");
  check(same_place(blit::place(0, 480, 400), 0, 0, 0, 0), "a surface of width 0 gets an image");

  const char* why = nullptr;
  if (!headless::open(&why)) {
    printf("FAIL no GL context: %s\n", why);
    return 1;
  }
  const int modes[2] = {blit::kSharp, blit::kSmooth};
  const int widths[2] = {400, 320};
  for (int m : modes) {
    for (int w : widths) {
      const int bad = run(m, w);
      if (bad != 0) {
        printf("FAIL %s %dx240 at %s: %d pixels wrong\n", m == blit::kSmooth ? "smooth" : "sharp", w,
               w == 400 ? "1.6x" : "2.0x", bad);
        ++failures;
      } else {
        printf("ok %s %dx240 at %s: every pixel of 640x480\n", m == blit::kSmooth ? "smooth" : "sharp",
               w, w == 400 ? "1.6x" : "2.0x");
      }
    }
  }
  if (failures != 0) return 1;
  printf("PASS blit\n");
  return 0;
}
