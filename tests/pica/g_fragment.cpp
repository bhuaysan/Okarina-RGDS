// The combiner's GLSL ES translation (card 072-b; runtime/pica/combiner.h, replay/fshader.h) run
// by GL in a headless GLES 3.2 context and compared with the reference evaluator combiner_run()
// (whose results t_combiner pins by hand): 800 six-stage setups drawn from a fixed seed, each
// drawn into a 1x1 RGBA8 target with a random alpha test (card 075), whose result is computed
// here apart from runtime/pica. Then draws through the pipeline into the colour buffer, the
// program cache (a constant is a uniform, a combine another program), a blend and the alpha
// test through the pipeline (card 075), a draw with the alpha test Never that is not drawn
// (round 093), and the stops of the fragment stage in their order.
#include "egl.h"
#include "glsl_test.h"
#include "pipeline.h"
#include "profile.h"

using namespace vt;

namespace {

// A vertex shader for the setups: one triangle over the target, colour and texels as uniforms.
const char* const kVs =
    "#version 310 es\n"
    "uniform vec4 colour;\n"
    "out vec4 pica_o0;\n"
    "void main() {\n"
    "  pica_o0 = colour;\n"
    "  gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0,\n"
    "                     1.0);\n"
    "}\n";
const char* const kTextures =
    "uniform vec4 pica_t[3];\n"
    "vec4 pica_texture0() { return pica_t[0]; }\n"
    "vec4 pica_texture1() { return pica_t[1]; }\n"
    "vec4 pica_texture2() { return pica_t[2]; }\n";

// A random setup: per stage and half, sources from those implemented (previous not in stage 0),
// listed operands, the implemented combines, scales 1x-4x, a random constant. With `buffer`
// (round 145) the previous buffer (13) is a source too, outside stage 0, and the buffer inputs
// (TEXENV_UPDATE_BUFFER bits 8-15) and the buffer colour are random. With `dot3`, a third of the
// stages' RGB halves are Dot3 RGB (6) instead (ORACLE-NOTE: docs/oracle/texture-wrap-and-dot3.md,
// section 3).
void random_setup(pica::Gpu& g, bool buffer = false, bool dot3 = false) {
  static const uint32_t kSrc[] = {0, 3, 4, 5, 14, 15, 13};
  static const uint32_t kRgbOp[] = {0, 1, 2, 3, 4, 5, 8, 9, 12, 13};
  static const uint32_t kComb[] = {0, 1, 2, 3, 4, 5, 8, 9};
  for (uint32_t i = 0; i < 6; ++i) {
    uint32_t src = 0, op = 0, comb = 0, scale = 0;
    for (uint32_t h = 0; h < 2; ++h) {
      for (uint32_t k = 0; k < 3; ++k) {
        src |= kSrc[rnd(i == 0 ? 5 : buffer ? 7 : 6)] << (16 * h + 4 * k);
        op |= h == 0 ? kRgbOp[rnd(10)] << (4 * k) : rnd(8) << (12 + 4 * k);
      }
      comb |= kComb[rnd(8)] << (16 * h);
      scale |= rnd(3) << (16 * h);
    }
    if (dot3 && rnd(3) == 0) comb = (comb & 0xFFFF0000u) | 6;
    const uint32_t b = pica::texenv_reg(i);
    put(g, b, src);
    put(g, b + 1, op);
    put(g, b + 2, comb);
    put(g, b + 3, rnd(256) | rnd(256) << 8 | rnd(256) << 16 | rnd(256) << 24);
    put(g, b + 4, scale);
  }
  if (buffer) {
    put(g, 0x0E0, rnd(256) << 8);
    put(g, 0x0FD, rnd(256) | rnd(256) << 8 | rnd(256) << 16 | rnd(256) << 24);
  }
}

GLuint compile(GLenum kind, const char* source) {
  const GLuint s = glCreateShader(kind);
  glShaderSource(s, 1, &source, nullptr);
  glCompileShader(s);
  GLint ok = GL_FALSE;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (ok != GL_TRUE) {
    char log[1024] = "";
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    printf("compile: %s\n%s\n", log, source);
  }
  CHECK(ok == GL_TRUE);
  return s;
}

// The 1x1 target's colour before each setup: what a discarded fragment leaves.
const uint8_t kClear[4] = {0x5A, 0x3C, 0xA5, 0xC3};

// 8 bits of a value in 0..1 as GL writes it, and whether GL's byte is within 1 of it.
bool close(uint8_t got, float want) {
  const int w = int(want * 255.0f + 0.5f);
  return got + 1 >= w && got <= w + 1;
}

// The draw of g_glsl with two float x4 arrays (position v0, colour v1) of a quad over a 16x16
// RGBA8/D24S8 target, colour writes on, no depth test or write; the program MOV o0, v0; MOV o1,
// v1; END with o0 the position and o1 the colour; and fragment operations that leave the colour
// as the combiner gives it.
uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];
constexpr uint32_t kColour = 0x18020000;
const uint32_t kSetup[][2] = {
    {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | 15 << 12 | 16},
    {0x06E, 1u << 24 | 15 << 12 | 16}, {0x11D, kColour >> 3}, {0x11C, 0x18030000 >> 3},
    {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
    {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100}, {0x227, 0x80000100}, {0x228, 6},
    {0x200, 0x18010000 >> 3}, {0x201, 0xFF}, {0x202, 0x10000000}, {0x242, 1}, {0x2B9, 0xA0000001},
    {0x203, 0x200}, {0x204, 0x10}, {0x205, 0x20200000}, {0x2BB, 0x10},
    {0x041, 0x420000}, {0x043, 0x420000}, {0x04C, 0}, {0x06D, 1}, {0x107, 0x0F00},
    {0x100, 0x00E40100}, {0x101, 0x01010000}};
const uint16_t kQuad[6] = {0, 1, 2, 0, 2, 3};

void draw(pica::Gpu& g, pipeline::Pipeline& p) {
  g.set_renderer(&p);
  for (const auto& r : kSetup) put(g, r[0], r[1]);
  const uint32_t code[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), v(1), 0, 0), kEnd};
  const uint32_t d = desc(kAll);
  load(g, code, 3, &d, 1);
  config(g, 0, 0, 2, kMap);
}

void go(pica::Gpu& g) {
  put(g, 0x25F, 1);
  put(g, 0x22F, 1);
}

