// Link against the host replay without held repeats. Record draws before
// instancing.
#include "egl.h"
#include "pipeline.h"
#include "replay.h"
#include "scene.h"
#include "targets.h"
#include <GLES3/gl32.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>

static Scene scene;
static uint8_t *data;
static std::map<unsigned, std::string> vs, fs;
extern "C" void __real_glLinkProgram(GLuint);
extern "C" void __wrap_glLinkProgram(GLuint p) {
  GLuint shaders[2];
  GLsizei n;
  glGetAttachedShaders(p, 2, &n, shaders);
  for (int i = 0; i < n; i++) {
    GLint type, len;
    glGetShaderiv(shaders[i], GL_SHADER_TYPE, &type);
    glGetShaderiv(shaders[i], GL_SHADER_SOURCE_LENGTH, &len);
    std::vector<char> src(len);
    glGetShaderSource(shaders[i], len, nullptr, src.data());
    (type == GL_VERTEX_SHADER ? vs : fs)[p] = src.data();
  }
  __real_glLinkProgram(p);
}
static GLuint target;
static bool sequence, lower;
static std::string folder;
static bool saved[MaxPrograms];
static int query(GLenum e) {
  GLint v;
  glGetIntegerv(e, &v);
  return v;
}
static int reserve(int bytes, int align = 4) {
  int off = (scene.bytes + align - 1) & -align;
  scene.bytes = off + bytes;
  TEST(scene.bytes <= 32 * 1024 * 1024);
  return off;
}
static void copy_buffer(GLenum target, intptr_t at, int bytes, void *out) {
  void *p = glMapBufferRange(target, at, bytes, GL_MAP_READ_BIT);
  TEST(p);
  memcpy(out, p, bytes);
  TEST(glUnmapBuffer(target));
}
static int texture(int unit) {
  glActiveTexture(GL_TEXTURE0 + unit);
  GLuint id = query(GL_TEXTURE_BINDING_2D), sam = query(GL_SAMPLER_BINDING);
  TEST(id && sam);
  Texture t = {};
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &t.w);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &t.h);
  glGetSamplerParameteriv(sam, GL_TEXTURE_MIN_FILTER, &t.min);
  glGetSamplerParameteriv(sam, GL_TEXTURE_MAG_FILTER, &t.mag);
  glGetSamplerParameteriv(sam, GL_TEXTURE_WRAP_S, &t.s);
  glGetSamplerParameteriv(sam, GL_TEXTURE_WRAP_T, &t.t);
  glGetSamplerParameteriv(sam, GL_TEXTURE_MIN_LOD, &t.lo);
  glGetSamplerParameteriv(sam, GL_TEXTURE_MAX_LOD, &t.hi);
  TEST(t.w > 0 && t.h > 0 && t.hi >= 0 && t.hi < 12);
  GLuint old = query(GL_READ_FRAMEBUFFER_BINDING), fb;
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
  int start = scene.bytes;
  for (int i = 0; i <= t.hi; i++) {
    int w = std::max(1, t.w >> i), h = std::max(1, t.h >> i);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, id, i);
    TEST(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) ==
         GL_FRAMEBUFFER_COMPLETE);
    int off = reserve(w * h * 4);
    if (!i)
      t.offset = off;
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, data + off);
    TEST(glGetError() == GL_NO_ERROR);
  }
  glBindFramebuffer(GL_READ_FRAMEBUFFER, old);
  glDeleteFramebuffers(1, &fb);
  for (int i = 0; i < scene.textures; i++) {
    auto &o = scene.t[i];
    if (!memcmp(&o, &t, sizeof(t) - 4) &&
        !memcmp(data + o.offset, data + t.offset, scene.bytes - t.offset)) {
      scene.bytes = start;
      return i;
    }
  }
  TEST(scene.textures < MaxTextures);
  scene.t[scene.textures] = t;
  return scene.textures++;
}
static void attributes(unsigned pr, int count, int offset) {
  int old = query(GL_ARRAY_BUFFER_BINDING);
  for (int i = 0; i < 8; i++) {
    if (glGetAttribLocation(pr, ("v" + std::to_string(i)).c_str()) < 0)
      continue;
    auto get = [i](GLenum e) {
      int x;
      glGetVertexAttribiv(i, e, &x);
      return x;
    };
    float val[4] = {0, 0, 0, 1};
    int dim = 0, stride = 0, type = 0, size = 0;
    std::vector<uint8_t> v;
    if (!get(GL_VERTEX_ATTRIB_ARRAY_ENABLED))
      glGetVertexAttribfv(i, GL_CURRENT_VERTEX_ATTRIB, val);
    else {
      TEST(!get(GL_VERTEX_ATTRIB_ARRAY_NORMALIZED));
      dim = get(GL_VERTEX_ATTRIB_ARRAY_SIZE);
      stride = get(GL_VERTEX_ATTRIB_ARRAY_STRIDE);
      type = get(GL_VERTEX_ATTRIB_ARRAY_TYPE);
      TEST(type == GL_BYTE || type == GL_UNSIGNED_BYTE || type == GL_SHORT ||
           type == GL_FLOAT);
      size = type == GL_SHORT ? 2 : type == GL_FLOAT ? 4 : 1;
      void *ptr;
      glGetVertexAttribPointerv(i, GL_VERTEX_ATTRIB_ARRAY_POINTER, &ptr);
      glBindBuffer(GL_ARRAY_BUFFER, get(GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING));
      v.resize((count - 1) * stride + size * dim);
      copy_buffer(GL_ARRAY_BUFFER, (intptr_t)ptr, v.size(), v.data());
    }
    for (int j = 0; j < count; j++) {
      for (int k = 0; k < dim; k++) {
        const auto *q = v.data() + j * stride + k * size;
        if (type == GL_FLOAT)
          memcpy(&val[k], q, 4);
        else if (type == GL_SHORT) {
          int16_t x;
          memcpy(&x, q, 2);
          val[k] = x;
        } else
          val[k] = type == GL_BYTE ? int(int8_t(*q)) : int(*q);
      }
      memcpy(data + offset + j * Stride + i * 16, val, 16);
    }
  }
  glBindBuffer(GL_ARRAY_BUFFER, old);
}
extern "C" void __real_glDrawRangeElements(GLenum, GLuint, GLuint, GLsizei,
                                           GLenum, const void *);
extern "C" void __wrap_glDrawRangeElements(GLenum m, GLuint a, GLuint b,
                                           GLsizei n, GLenum t, const void *p) {
  if (sequence && scene.frame) {
    int viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    if (viewport[2] == Width && viewport[3] == (lower ? Height : 640)) {
      __real_glDrawRangeElements(m, a, b, n, t, p);
      return;
    }
  }
  if (scene.frame) {
    TEST(scene.draws < MaxDraws && t == GL_UNSIGNED_SHORT && a == 0 && n > 0);
    GLuint fb = query(GL_DRAW_FRAMEBUFFER_BINDING);
    TEST(!scene.draws || target == fb);
    target = fb;
    Draw &d = scene.d[scene.draws++];
    int pr = query(GL_CURRENT_PROGRAM);
    TEST(pr > 0 && pr < MaxPrograms && !vs[pr].empty() && !fs[pr].empty());
    if (!saved[pr])
      for (int stage = 0; stage < 2; stage++) {
        auto f = fopen(
            (folder + std::to_string(pr) + (stage ? ".frag" : ".vert")).c_str(),
            "w");
        TEST(f);
        fputs((stage ? fs : vs)[pr].c_str(), f);
        fclose(f);
      }
    saved[pr] = true;
    int v[4];
    glGetIntegerv(GL_VIEWPORT, v);
    TEST(v[0] == 0 && v[1] == 0 && v[2] == Width &&
         v[3] == (lower ? 640 : Height) && glIsEnabled(GL_DEPTH_TEST) &&
         !glIsEnabled(GL_SCISSOR_TEST) && query(GL_FRONT_FACE) == GL_CCW &&
         query(GL_CULL_FACE_MODE) == GL_BACK);
    GLboolean mask[4];
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    d.state = {pr,
               int(m),
               glIsEnabled(GL_CULL_FACE),
               query(GL_DEPTH_FUNC),
               query(GL_DEPTH_WRITEMASK),
               glIsEnabled(GL_BLEND),
               query(GL_BLEND_SRC_RGB),
               query(GL_BLEND_DST_RGB),
               query(GL_BLEND_SRC_ALPHA),
               query(GL_BLEND_DST_ALPHA),
               query(GL_BLEND_EQUATION_RGB),
               query(GL_BLEND_EQUATION_ALPHA),
               mask[0] + 2 * mask[1] + 4 * mask[2] + 8 * mask[3]};
    d.count = n;
    d.index = reserve(n * 2);
    copy_buffer(GL_ELEMENT_ARRAY_BUFFER, (intptr_t)p, n * 2, data + d.index);
    d.vertex = reserve((b + 1) * Stride, 16);
    attributes(pr, b + 1, d.vertex);
    d.uniform = reserve(Block, 256);
    int u = 0;
    auto field = [&](const char *name, int num) {
      for (int i = 0; i < num; i++, u++) {
        std::string key = name;
        if (num > 1)
          key += "[" + std::to_string(i) + "]";
        int loc = glGetUniformLocation(pr, key.c_str());
        if (loc < 0)
          continue;
        void *dest = data + d.uniform + u * 16;
        if (!strcmp(name, "pica_b"))
          glGetUniformiv(pr, loc, (int *)dest);
        else
          glGetUniformfv(pr, loc, (float *)dest);
      }
    };
    field("c", 96);
    field("pica_const", 6);
    field("pica_fog_lut", 64);
    field("pica_fog_colour", 1);
    field("pica_bias", 3);
    field("pica_depth", 1);
    field("pica_squash", 1);
    field("pica_b", 1);
    field("pica_alpha_ref", 1);
    int old = query(GL_ACTIVE_TEXTURE);
    for (int i = 0; i < 3; i++) {
      int loc = glGetUniformLocation(
          pr, ("pica_sampler" + std::to_string(i)).c_str());
      d.tex[i] = -1;
      if (loc >= 0) {
        int unit;
        glGetUniformiv(pr, loc, &unit);
        d.tex[i] = texture(unit);
      }
    }
    glActiveTexture(old);
    TEST(glGetError() == GL_NO_ERROR);
  }
  __real_glDrawRangeElements(m, a, b, n, t, p);
}
int main(int argc, char **argv) {
  lower = argc == 2 && !strcmp(argv[1], "lower");
  TEST(lower || argc == 3 || (argc == 4 && !strcmp(argv[3], "sequence")));
  sequence = argc == 4;
  folder = sequence ? "build/vk/sequence/" : "build/vk/raw/";
  if (lower) {
    sequence = true;
    folder = "build/vk/lower/";
  }
  const char *why;
  TEST(headless::open(&why));
  targets::native_screens = targets::twice_screens = true;
  pipeline::levers = pipeline::kLeverHud | pipeline::kLeverDirect;
  uint32_t first;
  auto *s = session_open_state(lower ? "build/vk/sequence/live.state" : argv[1],
                               &first);
  TEST(s);
  if (lower) {
    FILE *records = fopen("build/vk/sequence/replay.dat", "rb");
    TEST(records && first == 9900);
    data = (uint8_t *)calloc(1, 32 * 1024 * 1024);
    TEST(data);
    for (unsigned k = first; k < 10080; ++k) {
      uint32_t h[2];
      TEST(fread(h, sizeof h, 1, records) && h[0] == k && h[1] < 32 << 20);
      std::vector<uint8_t> v(h[1]);
      TEST(fread(v.data(), v.size(), 1, records));
      memset(data, 0, scene.bytes);
      scene = {};
      scene.frame = k;
      TEST(!session_frame(s, v.data(), h[1], k, nullptr));
      TEST(bool(scene.draws) == bool(k % 2));
      if (!scene.draws)
        continue;
      auto *out = fopen((folder + std::to_string(k) + ".bin").c_str(), "wb");
      TEST(out && fwrite(&scene, sizeof scene, 1, out) &&
           fwrite(data, scene.bytes, 1, out) && !fclose(out));
      printf("%u lower %d draws %d textures\n", k, scene.draws, scene.textures);
    }
    free(data);
    fclose(records);
    session_close(s);
    return 0;
  }
  FILE *i = fopen((std::string(argv[2]) + "/index.bin").c_str(), "rb"),
       *d = fopen((std::string(argv[2]) + "/capture.bin").c_str(), "rb");
  TEST(i && d);
  uint32_t h[4];
  TEST(fread(h, 16, 1, i));
  FILE *records =
      sequence ? fopen((folder + "replay.dat").c_str(), "wb") : nullptr;
  TEST(!sequence || records);
  int captured = 0;
  while (fread(h, 16, 1, i) && h[0] <= (sequence ? 10079u : 10000u)) {
    if (h[0] < first)
      continue;
    std::vector<uint8_t> v(h[1]);
    TEST(h[3] == 0 && !fseek(d, h[2], SEEK_SET));
    TEST(fread(v.data(), h[1], 1, d));
    if (sequence && h[0] >= 9900) {
      TEST(h[0] == 9900u + captured);
      if (!captured)
        TEST(session_save(s, (folder + "live.state").c_str()));
      TEST(fwrite(h, 8, 1, records) && fwrite(v.data(), h[1], 1, records));
    }
    if ((sequence && h[0] >= 9900) || h[0] == 9900 || h[0] == 9950 ||
        h[0] == 10000) {
      scene = {};
      scene.frame = h[0];
      data = (uint8_t *)calloc(1, 32 * 1024 * 1024);
      TEST(data);
    }
    if (session_frame(s, v.data(), h[1], h[0], nullptr)) {
      fprintf(stderr, "%s\n", session_line(s));
      return 1;
    }
    if (scene.frame) {
      TEST(scene.draws && glIsFramebuffer(target));
      int old = query(GL_READ_FRAMEBUFFER_BINDING);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
      static uint32_t reference[Width * Height];
      glReadPixels(0, 0, Width, Height, GL_RGBA, GL_UNSIGNED_BYTE, reference);
      TEST(glGetError() == GL_NO_ERROR);
      glBindFramebuffer(GL_READ_FRAMEBUFFER, old);
      auto ref = fopen(
          (folder + std::to_string(scene.frame) + ".reference.rgba").c_str(),
          "wb");
      TEST(ref && fwrite(reference, sizeof reference, 1, ref));
      fclose(ref);
      printf("%d: %d draws %d textures %d bytes\n", scene.frame, scene.draws,
             scene.textures, scene.bytes);
      auto f =
          fopen((folder + std::to_string(scene.frame) + ".bin").c_str(), "wb");
      TEST(f && fwrite(&scene, sizeof(scene), 1, f) &&
           fwrite(data, scene.bytes, 1, f));
      fclose(f);
      free(data);
      ++captured;
      scene.frame = 0;
    }
  }
  TEST(captured == (sequence ? 180 : 3));
  if (sequence)
    TEST(!fclose(records));
  session_close(s);
}