// Every pixel of the bound colour buffer within 1 of `want` (R, G, B, A in 0..1).
bool filled(const float want[4]) {
  uint8_t px[16 * 16 * 4];
  glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
  for (uint32_t i = 0; i < sizeof px; ++i)
    if (!close(px[i], want[i % 4])) {
      printf("pixel %u channel %u: %u, want %.4f\n", i / 4, i % 4, px[i], want[i % 4] * 255);
      return false;
    }
  return true;
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);

  // 1000 setups: the translation, compiled with kVs and kTextures, against combiner_run(); setups
  // 600-999 with the combiner buffer (round 145), 800-999 with Dot3 RGB stages too.
  {
    const GLuint vs = compile(GL_VERTEX_SHADER, kVs);
    GLuint fbo, rb, vao;
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 1, 1);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glViewport(0, 0, 1, 1);
    glDisable(GL_DITHER);
    pica::VshConfig v = {};
    v.semantics = 0xF0F;
    v.outputs = 1;  // kVs's pica_o0
    for (uint8_t k = 0; k < 4; ++k) v.colour[k] = k;
    uint32_t kept_n = 0, buffered = 0, dotted = 0;
    for (uint32_t t = 0; t < 1000; ++t) {
      pica::Gpu g;
      random_setup(g, t >= 600, t >= 800);  // round 145: 200 more with the buffer
      pica::Combiner c;
      CHECK(pica::combiner_config(g, &c) == pica::kNumRegs);
      for (const pica::TevStage& s : c.stage) dotted += s.combine[0] == 6;
      const uint8_t func = uint8_t(rnd(8)), ref = uint8_t(rnd(256));
      char* source = nullptr;
      CHECK(pica::combiner_glsl(c, v, kTextures, &source, func) == pica::kNumRegs);
      const GLuint fs = compile(GL_FRAGMENT_SHADER, source);
      free(source);
      const GLuint prog = glCreateProgram();
      glAttachShader(prog, vs);
      glAttachShader(prog, fs);
      glLinkProgram(prog);
      GLint ok = GL_FALSE;
      glGetProgramiv(prog, GL_LINK_STATUS, &ok);
      CHECK(ok == GL_TRUE);
      glUseProgram(prog);
      float primary[4], texel[3][4], want[4];
      for (float& x : primary) x = float(rnd(1501)) / 1000.0f - 0.25f;  // -0.25 .. 1.25
      for (auto& tx : texel)
        for (float& x : tx) x = float(rnd(256)) / 255.0f;
      glUniform4fv(glGetUniformLocation(prog, "colour"), 1, primary);
      glUniform4fv(glGetUniformLocation(prog, "pica_t"), 3, &texel[0][0]);
      fshader::set_uniforms(prog, c);
      glUniform1f(glGetUniformLocation(prog, "pica_alpha_ref"), float(ref));
      glClearColor(kClear[0] / 255.0f, kClear[1] / 255.0f, kClear[2] / 255.0f, kClear[3] / 255.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      uint8_t px[4];
      glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
      pica::combiner_run(c, primary, texel, want);
      buffered += c.sources >> pica::kSrcPreviousBuffer & 1;
      glDeleteProgram(prog);
      glDeleteShader(fs);
      // The alpha test on the 8-bit alpha (A156); an alpha within 0.01 of a rounding step is
      // not judged, since float differences may round it either way.
      const float a = want[3] * 255.0f;
      if (fabsf(a - floorf(a) - 0.5f) < 0.01f) continue;
      const int a8 = int(a + 0.5f);
      const bool kept = func == 1 || (func == 2 && a8 == ref) || (func == 3 && a8 != ref) ||
                        (func == 4 && a8 < ref) || (func == 5 && a8 <= ref) ||
                        (func == 6 && a8 > ref) || (func == 7 && a8 >= ref);
      kept_n += kept;
      for (uint32_t k = 0; k < 4; ++k)
        if (kept ? !close(px[k], want[k]) : px[k] != kClear[k]) {
          printf("setup %u channel %u: GL %u, reference %.4f, alpha test %u ref %u: %s\n", t, k,
                 px[k], want[k] * 255, func, ref, kept ? "kept" : "discarded");
          CHECK(false);
        }
    }
    // Both outcomes of the test were seen often.
    printf("alpha test: %u of 1000 kept; %u setups read the buffer; %u Dot3 RGB stages\n", kept_n,
           buffered, dotted);
    CHECK(kept_n > 250 && kept_n < 750 && buffered > 300 && dotted > 300);
    glDeleteShader(vs);
    glDeleteVertexArrays(1, &vao);
    glDeleteRenderbuffers(1, &rb);
    glDeleteFramebuffers(1, &fbo);
    CHECK(glGetError() == GL_NO_ERROR);
  }

  // Through the pipeline: the quad's colour (0.2, 0.4, 0.6, 0.8) times constant 0x80 on every
  // channel, 2x on RGB, then stages 1-5 passing it on: every pixel of the colour buffer. The
  // memory: the indices, the quad at z -0.5 (depth 0.5).
  memcpy(vram + (0x18010100 - pica::kVramPhysical), kQuad, sizeof kQuad);
  const float quad[4][8] = {{-1, -1, -0.5f, 1, 0.2f, 0.4f, 0.6f, 0.8f},
                            {1, -1, -0.5f, 1, 0.2f, 0.4f, 0.6f, 0.8f},
                            {1, 1, -0.5f, 1, 0.2f, 0.4f, 0.6f, 0.8f},
                            {-1, 1, -0.5f, 1, 0.2f, 0.4f, 0.6f, 0.8f}};
  memcpy(vram + (0x18010200 - pica::kVramPhysical), quad, sizeof quad);
  targets::Targets tg(vram);
  pipeline::Pipeline p(tg, vram, fcram);
  const float k = 128 / 255.0f, modulated[4] = {0.4f * k, 0.8f * k, 1.2f * k, 0.8f * k};
  {
    pica::Gpu g;
    draw(g, p);
    put(g, 0x0C0, 0x0E0E0E0E);
    put(g, 0x0C2, 0x00010001);
    put(g, 0x0C3, 0x80808080);
    put(g, 0x0C4, 0x00000001);
    for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone);
    CHECK(filled(modulated));
    CHECK(p.programs().size() == 1 && p.shaders().size() == 1);
    // Another constant: the same program, its uniform changed.
    put(g, 0x0C3, 0xFFFFFFFF);
    go(g);
    const float whole[4] = {0.4f, 0.8f, 1, 0.8f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(whole) && p.programs().size() == 1);
    // A texture unit enabled that no stage reads: drawn as before.
    put(g, 0x080, 0x00011001);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(whole) && p.programs().size() == 1);
    // Falsifier, round 145 (C2): every buffer input set (TEXENV_UPDATE_BUFFER bits 8-15) where
    // no stage reads the buffer: drawn as before, with the same program.
    put(g, 0x0E0, 0xFF00);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(whole) && p.programs().size() == 1);
    put(g, 0x0E0, 0);
    // Another combine on the same sources (Add, 2x: every channel past 1): another program.
    put(g, 0x0C2, 0x00020002);
    go(g);
    const float one[4] = {1, 1, 1, 1};
    CHECK(g.status().stop == pica::Stop::kNone && filled(one) && p.programs().size() == 2);
  }

  // Dot3 RGB through the pipeline (ORACLE-NOTE: docs/oracle/texture-wrap-and-dot3.md, section 3):
  // stage 0 RGB Dot3 of the quad's colour (0.2, 0.4, 0.6) and constant 00 80 80, alpha Replace of
  // the colour: 4 x ((0.2 - 0.5)(0 - 0.5) + (0.4 - 0.5)(128/255 - 0.5) + (0.6 - 0.5)(128/255 -
  // 0.5)) = 0.6 on R, G, B, alpha 0.8; then RGB 2x: 1.0. The game's courtyard draw is a Dot3 RGB
  // stage 1 (TEXENV1_COMBINER 0x00000006).
  {
    pica::Gpu g;
    draw(g, p);
    put(g, 0x0C0, 0x000000E0);
    put(g, 0x0C1, 0);
    put(g, 0x0C2, 0x00000006);
    put(g, 0x0C3, 0x00808000);
    put(g, 0x0C4, 0);
    for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    const uint32_t programs = p.programs().size();
    go(g);
    const float dotted[4] = {0.6f, 0.6f, 0.6f, 0.8f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(dotted));
    CHECK(p.programs().size() == programs + 1);
    put(g, 0x0C4, 0x00000001);
    go(g);
    const float doubled[4] = {1, 1, 1, 0.8f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(doubled));
  }

  // Round 145: the combiner buffer through the pipeline. Stage 0 Replace of constant 0x80, stage
  // 1 Replace of the buffer, the rest passing it on: with no buffer input the quad is the buffer
  // colour (TEXENV_BUFFER_COLOR, a uniform: another colour, the same program); with TexEnv 1's
  // RGB and alpha inputs (bits 8, 12) stage 0's result, another program. Then white again, as
  // the next block expects of the quad.
  {
    pica::Gpu g;
    draw(g, p);
    put(g, 0x0C0, 0x0EEE0EEE);
    put(g, 0x0C2, 0);
    put(g, 0x0C3, 0x80808080);
    put(g, 0x0C4, 0);
    put(g, 0x0C8, 0x0EED0EED);
    for (uint32_t i = 2; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    put(g, 0x0FD, 0x40C08020);
    const uint32_t programs = p.programs().size();
    go(g);
    const float b0[4] = {0x20 / 255.0f, 0x80 / 255.0f, 0xC0 / 255.0f, 0x40 / 255.0f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(b0));
    CHECK(p.programs().size() == programs + 1);
    put(g, 0x0FD, 0xFF102030);
    go(g);
    const float b1[4] = {0x30 / 255.0f, 0x20 / 255.0f, 0x10 / 255.0f, 1};
    CHECK(g.status().stop == pica::Stop::kNone && filled(b1));
    CHECK(p.programs().size() == programs + 1);
    put(g, 0x0E0, 0x1100);
    go(g);
    const float half[4] = {128 / 255.0f, 128 / 255.0f, 128 / 255.0f, 128 / 255.0f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(half));
    CHECK(p.programs().size() == programs + 2);
    put(g, 0x0C3, 0xFFFFFFFF);
    go(g);
    const float white[4] = {1, 1, 1, 1};
    CHECK(g.status().stop == pica::Stop::kNone && filled(white));
  }

  // Round 118: the indices of each draw from its own place in the index stream. After the
  // quads above, three other indices (2, 3, 0: the upper left half) draw that half only; the
  // first draw's three (0, 1, 2) would draw the lower right one.
  {
    const uint16_t half[3] = {2, 3, 0};
    memcpy(vram + (0x18010180 - pica::kVramPhysical), half, sizeof half);
    pica::Gpu g;
    draw(g, p);
    put(g, 0x0C0, 0x0EEE0EEE);
    put(g, 0x0C2, 0);
    put(g, 0x0C3, 0x00000000);
    for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    put(g, 0x227, 0x80000180);
    put(g, 0x228, 3);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone);
    uint32_t upper_left = 0, lower_right = 0;
    glReadPixels(1, 14, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &upper_left);
    glReadPixels(14, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &lower_right);
    if (!(upper_left == 0 && lower_right == 0xFFFFFFFFu))
      printf("upper left %08x lower right %08x\n", upper_left, lower_right);
    CHECK(upper_left == 0 && lower_right == 0xFFFFFFFFu);  // drawn black; the quads' white
    // The whole quad white again, as the block below expects.
    put(g, 0x227, 0x80000100);
    put(g, 0x228, 6);
    put(g, 0x0C3, 0xFFFFFFFF);
    go(g);
    const float white[4] = {1, 1, 1, 1};
    CHECK(g.status().stop == pica::Stop::kNone && filled(white));
  }

  // A blend and the alpha test through the pipeline (card 075): the quad in constant 0x40C04020
  // (R 0x20, G 0x40, B 0xC0, A 0x40) blended source alpha, one minus source alpha on RGB, One,
  // Zero on alpha over the colour buffer the block above left (Add, 2x: every channel 1):
  // RGB = src * a + dst * (1 - a). Then the alpha test Greater than 0x80 discards the quad in
  // another colour, Greater or equal keeps it; and a blend the colour buffer read refuses stops.
  {
    pica::Gpu g;
    draw(g, p);
    put(g, 0x0C0, 0x0EEE0EEE);
    put(g, 0x0C2, 0);
    put(g, 0x0C3, 0x40C04020);
    put(g, 0x0C4, 0);
    for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    put(g, 0x101, 0x01760000);
    go(g);
    const float a = 64 / 255.0f, src[3] = {0x20 / 255.0f, 0x40 / 255.0f, 0xC0 / 255.0f};
    float mixed[4];
    for (uint32_t k = 0; k < 3; ++k) mixed[k] = src[k] * a + 1 * (1 - a);
    mixed[3] = a;
    CHECK(g.status().stop == pica::Stop::kNone && filled(mixed));
    const uint32_t programs = p.programs().size();
    put(g, 0x101, 0x01010000);
    put(g, 0x0C3, 0x80FFFFFF);
    put(g, 0x104, 0x8061);  // greater than 0x80: the alpha 0x80 fails
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(mixed));
    CHECK(p.programs().size() == programs + 1);  // the test is part of the program
    put(g, 0x104, 0x8071);  // greater or equal: kept
    go(g);
    const float white[4] = {1, 1, 1, 128 / 255.0f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(white));
    put(g, 0x104, 0x0071);  // greater or equal 0: the same program, its reference changed
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(white));
    CHECK(p.programs().size() == programs + 2);
    // The game's courtyard value 0x000000A0: the test off, its function field 10 (bit 7 not
    // listed; the game's lookup in sub_00313EE4 goes past its table): drawn as with the test off,
    // over a quad of alpha 0x40, so that the function read as Equal 0 would leave 0x40.
    put(g, 0x0C3, 0x40FFFFFF);
    put(g, 0x104, 0x0000);
    go(g);
    const float quarter[4] = {1, 1, 1, 0x40 / 255.0f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(quarter));
    put(g, 0x0C3, 0x80FFFFFF);
    put(g, 0x104, 0x00A0);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(white));
    put(g, 0x112, 0);
    put(g, 0x101, 0x01760000);
    go(g);
    CHECK(line_is(g.status(), "pica: STOP COLORBUFFER_READ (0x112) frame 0"));
  }

  // Round 093 (A230): the alpha test Never. The game's draw in the title's attract demo: stage 0
  // RGB primary colour x texture 0, alpha the primary's, TEXUNIT_CONFIG 0x00011000 (unit 0 off,
  // its other registers never set here), the test on with function 0. It changes no pixel: not
  // drawn (the colour buffer keeps the constant quad drawn first), no program built, no stop.
  // The same draw with the test Greater than stops at the unit; with the stencil test on, at the
  // stencil (fragment_ops() still runs); with a bit the page does not list, it is not taken as
  // Never: the draw stops at the unit, as without the test.
  {
    pica::Gpu g;
    draw(g, p);
    put(g, 0x0C0, 0x0EEE0EEE);
    put(g, 0x0C2, 0);
    put(g, 0x0C3, 0x60402010);
    for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    go(g);
    const float drawn[4] = {0x10 / 255.0f, 0x20 / 255.0f, 0x40 / 255.0f, 0x60 / 255.0f};
    CHECK(g.status().stop == pica::Stop::kNone && filled(drawn));
    const uint32_t programs = p.programs().size();
    put(g, 0x080, 0x00011000);
    put(g, 0x0C0, 0x0EE00E30);
    put(g, 0x0C2, 0x00000001);
    put(g, 0x104, 0x0001);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(drawn));
    CHECK(p.programs().size() == programs);
    put(g, 0x104, 0x0061);
    go(g);
    CHECK(line_is(g.status(), "pica: STOP TEXUNIT_CONFIG (0x080) frame 0"));
    pica::Gpu h;
    draw(h, p);
    for (uint32_t i = 1; i < 6; ++i) put(h, pica::texenv_reg(i), 0x0FFF0FFF);
    put(h, 0x080, 0x00011000);
    put(h, 0x0C0, 0x0EE00E30);
    put(h, 0x0C2, 0x00000001);
    put(h, 0x104, 0x0001);
    put(h, 0x105, 0x00000001);
    go(h);
    CHECK(line_is(h.status(), "pica: STOP STENCIL_TEST (0x105) frame 0"));
    pica::Gpu k;
    draw(k, p);
    for (uint32_t i = 1; i < 6; ++i) put(k, pica::texenv_reg(i), 0x0FFF0FFF);
    put(k, 0x080, 0x00011000);
    put(k, 0x0C0, 0x0EE00E30);
    put(k, 0x0C2, 0x00000001);
    put(k, 0x104, 0x00010001);
    go(k);
    CHECK(line_is(k.status(), "pica: STOP TEXUNIT_CONFIG (0x080) frame 0"));
  }

  // The stops of the fragment stage, in their order: the combiner's register, a texture unit,
  // fog (gas), the colour operation, the blend, the alpha test; and an unmapped colour alpha.
  {
    const uint32_t cases[][3] = {
        {0x0C8, 0x0FF10FFF, 0},  // stage 1 reads the fragment primary colour (lighting)
        {0x0C0, 0x0EE30EE3, 1},  // stage 0 reads texture 0, its unit disabled ...
        {0x0E0, 0x00000005, 2},  // ... with fog on: the texture first
        {0x0E0, 0x00000007, 3},  // gas
        {0x100, 0x00E40000, 3},  // a logic op
        {0x101, 0x01010005, 4},  // the blend equation 5 ("appear to" be Add: not relied on)
        {0x104, 0x00010061, 5},  // the alpha test with a bit the page does not list
        {0x104, 0x000000A1, 5},  // the alpha test on with bit 7, not listed
        // With the test off only the function and reference fields (bits 4-15) may be set: bits
        // 1-3 and bit 16 still stop, as with the test on.
        {0x104, 0x0000000E, 5},  // the alpha test off with bits 1-3, not listed
        {0x104, 0x000100A0, 5},  // the game's 0xA0 with bit 16, not listed
        {0x051, 0x1F0A0908, 6},  // the colour's alpha unmapped
    };
    const char* const want[] = {
        "pica: STOP TEXENV1_SOURCE (0x0C8) frame 0",
        "pica: STOP TEXUNIT_CONFIG (0x080) frame 0",
        "pica: STOP TEXUNIT_CONFIG (0x080) frame 0",
        "pica: STOP TEXENV_UPDATE_BUFFER (0x0E0) frame 0",
        "pica: STOP COLOR_OPERATION (0x100) frame 0",
        "pica: STOP BLEND_FUNC (0x101) frame 0",
        "pica: STOP FRAGOP_ALPHA_TEST (0x104) frame 0",
        "pica: STOP FRAGOP_ALPHA_TEST (0x104) frame 0",
        "pica: STOP FRAGOP_ALPHA_TEST (0x104) frame 0",
        "pica: STOP FRAGOP_ALPHA_TEST (0x104) frame 0",
        "pica: STOP SH_OUTMAP_O0 (0x050) frame 0"};
    for (uint32_t n = 0; n < sizeof cases / sizeof *cases; ++n) {
      pica::Gpu g;
      draw(g, p);
      for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
      if (n == 2) put(g, 0x0C0, 0x0EE30EE3);
      put(g, cases[n][0], cases[n][1]);
      go(g);
      if (!line_is(g.status(), want[n])) printf("case %u\n", n);
      CHECK(line_is(g.status(), want[n]));
    }
  }

  // Round 100 (A291, A292): the game's crawlspace draw, lighting off (LIGHTING_ENABLE0 0,
  // LIGHTING_ENABLE1 1), stage 0 Replace of the constant, stage 1 RGB Replace of previous and
  // alpha previous x source 1 (the fragment primary colour), stages 2-5 passing it on. Its colour
  // is drawn and its alpha not written: the buffer keeps the alpha a plain draw left. With its
  // alpha writes masked the buffer joins no list; with them on it does, and a later blend that
  // reads the destination alpha on the colour channels stops by name, as does a read of its
  // bytes as indices, as depth or as a colour buffer laid another way; one that reads it on the
  // alpha half only is drawn. What still stops at stage 1: the alpha test or a blend of the
  // source alpha on that draw, lighting on, the two registers disagreeing, a colour channel that
  // depends on source 1 and reaches a pixel (the next block).
  {
    const char kReads[] = "reads a colour buffer's alpha left unknown by lighting off";
    const float plain[4] = {0xC0 / 255.0f, 0xB0 / 255.0f, 0xA0 / 255.0f, 0x30 / 255.0f};
    const float kept[4] = {0x80 / 255.0f, 0x40 / 255.0f, 0x20 / 255.0f, 0x30 / 255.0f};
    // `lit`: the crawlspace draw; else the plain draw of constant 0x30A0B0C0.
    auto setup = [&p](pica::Gpu& g, bool lit) {
      draw(g, p);
      put(g, 0x0C0, 0x0EEE0EEE);
      put(g, 0x0C2, 0);
      put(g, 0x0C3, lit ? 0xFF204080 : 0x30A0B0C0);
      for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
      if (lit) {
        put(g, 0x08F, 0);
        put(g, 0x1C6, 1);
        put(g, 0x0C8, 0x0E1F0E1F);
        put(g, 0x0CA, 0x00010000);
      }
    };
    auto refused = [&p](pica::Gpu& g, const char* line, const char* why) {
      if (!line_is(g.status(), line)) return false;
      if (why == nullptr) return p.stop_case() == nullptr;
      if (p.stop_case() == nullptr) return false;
      char want[192];  // the line's register, then the case
      snprintf(want, sizeof want, "%s", line + strlen("pica: STOP "));
      *strstr(want, " frame 0") = 0;
      const size_t n = strlen(want);
      snprintf(want + n, sizeof want - n, " %s", why);
      if (strcmp(p.stop_case(), want) != 0) printf("stop case: %s\n", p.stop_case());
      return strcmp(p.stop_case(), want) == 0;
    };
    const uint32_t blend_dst_alpha = 0x01860000;  // RGB: source alpha, destination alpha
    pica::Gpu g;
    setup(g, false);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && filled(plain));
    // Alpha writes masked (DEPTH_COLOR_MASK bit 11 clear): drawn, the buffer on no list, so a
    // blend of the destination alpha afterwards is drawn too.
    pica::Gpu m;
    setup(m, true);
    put(m, 0x107, 0x0700);
    go(m);
    CHECK(m.status().stop == pica::Stop::kNone && filled(kept));
    pica::Gpu r;
    setup(r, false);
    put(r, 0x101, blend_dst_alpha);
    go(r);
    CHECK(r.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
    go(g);  // the plain colour back
    CHECK(g.status().stop == pica::Stop::kNone && filled(plain));
    // Alpha writes on: the colour drawn, the alpha kept.
    pica::Gpu l;
    setup(l, true);
    go(l);
    CHECK(l.status().stop == pica::Stop::kNone && p.stop_case() == nullptr && filled(kept));
    // A plain draw whose blend reads the destination alpha on the alpha half only (RGB source
    // alpha, One; alpha the same): drawn.
    pica::Gpu a;
    setup(a, false);
    put(a, 0x101, 0x16160000);
    go(a);
    CHECK(a.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
    // The later readers.
    const struct {
      uint32_t reg, value;
      const char* line;
    } readers[] = {
        {0x101, blend_dst_alpha, "pica: STOP BLEND_FUNC (0x101) frame 0"},
        {0x101, 0x01960000, "pica: STOP BLEND_FUNC (0x101) frame 0"},  // one minus dst alpha
        {0x227, 0x80010000, "pica: STOP INDEXBUFFER_CONFIG (0x227) frame 0"},  // at kColour
        {0x11C, kColour >> 3, "pica: STOP DEPTHBUFFER_LOC (0x11C) frame 0"},
        {0x11D, (kColour + 0x200) >> 3, "pica: STOP COLORBUFFER_LOC (0x11D) frame 0"},
        // round 150 upkeep (review 193): the vertex array at kColour (base 0x18010000)
        {0x203, kColour - 0x18010000, "pica: STOP ATTRIBBUFFER0_OFFSET (0x203) frame 0"},
    };
    for (const auto& rd : readers) {
      pica::Gpu h;
      setup(h, false);
      put(h, rd.reg, rd.value);
      go(h);
      CHECK(refused(h, rd.line, kReads));
    }
    // Round 153 (profile.h): while profile::on, the count path's glGetQueryObjectuiv is counted
    // with its time (the first reader's draw goes through it); while off, nothing is.
    {
      profile::reset();
      pica::Gpu h;
      setup(h, false);
      put(h, 0x101, blend_dst_alpha);
      profile::on = true;
      go(h);
      profile::on = false;
      CHECK(refused(h, readers[0].line, kReads));
      printf("count path: %llu queries, %llu ns\n", (unsigned long long)profile::query_count,
             (unsigned long long)profile::query_ns);
      const uint64_t counted = profile::query_count;
      CHECK(counted >= 1 && profile::query_ns > 0);
      pica::Gpu o;
      setup(o, false);
      put(o, 0x101, blend_dst_alpha);
      go(o);
      CHECK(refused(o, readers[0].line, kReads) && profile::query_count == counted);
    }
    // Round 118 (A360): for the blend the record is per pixel. A plain draw over the left half
    // writes its alpha there: a blend of the destination alpha over the left half is drawn
    // (source alpha, destination alpha on RGB, the left half holding the plain colour: twice
    // the colour times 0x30), over the whole quad it still stops (the right half is the lit
    // draw's). With a depth test the count is the fragments that pass it: after a lit draw at
    // depth 0.5, the blend at depth 0.5 with Less is drawn and changes nothing, with Greater or
    // equal it stops. A plain draw over the whole quad, then the blend: drawn.
    {
      const float left[4][8] = {{-1, -1, -0.5f, 1, 0, 0, 0, 0},
                                {0, -1, -0.5f, 1, 0, 0, 0, 0},
                                {0, 1, -0.5f, 1, 0, 0, 0, 0},
                                {-1, 1, -0.5f, 1, 0, 0, 0, 0}};
      memcpy(vram + (0x18010300 - pica::kVramPhysical), left, sizeof left);
      // Every pixel of columns [x0, x1) within 1 of `want`.
      auto columns = [](uint32_t x0, uint32_t x1, const float want[4]) {
        uint8_t px[16 * 16 * 4];
        glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
        for (uint32_t i = 0; i < sizeof px; ++i)
          if (i / 4 % 16 >= x0 && i / 4 % 16 < x1 && !close(px[i], want[i % 4])) {
            printf("pixel %u channel %u: %u, want %.4f\n", i / 4, i % 4, px[i], want[i % 4] * 255);
            return false;
          }
        return true;
      };
      go(g);  // the plain colour, its alpha 0x30 written
      go(l);  // the lit draw: its colour, the alpha 0x30 kept
      CHECK(l.status().stop == pica::Stop::kNone && filled(kept));
      pica::Gpu x;
      setup(x, false);
      put(x, 0x203, 0x300);
      go(x);
      CHECK(x.status().stop == pica::Stop::kNone && columns(0, 8, plain) && columns(8, 16, kept));
      pica::Gpu y;
      setup(y, false);
      put(y, 0x203, 0x300);
      put(y, 0x101, blend_dst_alpha);
      go(y);
      float twice[4];
      for (uint32_t c = 0; c < 3; ++c) twice[c] = 2 * plain[c] * plain[3];
      twice[3] = plain[3];
      CHECK(y.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
      CHECK(columns(0, 8, twice) && columns(8, 16, kept));
      pica::Gpu z;
      setup(z, false);
      put(z, 0x101, blend_dst_alpha);
      go(z);
      CHECK(refused(z, "pica: STOP BLEND_FUNC (0x101) frame 0", kReads));
      CHECK(columns(0, 8, twice) && columns(8, 16, kept));  // not drawn
      pica::Gpu lit;
      setup(lit, true);
      put(lit, 0x107, 0x1F11);  // depth test Always, depth written
      go(lit);
      CHECK(lit.status().stop == pica::Stop::kNone && filled(kept));
      pica::Gpu less;
      setup(less, false);
      put(less, 0x101, blend_dst_alpha);
      put(less, 0x107, 0x0F41);  // Less: the quad's depth 0.5 fails everywhere
      go(less);
      CHECK(less.status().stop == pica::Stop::kNone && p.stop_case() == nullptr && filled(kept));
      put(less, 0x107, 0x0F71);  // Greater or equal: passes
      go(less);
      CHECK(refused(less, "pica: STOP BLEND_FUNC (0x101) frame 0", kReads));
      go(g);  // the plain draw over all of it
      CHECK(g.status().stop == pica::Stop::kNone && filled(plain));
      pica::Gpu w;
      setup(w, false);
      put(w, 0x101, blend_dst_alpha);
      go(w);
      CHECK(w.status().stop == pica::Stop::kNone && p.stop_case() == nullptr && filled(twice));
      // Review 203's cases (the falsifier's E1-E7, non-blocker 1): the count's alpha test; the
      // record kept when the pair is written back and loaded again, and when it is evicted and
      // loaded into another slot; kept by a draw with its alpha writes off, by a lit draw that
      // fails its depth test (nothing recorded), by a draw whose alpha half takes the
      // destination; a blended lit draw records 1 (the record not blended). E8 (non-blocker 2):
      // a colour buffer at the listed address with other sizes stops.
      const char kBl[] = "pica: STOP BLEND_FUNC (0x101) frame 0";
      go(l);
      CHECK(l.status().stop == pica::Stop::kNone && filled(kept));
      {  // E1: the count's alpha test
        pica::Gpu at;
        setup(at, false);
        put(at, 0x101, blend_dst_alpha);
        put(at, 0x104, 0x8061);  // Greater than 0x80: 0x30 fails everywhere
        go(at);
        CHECK(at.status().stop == pica::Stop::kNone && p.stop_case() == nullptr && filled(kept));
        put(at, 0x104, 0x3071);  // GEqual 0x30: passes
        go(at);
        CHECK(refused(at, kBl, kReads));
      }
      {  // E2: the pair written back, dropped and loaded again (another depth buffer)
        pica::Gpu mv;
        setup(mv, false);
        put(mv, 0x111, 1);
        put(mv, 0x11C, 0x18040000 >> 3);
        put(mv, 0x107, 0x0000);
        go(mv);
        put(mv, 0x111, 1);
        if (mv.status().stop != pica::Stop::kNone) printf("mv stop id 0x%X case %s\n", mv.status().id, p.stop_case() ? p.stop_case() : "-");
        CHECK(mv.status().stop == pica::Stop::kNone);
        pica::Gpu bk;
        setup(bk, false);
        put(bk, 0x101, blend_dst_alpha);
        go(bk);
        CHECK(refused(bk, kBl, kReads));
        CHECK(filled(kept));
      }
      {  // E3: kColour evicted by four other buffers, then loaded into another slot
        for (uint32_t k = 0; k < 4; ++k) {
          pica::Gpu o;
          setup(o, false);
          put(o, 0x111, 1);
          put(o, 0x11D, (0x18050000 + k * 0x1000) >> 3);
          put(o, 0x11C, (0x18060000 + k * 0x1000) >> 3);
          go(o);
          put(o, 0x111, 1);
          CHECK(o.status().stop == pica::Stop::kNone && filled(plain));
        }
        pica::Gpu bk;
        setup(bk, false);
        put(bk, 0x101, blend_dst_alpha);
        go(bk);
        CHECK(refused(bk, kBl, kReads));
        pica::Gpu x2;
        setup(x2, false);
        put(x2, 0x203, 0x300);
        go(x2);
        CHECK(x2.status().stop == pica::Stop::kNone && columns(0, 8, plain) && columns(8, 16, kept));
        pica::Gpu y2;
        setup(y2, false);
        put(y2, 0x203, 0x300);
        put(y2, 0x101, blend_dst_alpha);
        go(y2);
        CHECK(y2.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
        CHECK(columns(0, 8, twice) && columns(8, 16, kept));
        pica::Gpu z2;
        setup(z2, false);
        put(z2, 0x101, blend_dst_alpha);
        go(z2);
        CHECK(refused(z2, kBl, kReads));
      }
      {  // E4: a draw with its alpha write off over the listed buffer leaves the record
        pica::Gpu na;
        setup(na, false);
        put(na, 0x107, 0x0700);  // RGB writes only
        go(na);
        CHECK(na.status().stop == pica::Stop::kNone);
        pica::Gpu bk;
        setup(bk, false);
        put(bk, 0x101, blend_dst_alpha);
        go(bk);
        CHECK(refused(bk, kBl, kReads));
      }
      {  // E5: a lit draw that fails its depth test records nothing
        pica::Gpu pl;
        setup(pl, false);
        put(pl, 0x107, 0x1F11);  // plain at depth 0.5, Always, depth written: record 0 everywhere
        go(pl);
        CHECK(pl.status().stop == pica::Stop::kNone && filled(plain));
        pica::Gpu lt;
        setup(lt, true);
        put(lt, 0x107, 0x0F41);  // lit, Less: 0.5 < 0.5 fails everywhere, nothing written
        go(lt);
        CHECK(lt.status().stop == pica::Stop::kNone && filled(plain));
        pica::Gpu bk;
        setup(bk, false);
        put(bk, 0x101, blend_dst_alpha);
        go(bk);
        CHECK(bk.status().stop == pica::Stop::kNone && p.stop_case() == nullptr && filled(twice));
      }
      {  // E6: a lit draw with a blend (constant alpha, one minus it) records 1
        pica::Gpu pl;
        setup(pl, false);
        go(pl);
        CHECK(pl.status().stop == pica::Stop::kNone && filled(plain));
        pica::Gpu lt;
        setup(lt, true);
        put(lt, 0x101, 0x01DC0000);
        put(lt, 0x103, 0x20000000);
        go(lt);
        CHECK(lt.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
        pica::Gpu bk;
        setup(bk, false);
        put(bk, 0x101, blend_dst_alpha);
        go(bk);
        CHECK(refused(bk, kBl, kReads));
      }
      {  // E7: a plain draw whose alpha half is (destination alpha, Zero) leaves the record
        go(l);
        CHECK(l.status().stop == pica::Stop::kNone);
        pica::Gpu da;
        setup(da, false);
        put(da, 0x101, 0x08010000);
        go(da);
        CHECK(da.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
        pica::Gpu bk;
        setup(bk, false);
        put(bk, 0x101, blend_dst_alpha);
        go(bk);
        CHECK(refused(bk, kBl, kReads));
      }
      {  // E8: the listed address drawn as a buffer of another size
        pica::Gpu sz;
        setup(sz, false);
        put(sz, 0x11E, 1u << 24 | 15 << 12 | 8);
        put(sz, 0x06E, 1u << 24 | 15 << 12 | 8);
        go(sz);
        CHECK(refused(sz, "pica: STOP COLORBUFFER_LOC (0x11D) frame 0", kReads));
      }
    }
    // What still stops at stage 1 on the lit draw.
    const char kShown[] = "with lighting off reaches the alpha test or the blend's colour";
    const char kColourOf[] = "with lighting off reaches a colour";
    const char kStage1[] = "pica: STOP TEXENV1_SOURCE (0x0C8) frame 0";
    const struct {
      uint32_t reg, value;
      const char* why;
    } shown[] = {
        {0x104, 0x8061, kShown},             // the alpha test Greater than
        {0x101, 0x01760000, kShown},         // RGB source alpha, one minus source alpha
        {0x08F, 1, nullptr},                 // lighting on
        {0x1C6, 0, nullptr},                 // LIGHTING_ENABLE1 says on
        {0x0CA, 0x00010001, kColourOf},      // RGB Modulate(previous, source 1), on every pixel
        {0x0D1, 0x00000002, kColourOf},      // stage 2 RGB Replace of previous's alpha
    };
    for (uint32_t n = 0; n < sizeof shown / sizeof *shown; ++n) {
      pica::Gpu h;
      setup(h, true);
      put(h, shown[n].reg, shown[n].value);
      go(h);
      if (!refused(h, kStage1, shown[n].why)) printf("stage 1 case %u\n", n);
      CHECK(refused(h, kStage1, shown[n].why));
    }
    // Round 150 upkeep (review 193, falsifier M9): four buffers fit the list. kColour is listed
    // (the lit draw above); lit draws into three more colour buffers (each change of buffer
    // between two FRAMEBUFFER_FLUSHes, as E3 does) list them, drawn; a fifth
    // stops by name at COLORBUFFER_LOC before anything is drawn (Pipeline::draw's guard keeps
    // unknown_[4] in bounds).
    for (uint32_t k = 0; k < 4; ++k) {
      pica::Gpu u;
      setup(u, true);
      put(u, 0x111, 1);
      put(u, 0x11D, (0x18080000 + k * 0x1000) >> 3);
      go(u);
      put(u, 0x111, 1);
      if (k < 3) {
        CHECK(u.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
      } else {
        CHECK(refused(u, "pica: STOP COLORBUFFER_LOC (0x11D) frame 0",
                      "is a fifth colour buffer left with an unknown alpha"));
      }
    }
  }

  // A291's colour channels: the game's draw at the Lost Woods' entrance from Goron City
  // (recording 20261202-222625, frame 83151), lighting off, stage 0 RGB Modulate(source 1,
  // constant), alpha Replace of the constant, stages 1-5 passing it on, the depth test Less
  // without depth writes (DEPTH_COLOR_MASK 0x0F41, as the game's). Over the plain quad drawn
  // first at the same depth with depth writes on (Always), no fragment passes: no stop, the
  // buffer as the plain quad left it. The depth test Always, or Greater or equal: every
  // fragment passes, and the draw stops at stage 0, the buffer still unchanged. Its alpha
  // known, the alpha test that keeps none (Greater than 0xFF) leaves no fragment either; one
  // that keeps all stops. An alpha that depends on source 1 too, with the alpha test on: stops
  // as A291's alpha does. Lighting on: stops plainly.
  {
    const float plain[4] = {0xC0 / 255.0f, 0xB0 / 255.0f, 0xA0 / 255.0f, 0x30 / 255.0f};
    const char kStage0[] = "pica: STOP TEXENV0_SOURCE (0x0C0) frame 0";
    // Its own targets and pipeline: the block above ended in a fifth colour buffer, refused.
    targets::Targets tw(vram);
    pipeline::Pipeline pw(tw, vram, fcram);
    auto setup = [&pw](pica::Gpu& g, bool lit, uint32_t depth) {
      draw(g, pw);
      put(g, 0x0C0, lit ? 0x0EEE0EE1u : 0x0EEE0EEEu);
      put(g, 0x0C2, lit ? 0x00000001u : 0u);
      put(g, 0x0C3, lit ? 0x80FFFFFFu : 0x30A0B0C0u);
      for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
      put(g, 0x08F, 0);
      put(g, 0x1C6, lit ? 1 : 0);
      put(g, 0x107, depth);
    };
    auto stopped = [&pw](pica::Gpu& g, const char* line, const char* why) {
      if (!line_is(g.status(), line) || pw.stop_case() == nullptr) return false;
      char want[192];
      snprintf(want, sizeof want, "%s", line + strlen("pica: STOP "));
      *strstr(want, " frame 0") = 0;
      const size_t n = strlen(want);
      snprintf(want + n, sizeof want - n, " %s", why);
      if (strcmp(pw.stop_case(), want) != 0) printf("stop case: %s\n", pw.stop_case());
      return strcmp(pw.stop_case(), want) == 0;
    };
    const char kColour[] = "with lighting off reaches a colour";
    const struct {
      uint32_t depth, reg, value;  // DEPTH_COLOR_MASK, and one more register (0: none)
      const char* why;             // nullptr: no stop
    } cases[] = {
        {0x0F41, 0, 0, nullptr},                // Less, behind the plain quad: nothing passes
        {0x0F11, 0, 0, kColour},                // Always
        {0x0F71, 0, 0, kColour},                // Greater or equal: equal depth passes
        {0x0F00, 0, 0, kColour},                // no depth test
        {0x0F11, 0x104, 0xFF61, nullptr},       // the alpha test Greater than 0xFF keeps none
        {0x0F11, 0x104, 0x0071, kColour},       // Greater or equal 0: keeps all
        {0x0F11, 0x0C0, 0x0EE10EE1, nullptr},   // alpha source 1 too, no alpha test: stops
        {0x0F11, 0x08F, 1, nullptr},            // lighting on
    };
    for (uint32_t n = 0; n < sizeof cases / sizeof *cases; ++n) {
      pica::Gpu g;
      setup(g, false, 0x1F11);  // depth test Always, depth writes on
      go(g);
      CHECK(g.status().stop == pica::Stop::kNone && filled(plain));
      pica::Gpu h;
      setup(h, true, cases[n].depth);
      if (cases[n].reg != 0) put(h, cases[n].reg, cases[n].value);
      go(h);
      bool ok;
      if (n == 6) ok = stopped(h, kStage0, kColour);
      else if (n == 7) ok = line_is(h.status(), kStage0) && pw.stop_case() == nullptr;
      else if (cases[n].why == nullptr) ok = h.status().stop == pica::Stop::kNone;
      else ok = stopped(h, kStage0, cases[n].why);
      if (!ok) printf("woods case %u\n", n);
      CHECK(ok);
      CHECK(filled(plain));
    }
    // The alpha source 1 too with the alpha test on: the alpha test would decide by the
    // stand-in, so it stops before anything is drawn, whatever the depth test.
    pica::Gpu a;
    setup(a, true, 0x0F41);
    put(a, 0x0C0, 0x0EE10EE1);
    put(a, 0x104, 0x0061);
    go(a);
    CHECK(stopped(a, kStage0, "with lighting off reaches the alpha test or the blend's colour"));
    // The alpha source 1 too, no alpha test, the blend reading the source alpha (RGB Source
    // alpha, One minus source alpha): the colour's query decides, not A291's alpha-only block.
    // Behind the plain quad (Less), nothing passes: no stop, the buffer unchanged.
    {
      pica::Gpu g;
      setup(g, false, 0x1F11);
      go(g);
      CHECK(g.status().stop == pica::Stop::kNone && filled(plain));
      pica::Gpu b;
      setup(b, true, 0x0F41);
      put(b, 0x0C0, 0x0EE10EE1);
      put(b, 0x101, 0x01760000);
      go(b);
      CHECK(b.status().stop == pica::Stop::kNone && pw.stop_case() == nullptr);
      CHECK(filled(plain));
    }
    // A draw that stops by name writes no depth either. The plain quad at depth 0.5 (depth map
    // scale 0, offset 0.5); the woods draw at 0.25 with the depth test Always and depth writes on
    // stops; then a quad of another colour at 0.5 with the depth test Equal passes only where
    // the depth is still 0.5, that is everywhere.
    {
      const float other[4] = {0x10 / 255.0f, 0x20 / 255.0f, 0x30 / 255.0f, 0x40 / 255.0f};
      auto at = [](pica::Gpu& g, uint32_t offset) {
        put(g, 0x04C, 1);
        put(g, 0x04D, 0);
        put(g, 0x04E, offset);
      };
      pica::Gpu g;
      setup(g, false, 0x1F11);
      at(g, 0x3E0000);  // 0.5
      go(g);
      CHECK(g.status().stop == pica::Stop::kNone && filled(plain));
      pica::Gpu w;
      setup(w, true, 0x1F11);
      at(w, 0x3D0000);  // 0.25
      go(w);
      CHECK(stopped(w, kStage0, kColour));
      pica::Gpu e;
      setup(e, false, 0x0F21);  // Equal, no depth write
      put(e, 0x0C3, 0x40302010);
      at(e, 0x3E0000);
      go(e);
      CHECK(e.status().stop == pica::Stop::kNone && filled(other));
    }
  }
  CHECK(glGetError() == GL_NO_ERROR);
  return pass("fragment");
}
