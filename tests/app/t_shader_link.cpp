// The links before play without the platform (app/jni/shader_link.cpp, ROADMAP item 168), on
// the host: shader_link::prepare with a stand-in EGL (this file: configs with or without
// pbuffers, contexts and surfaces counted), glGetString, fshader::prelink and vshader's instanced
// variant, and the real program list (shaderlist.cpp) over a synthetic RomFS written here byte by
// byte (no game data: one SHBIN, laid out as tests/pica/t_shaderlist.cpp writes it) and a
// synthetic code.elf without the code's materials.
//
// What it pins (falsify round 320): Android's EGL (no_surface false) keeps what shaders.cpp did
// before the split - a pbuffer config required, a 16x16 pbuffer per context, every context and
// surface destroyed - and okarina-linux's (no_surface true) makes its contexts current on no
// surface where no pbuffer config is offered; the stamp only for a whole list whose every job
// linked (a code.elf that cannot be read, a failed link, a stop: none, and the next start links
// again); jobs 0 and 1 the vertex program and its instanced variant, each job once; the outcome's
// log line.
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "fshader.h"
#include "shader_link.h"
#include "shader_prep.h"
#include "vsh_test.h"
#include "vshader.h"

namespace {

// --- the stand-ins ------------------------------------------------------------------------------
std::mutex g_mu;
int g_display_tag;
bool g_pbuffer_configs = true;     // the display offers a pbuffer config
std::atomic<int> g_contexts{0}, g_surfaces{0}, g_pbuffers_made{0}, g_current_no_surface{0};
std::atomic<int> g_made_current{0}, g_misuse{0};
std::atomic<int> g_pair_links{0};
std::vector<std::string> g_pairs;  // under g_mu: each pair linked, "<P|I>:<fragment text>"
std::atomic<int> g_prelinks{0}, g_fail_job_text{0};  // fail the prelink of a text holding "FAILME"
std::vector<std::string> g_texts;  // under g_mu: each prelinked text, with its kind
std::vector<std::string> g_log;    // under g_mu
std::string g_binary_dir;
thread_local EGLContext t_current = EGL_NO_CONTEXT;

EGLDisplay fake_display() { return &g_display_tag; }
EGLContext fake_context(EGLDisplay d, EGLConfig, EGLContext) {
  if (d != &g_display_tag) g_misuse.fetch_add(1);
  g_contexts.fetch_add(1);
  return reinterpret_cast<EGLContext>(new int(0));
}

}  // namespace

void app_log(const char* fmt, ...) {
  char line[2048];
  va_list a;
  va_start(a, fmt);
  vsnprintf(line, sizeof line, fmt, a);
  va_end(a);
  std::lock_guard<std::mutex> l(g_mu);
  g_log.push_back(line);
}

extern "C" {
EGLBoolean eglInitialize(EGLDisplay d, EGLint*, EGLint*) { return d == &g_display_tag; }
EGLint eglGetError() { return EGL_SUCCESS; }
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint* a, EGLConfig* c, EGLint n, EGLint* got) {
  bool wants_pbuffer = false;
  for (int i = 0; a[i] != EGL_NONE; i += 2)
    if (a[i] == EGL_SURFACE_TYPE && (a[i + 1] & EGL_PBUFFER_BIT)) wants_pbuffer = true;
  *got = wants_pbuffer && !g_pbuffer_configs ? 0 : 1;
  if (*got && n > 0) *c = reinterpret_cast<EGLConfig>(&g_display_tag);
  return EGL_TRUE;
}
EGLSurface eglCreatePbufferSurface(EGLDisplay, EGLConfig, const EGLint* a) {
  if (!g_pbuffer_configs) g_misuse.fetch_add(1);
  EGLint w = 0, h = 0;
  for (int i = 0; a[i] != EGL_NONE; i += 2) {
    if (a[i] == EGL_WIDTH) w = a[i + 1];
    if (a[i] == EGL_HEIGHT) h = a[i + 1];
  }
  if (w != 16 || h != 16) g_misuse.fetch_add(1);
  g_surfaces.fetch_add(1), g_pbuffers_made.fetch_add(1);
  return reinterpret_cast<EGLSurface>(new int(1));
}
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface draw, EGLSurface read, EGLContext ctx) {
  if (draw != read) g_misuse.fetch_add(1);
  if (ctx != EGL_NO_CONTEXT) {
    g_made_current.fetch_add(1);
    if (draw == EGL_NO_SURFACE) g_current_no_surface.fetch_add(1);
  }
  t_current = ctx;
  return EGL_TRUE;
}
EGLBoolean eglDestroyContext(EGLDisplay, EGLContext c) {
  delete static_cast<int*>(static_cast<void*>(c));
  g_contexts.fetch_sub(1);
  return EGL_TRUE;
}
EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface s) {
  delete static_cast<int*>(static_cast<void*>(s));
  g_surfaces.fetch_sub(1);
  return EGL_TRUE;
}
EGLBoolean eglReleaseThread() {
  t_current = EGL_NO_CONTEXT;
  return EGL_TRUE;
}
const GLubyte* glGetString(GLenum name) {
  if (t_current == EGL_NO_CONTEXT) return nullptr;
  if (name == GL_RENDERER) return reinterpret_cast<const GLubyte*>("Fake GPU");
  if (name == GL_VERSION) return reinterpret_cast<const GLubyte*>("OpenGL ES 3.2 fake");
  return nullptr;
}
}  // extern "C"

namespace fshader {
void set_binary_dir(const char* dir) { g_binary_dir = dir; }
// Whether the cache holds the file of `key`, as fshader.cpp names it: then the program is cached.
static bool on_disk(uint64_t key) {
  char name[32];
  snprintf(name, sizeof name, "/%016llx.bin", (unsigned long long)key);
  return access((g_binary_dir + name).c_str(), F_OK) == 0;
}
Prelinked prelink(bool vertex, const char* source) {
  if (t_current == EGL_NO_CONTEXT) g_misuse.fetch_add(1);
  g_prelinks.fetch_add(1);
  {
    std::lock_guard<std::mutex> l(g_mu);
    g_texts.push_back(std::string(vertex ? "V:" : "F:") + source);
  }
  if (g_fail_job_text.load() && strstr(source, "INSTANCED") != nullptr) return Prelinked::kFailed;
  return on_disk(prelink_key(vertex, source)) ? Prelinked::kCached : Prelinked::kLinked;
}
// The fake's keys: the vertex program 0x1111, its instanced variant 0x2222, a fragment program
// 0x3000 and its text's length.
uint64_t prelink_key(bool vertex, const char* source) {
  if (!vertex) return 0x3000 + strlen(source);
  return strstr(source, "INSTANCED") != nullptr ? 0x2222 : 0x1111;
}
// A pair's key: its vertex program's key in the high half, its fragment program's in the low.
uint64_t prelink_pair_key(const char* vertex, const char* fragment) {
  return prelink_key(true, vertex) << 32 | prelink_key(false, fragment);
}
Prelinked prelink_pair(uint64_t key, const char* vertex, const char* fragment) {
  if (t_current == EGL_NO_CONTEXT || key != prelink_pair_key(vertex, fragment)) g_misuse.fetch_add(1);
  g_pair_links.fetch_add(1);
  std::lock_guard<std::mutex> l(g_mu);
  g_pairs.push_back(std::string(key >> 32 == 0x2222 ? "I:" : "P:") + fragment);
  return on_disk(key) ? Prelinked::kCached : Prelinked::kLinked;
}
}  // namespace fshader
namespace vshader {
uint32_t instance_slots(uint32_t* align) {
  if (align != nullptr) *align = 1;
  return t_current != EGL_NO_CONTEXT ? 2 : 0;
}
char* instanced_source(const char* source, uint32_t) {
  const size_t n = strlen(source);
  char* s = static_cast<char*>(malloc(n + 16));
  memcpy(s, "//INSTANCED\n", 12);
  memcpy(s + 12, source, n + 1);
  return s;
}
}  // namespace vshader

namespace {

using Bytes = std::vector<uint8_t>;
void p8(Bytes& b, size_t at, uint32_t v) {
  if (b.size() < at + 1) b.resize(at + 1);
  b[at] = uint8_t(v);
}
void p16(Bytes& b, size_t at, uint32_t v) { p8(b, at, v), p8(b, at + 1, v >> 8); }
void p32(Bytes& b, size_t at, uint32_t v) { p16(b, at, v), p16(b, at + 2, v >> 16); }
void pad4(Bytes& b) { b.resize((b.size() + 3) & ~size_t(3)); }

// The SHBIN of tests/pica/t_shaderlist.cpp: MOV o0-o2 from v0-v2, END.
Bytes shbin() {
  Bytes b(0x10, 0);
  memcpy(b.data(), "DVLB", 4);
  p32(b, 4, 1);
  const size_t dvlp = 0xC;
  b.resize(dvlp + 0x28);
  memcpy(b.data() + dvlp, "DVLP", 4);
  const uint32_t code[] = {vt::f1(vt::kMov, vt::o(0), vt::v(0), 0, 0),
                           vt::f1(vt::kMov, vt::o(1), vt::v(1), 0, 0),
                           vt::f1(vt::kMov, vt::o(2), vt::v(2), 0, 0), vt::kEnd};
  p32(b, dvlp + 0x8, 0x28), p32(b, dvlp + 0xC, 4);
  for (int i = 0; i < 4; ++i) p32(b, dvlp + 0x28 + 4 * i, code[i]);
  p32(b, dvlp + 0x10, 0x38), p32(b, dvlp + 0x14, 1);
  p32(b, dvlp + 0x38, vt::desc(vt::kAll)), p32(b, dvlp + 0x3C, 0xF);
  const size_t e = dvlp + 0x40;
  p32(b, 8, uint32_t(e));
  b.resize(e + 0x40);
  memcpy(b.data() + e, "DVLE", 4);
  p8(b, e + 6, 0);
  p32(b, e + 0x8, 0), p32(b, e + 0xC, 3);
  p32(b, e + 0x28, 0x40), p32(b, e + 0x2C, 4);
  const uint16_t outs[4][4] = {{0, 0, 0xF, 0}, {2, 1, 0xF, 0}, {3, 2, 0x3, 0}, {4, 2, 0x4, 0}};
  for (int i = 0; i < 4; ++i)
    for (int k = 0; k < 4; ++k) p16(b, e + 0x40 + 8 * i + 2 * k, outs[i][k]);
  return b;
}

// A level-3 image with the SHBIN as its one root file.
Bytes image() {
  Bytes dm(0x18), fm, data = shbin();
  p32(dm, 0x0, 0), p32(dm, 0x4, ~0u), p32(dm, 0x8, ~0u), p32(dm, 0xC, 0), p32(dm, 0x10, ~0u);
  p32(dm, 0x14, 0);
  const char* name = "CmbVShader.shbin";
  Bytes n;
  for (const char* s = name; *s; ++s) n.push_back(uint8_t(*s)), n.push_back(0);
  fm.resize(0x20);
  p32(fm, 0, 0), p32(fm, 0x4, ~0u), p32(fm, 0x8, 0), p32(fm, 0xC, 0);
  p32(fm, 0x10, uint32_t(data.size())), p32(fm, 0x14, 0), p32(fm, 0x18, ~0u);
  p32(fm, 0x1C, uint32_t(n.size()));
  fm.insert(fm.end(), n.begin(), n.end());
  pad4(fm);
  Bytes b(0x28, 0);
  const uint32_t dmo = 0x28, fmo = uint32_t(dmo + dm.size());
  const uint32_t datao = (uint32_t(fmo + fm.size()) + 15) & ~15u;
  p32(b, 0, 0x28), p32(b, 0xC, dmo), p32(b, 0x10, uint32_t(dm.size()));
  p32(b, 0x1C, fmo), p32(b, 0x20, uint32_t(fm.size())), p32(b, 0x24, datao);
  b.insert(b.end(), dm.begin(), dm.end());
  b.insert(b.end(), fm.begin(), fm.end());
  b.resize(datao);
  b.insert(b.end(), data.begin(), data.end());
  return b;
}

// A combiner record and the code's materials laid out as tests/pica/t_shaderlist.cpp's
// code_materials() writes them, in one loaded segment from 0x004CA000 that also holds the templates
// below 0x004F9000 (with no stage, as those above it), every one decodable here (its undecoded
// record 0x0051D224 given a known combine mode), so the list is whole.
struct Rec {
  uint16_t rgb, alpha, buf_rgb, buf_alpha, src[3], src_a[3];
};
void rec(Bytes& b, size_t at, const Rec& r) {
  p16(b, at, r.rgb), p16(b, at + 2, r.alpha), p16(b, at + 4, 1), p16(b, at + 6, 1);
  p16(b, at + 8, r.buf_rgb), p16(b, at + 0xA, r.buf_alpha);
  for (int j = 0; j < 3; ++j) {
    p16(b, at + 0xC + 2 * j, r.src[j]);
    p16(b, at + 0x12 + 2 * j, 0x300);
    p16(b, at + 0x18 + 2 * j, r.src_a[j]);
    p16(b, at + 0x1E + 2 * j, 0x302);
  }
}
constexpr uint16_t kReplace = 0x1E01, kModulate = 0x2100, kPrimary = 0x8577, kTex0 = 0x84C0,
                   kPrevious = 0x8578, kNoBuf = 0x8579, kConst = 0x8576, kAdd = 0x0104;

Bytes code_elf() {
  constexpr uint32_t kSeg = 0x004CA000, kSize = 0x90220;
  Bytes e(0x54 + kSize, 0);
  memcpy(e.data(), "\x7F" "ELF", 4);
  p8(e, 4, 1), p8(e, 5, 1), p8(e, 6, 1);
  p16(e, 0x10, 2), p16(e, 0x12, 40);
  p32(e, 0x1C, 0x34), p16(e, 0x2A, 0x20), p16(e, 0x2C, 1);
  p32(e, 0x34, 1), p32(e, 0x38, 0x54), p32(e, 0x3C, kSeg), p32(e, 0x40, kSeg);
  p32(e, 0x44, kSize), p32(e, 0x48, kSize);
  auto at = [](uint32_t va) { return size_t(0x54 + va - kSeg); };
  for (uint32_t g = 0; g < 2; ++g) {
    const uint32_t a = 0x004FA528 + 0x78 * g;
    rec(e, at(a), {kReplace, kReplace, kNoBuf, kNoBuf, {kTex0, kConst, kConst}, {kTex0, kConst, kConst}});
    rec(e, at(a + 0x28), {kModulate, kModulate, kNoBuf, kNoBuf, {kPrevious, kConst, kConst},
                          {kPrevious, kConst, kConst}});
    rec(e, at(a + 0x50), {kModulate, kReplace, kNoBuf, kNoBuf, {kPrimary, kPrevious, kConst},
                          {kPrevious, kConst, kConst}});
  }
  rec(e, at(0x004FA618), {kReplace, kReplace, kNoBuf, kNoBuf, {kConst, kConst, kConst},
                          {kConst, kConst, kConst}});
  const uint32_t t1 = 0x00520000, t2 = 0x00520200;
  p32(e, at(t1 + 0x24), 1);
  rec(e, at(t1 + 0x28), {kModulate, kModulate, kNoBuf, kNoBuf, {kPrimary, kTex0, kConst},
                         {kPrimary, kTex0, kConst}});
  p32(e, at(t2 + 0x24), 3);
  for (uint32_t i = 0; i < 79; ++i)
    p32(e, at(0x004FA640 + 4 * i), i == 0 || i == 3 || i == 15 ? t1 : i == 2 ? 0x0055A798 : t2);
  p32(e, at(0x005246E0 + 0x24), 2);
  rec(e, at(0x005246E0 + 0x28), {kModulate, kReplace, kNoBuf, kNoBuf, {kPrimary, kTex0, kConst},
                                 {kTex0, kConst, kConst}});
  rec(e, at(0x005246E0 + 0x50), {kAdd, kModulate, kNoBuf, kNoBuf, {kPrevious, kConst, kConst},
                                 {kPrevious, kConst, kConst}});
  p32(e, at(0x0051D10C + 0x24), 2);
  rec(e, at(0x0051D10C + 0x28), {kReplace, kReplace, kNoBuf, kNoBuf, {kTex0, kConst, kConst},
                                 {kTex0, kConst, kConst}});
  rec(e, at(0x0051D10C + 0x50), {kAdd, kReplace, kNoBuf, kNoBuf, {kPrevious, kConst, kConst},
                                 {kPrevious, kConst, kConst}});
  p32(e, at(0x0051D224 + 0x24), 1);
  rec(e, at(0x0051D224 + 0x28), {kReplace, kReplace, kNoBuf, kNoBuf, {kConst, kConst, kConst},
                                 {kConst, kConst, kConst}});
  return e;
}

void put(const std::string& path, const Bytes& b) {
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  CHECK(fd >= 0 && write(fd, b.data(), b.size()) == ssize_t(b.size()));
  close(fd);
}

bool exists(const std::string& p) { return access(p.c_str(), F_OK) == 0; }

void reset() {
  std::lock_guard<std::mutex> l(g_mu);
  g_texts.clear(), g_log.clear(), g_pairs.clear();
  g_pair_links.store(0);
  g_prelinks.store(0), g_made_current.store(0), g_current_no_surface.store(0);
  g_pbuffers_made.store(0);
}

bool logged(const char* what) {
  std::lock_guard<std::mutex> l(g_mu);
  for (const std::string& s : g_log)
    if (s.find(what) != std::string::npos) return true;
  return false;
}

EGLContext context32(EGLDisplay d, EGLConfig c, EGLContext s) { return fake_context(d, c, s); }

shader_prep::Outcome run(const std::string& files, const std::string& romfs,
                         const std::string& code, bool no_surface, int64_t version,
                         const shader_prep::Stop* stop = nullptr, bool pairs = false,
                         const char* pack = nullptr, const std::vector<uint64_t>* seen = nullptr) {
  reset();
  shader_prep::Progress p;
  shader_link::Args a = {files.c_str(), romfs.c_str(), code.c_str(), version,
                               shader_link::Egl{fake_display, context32,
                                                no_surface ? "GLES 3" : "GLES 3.2", no_surface},
                               pairs, pack};
  if (seen != nullptr) a.seen = seen->data(), a.nseen = uint32_t(seen->size());
  const shader_prep::Outcome o = shader_link::prepare(a, &p, stop);
  CHECK(p.phase.load() == shader_prep::kDone);
  // Lifetimes: every context and surface the links made is gone, whatever the outcome.
  CHECK(g_contexts.load() == 0 && g_surfaces.load() == 0 && g_misuse.load() == 0);
  return o;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : "/tmp/t_shader_link";
  const std::string files = root + "/files";
  mkdir(root.c_str(), 0700);
  mkdir(files.c_str(), 0700);
  const Bytes lead(0x123, 0xAA), img = image();
  {
    const int fd = open((root + "/rom.bin").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0 && write(fd, lead.data(), lead.size()) == ssize_t(lead.size()) &&
          write(fd, img.data(), img.size()) == ssize_t(img.size()));
    close(fd);
  }
  put(files + "/code.elf", code_elf());
  char spec[512];
  snprintf(spec, sizeof spec, "%s/rom.bin:0x%zx:%zu", root.c_str(), lead.size(), img.size());
  const std::string code = files + "/code.elf", stamp = files + "/shader-cache/list.stamp";
  unlink(stamp.c_str());

  // 1. Android's EGL on a display with pbuffer configs: the whole list (the vertex program, its
  //    instanced variant, no fragment programs in this RomFS) linked once each, on 16x16 pbuffers,
  //    stamped with the versionCode.
  g_pbuffer_configs = true;
  shader_prep::Outcome o = run(files, spec, code, false, 42);
  if (o.result != shader_prep::kComplete) {
    std::lock_guard<std::mutex> l(g_mu);
    for (const std::string& s : g_log) printf("log: %s\n", s.c_str());
    printf("outcome %s: %s\n", shader_prep::result_name(o.result), o.why);
  }
  CHECK(o.result == shader_prep::kComplete && o.jobs > 2 && o.ran == o.jobs && o.failed == 0);
  const uint32_t n = o.jobs;
  {
    // Every program of the list is a job, beside the two vertex programs.
    unsigned listed = 0;
    std::lock_guard<std::mutex> l(g_mu);
    for (const std::string& t : g_log) sscanf(t.c_str(), "shader list: %u programs from", &listed);
    CHECK(listed > 0 && n == listed + 2);
  }
  CHECK(g_prelinks.load() == int(n));
  CHECK(g_pbuffers_made.load() >= 2 && g_current_no_surface.load() == 0);
  {
    std::lock_guard<std::mutex> l(g_mu);
    uint32_t v = 0, inst = 0, f = 0;
    for (const std::string& t : g_texts) {
      if (t.rfind("F:", 0) == 0) ++f;
      else if (t.find("INSTANCED") != std::string::npos) ++inst;
      else ++v;
    }
    CHECK(v == 1 && inst == 1 && f == n - 2);  // jobs 0 and 1 the vertex programs, the rest fragments
  }
  CHECK(g_binary_dir == files + "/shader-cache");
  CHECK(exists(stamp));
  {
    char buf[512] = "";
    const int fd = open(stamp.c_str(), O_RDONLY);
    CHECK(fd >= 0 && read(fd, buf, sizeof buf - 1) > 0);
    close(fd);
    char want[256];
    snprintf(want, sizeof want, "shader-list 2\nversionCode 42\nGL_RENDERER Fake GPU\nGL_VERSION "
                                "OpenGL ES 3.2 fake\nprograms %u\n", n);
    CHECK(strcmp(buf, want) == 0);
  }
  {
    char want[160];
    snprintf(want, sizeof want, "%u programs, %u linked, 0 already saved, 0 failed, 0 not reached; "
                                "stamp written", n, n);
    CHECK(logged("shaders: first start complete in ") && logged(want));
  }
  {
    // The key files a first start leaves for okarina-linux's draws ahead (app/linux/prelink.h):
    // both vertex programs, and at least one fragment program to draw them with.
    char buf[256] = "";
    int fd = open((files + "/shader-cache/vertex.keys").c_str(), O_RDONLY);
    CHECK(fd >= 0 && read(fd, buf, sizeof buf - 1) == 34);
    close(fd);
    CHECK(strstr(buf, "0000000000001111\n") != nullptr &&
          strstr(buf, "0000000000002222\n") != nullptr);
    memset(buf, 0, sizeof buf);
    fd = open((files + "/shader-cache/fragment.keys").c_str(), O_RDONLY);
    const ssize_t got = fd >= 0 ? read(fd, buf, sizeof buf - 1) : 0;
    close(fd);
    CHECK(got >= 17 && got <= 4 * 17 && got % 17 == 0 && strncmp(buf, "0000000000003", 13) == 0);
  }
  // 2. The same again: current, nothing linked; another versionCode: linked again.
  o = run(files, spec, code, false, 42);
  CHECK(o.result == shader_prep::kCurrent && g_prelinks.load() == 0);
  CHECK(logged("shaders: current for build 42, Fake GPU, OpenGL ES 3.2 fake: nothing linked"));
  o = run(files, spec, code, false, 43);
  CHECK(o.result == shader_prep::kComplete && g_prelinks.load() == int(n));

  // 2b. With the linked pairs (Android): after the list's programs each fragment program's pair
  //     with the vertex program, then each one's with the instanced variant, every pair once,
  //     under the key a draw looks it up by; without them (above, okarina-linux) no pair at all.
  //     The app's table of programs seen instanced names none of this list: it is stale, so the
  //     instanced pairs are all made, and the log says so.
  CHECK(g_pair_links.load() == 0);
  o = run(files, spec, code, false, 44, nullptr, true);
  CHECK(o.result == shader_prep::kComplete && o.failed == 0);
  CHECK(o.jobs == 3 * (n - 2) + 2 && o.ran == o.jobs);
  CHECK(g_prelinks.load() == int(n) && g_pair_links.load() == int(2 * (n - 2)));
  {
    std::lock_guard<std::mutex> l(g_mu);
    std::vector<std::string> plain, inst, fragments;
    for (const std::string& t : g_pairs) (t[0] == 'P' ? plain : inst).push_back(t.substr(2));
    for (const std::string& t : g_texts)
      if (t.rfind("F:", 0) == 0) fragments.push_back(t.substr(2));
    std::sort(plain.begin(), plain.end()), std::sort(inst.begin(), inst.end());
    std::sort(fragments.begin(), fragments.end());
    CHECK(plain == fragments && inst == fragments);
    CHECK(std::adjacent_find(fragments.begin(), fragments.end()) == fragments.end());
  }
  {
    char want[120];
    snprintf(want, sizeof want, "shaders: of them %u linked pairs made and 0 already saved",
             2 * (n - 2));
    CHECK(logged(want));
  }
  CHECK(logged("programs seen instanced are not in it: every instanced pair is linked"));

  // 2c. With a table the list holds: every plain pair, and the instanced pairs of the table's
  //     programs alone; with one name more that the list does not hold, every one again.
  {
    std::vector<std::string> fragments;
    {
      std::lock_guard<std::mutex> l(g_mu);
      for (const std::string& t : g_texts)
        if (t.rfind("F:", 0) == 0) fragments.push_back(t.substr(2));
    }
    std::sort(fragments.begin(), fragments.end());
    uint64_t h = 0xCBF29CE484222325u;
    for (const char ch : fragments.back()) h = (h ^ uint8_t(ch)) * 0x100000001B3u;
    std::vector<uint64_t> seen = {h};
    o = run(files, spec, code, false, 45, nullptr, true, nullptr, &seen);
    CHECK(o.result == shader_prep::kComplete && o.failed == 0);
    CHECK(o.jobs == 2 * (n - 2) + 1 + 2 && o.ran == o.jobs && g_pair_links.load() == int(n - 1));
    CHECK(!logged("every instanced pair is linked"));
    std::vector<std::string> plain, inst;
    {
      std::lock_guard<std::mutex> l(g_mu);
      for (const std::string& t : g_pairs) (t[0] == 'P' ? plain : inst).push_back(t.substr(2));
    }
    std::sort(plain.begin(), plain.end());
    CHECK(plain == fragments && inst.size() == 1 && inst[0] == fragments.back());
    seen.push_back(h ^ 1);
    o = run(files, spec, code, false, 46, nullptr, true, nullptr, &seen);
    CHECK(o.jobs == 3 * (n - 2) + 2 && logged("1 of the 2 programs seen instanced are not in it"));
  }

  // 3. Android's EGL on a display without pbuffer configs: failed by name, as before the split
  //    (no surfaceless contexts on Android), nothing linked; the old stamp gone is not needed
  //    (the driver comes first), but no new one is written.
  g_pbuffer_configs = false;
  unlink(stamp.c_str());
  o = run(files, spec, code, false, 42);
  CHECK(o.result == shader_prep::kFailed && strstr(o.why, "no GLES 3 pbuffer config") != nullptr);
  CHECK(g_prelinks.load() == 0 && !exists(stamp) && g_made_current.load() == 0);

  // 4. okarina-linux's EGL on the same display: every context current on no surface, no
  //    pbuffer made, the whole list linked and stamped.
  o = run(files, spec, code, true, 7);
  CHECK(o.result == shader_prep::kComplete && g_prelinks.load() == int(n));
  CHECK(g_pbuffers_made.load() == 0 && g_current_no_surface.load() >= 2);
  CHECK(exists(stamp));
  // ... and with pbuffer configs offered, it takes the pbuffers.
  g_pbuffer_configs = true;
  o = run(files, spec, code, true, 8);
  CHECK(o.result == shader_prep::kComplete && g_pbuffers_made.load() >= 2 &&
        g_current_no_surface.load() == 0);

  // 5. A code.elf that cannot be read: the list is not whole - linked, not stamped, and the old
  //    stamp removed, so the next start links again.
  o = run(files, spec, files + "/no-such.elf", true, 9);
  CHECK(o.result == shader_prep::kIncomplete && o.undecoded >= 1 && g_prelinks.load() == int(o.jobs) && o.jobs >= 2);
  CHECK(!exists(stamp));
  CHECK(logged("the list is not whole, it is linked but not stamped"));
  o = run(files, spec, code, true, 9);
  CHECK(o.result == shader_prep::kComplete && exists(stamp));

  // 6. A link that fails: incomplete, no stamp; the next start links again.
  g_fail_job_text.store(1);
  o = run(files, spec, code, true, 10);
  CHECK(o.result == shader_prep::kIncomplete && o.failed == 1 && !exists(stamp));
  CHECK(logged("shaders: FAIL the instanced vertex program"));
  g_fail_job_text.store(0);
  o = run(files, spec, code, true, 10);
  CHECK(o.result == shader_prep::kComplete && g_prelinks.load() == int(n) && exists(stamp));

  // 7. A RomFS that cannot be opened: failed, nothing linked, no stamp.
  o = run(files, root + "/missing.bin:0x0:0x100", code, true, 11);
  CHECK(o.result == shader_prep::kFailed && g_prelinks.load() == 0 && !exists(stamp));

  // 8. A stop asked before the start: stopped, no stamp.
  shader_prep::Stops stops;
  stops.ask(1);
  const shader_prep::Stop stop{&stops, 1};
  o = run(files, spec, code, true, 12, &stop);
  CHECK(o.result == shader_prep::kStopped && g_prelinks.load() == 0 && !exists(stamp));

  // 9. The APK's shader pack (shader_pack.h): a program it has is copied into the cache and not
  //    linked, the others link; then the pack's files beside the list are copied too.
  {
    const std::string dir = files + "/shader-cache/";
    auto name = [&](uint64_t k) {
      char s[32];
      snprintf(s, sizeof s, "%016llx.bin", (unsigned long long)k);
      return dir + s;
    };
    auto slurp = [](const std::string& p) {
      std::string s(64, '\0');
      const int fd = open(p.c_str(), O_RDONLY);
      const ssize_t got = fd >= 0 ? read(fd, s.data(), s.size()) : 0;
      if (fd >= 0) close(fd);
      s.resize(size_t(got > 0 ? got : 0));
      return s;
    };
    // A pack of `keys` (sorted), each file's bytes "file <key>", behind 5 bytes of something else.
    auto pack = [&](const std::vector<uint64_t>& keys) {
      Bytes b;
      const char* magic = "OKSHPAK1";
      for (int i = 0; i < 8; ++i) b.push_back(uint8_t(magic[i]));
      p32(b, 8, uint32_t(keys.size())), p32(b, 12, 0);
      uint32_t at = uint32_t(16 + 16 * keys.size());
      std::string data;
      for (size_t i = 0; i < keys.size(); ++i) {
        const std::string t = "file " + std::to_string(keys[i]);
        p32(b, 16 + 16 * i, uint32_t(keys[i])), p32(b, 20 + 16 * i, uint32_t(keys[i] >> 32));
        p32(b, 24 + 16 * i, at), p32(b, 28 + 16 * i, uint32_t(t.size()));
        at += uint32_t(t.size()), data += t;
      }
      b.insert(b.end(), data.begin(), data.end());
      return b;
    };
    const std::string apk = root + "/fake.apk";
    auto write_apk = [&](const Bytes& p) {  // its spec
      Bytes b(5 + p.size(), 0xEE);
      std::copy(p.begin(), p.end(), b.begin() + 5);
      put(apk, b);
      return apk + ":5:" + std::to_string(p.size());
    };
    // A fragment program whose length no other shares: the fake's keys are lengths.
    uint64_t frag = 0;
    {
      o = run(files, spec, code, true, 13);
      std::lock_guard<std::mutex> l(g_mu);
      for (const std::string& t : g_texts) {
        if (t[0] != 'F') continue;
        int same = 0;
        for (const std::string& u : g_texts) same += u[0] == 'F' && u.size() == t.size();
        if (same == 1) frag = 0x3000 + t.size() - 2;
      }
    }
    CHECK(frag != 0);
    const uint64_t pair = uint64_t(0x1111) << 32 | frag, beside = 0xFFFFFFFFFFFF0001u;
    const std::vector<uint64_t> keys = {0x1111, 0x2222, frag, pair, beside};
    std::string at = write_apk(pack(keys));
    put(name(0x2222), Bytes(3, 'x'));  // the cache's own file is kept
    o = run(files, spec, code, false, 14, nullptr, true, at.c_str());
    CHECK(o.result == shader_prep::kComplete && exists(stamp));
    for (const uint64_t k : keys)
      CHECK(slurp(name(k)) == (k == 0x2222 ? "xxx" : "file " + std::to_string(k)));
    char want[160];
    snprintf(want, sizeof want, "%u programs, %u linked, 4 already saved, 0 failed", o.jobs,
             o.jobs - 4);
    CHECK(logged(want));
    CHECK(logged("3 of the programs came from the APK's pack of 5 files"));
    CHECK(logged("shaders: 1 files of the APK's pack beside the list copied too"));
    for (const uint64_t k : keys) unlink(name(k).c_str());

    // Another driver's pack: none of its keys is asked for, every program links, nothing copied.
    at = write_apk(pack({0x77, 0x88}));
    o = run(files, spec, code, false, 15, nullptr, true, at.c_str());
    CHECK(o.result == shader_prep::kComplete && !exists(name(0x77)) && !exists(name(0x88)));
    CHECK(logged("0 of the programs came from the APK's pack of 2 files: it is another driver's"));

    // A pack that cannot be used is told, and the start links as without one: no file, a wrong
    // magic, a table or a file past the end, keys out of order.
    const Bytes good = pack({0x1111, 0x2222});
    Bytes magic = good, table = good, past = good, order = pack({0x2222, 0x1111});
    magic[7] = '2';
    p32(table, 8, 1000);
    p32(past, 28, 1000);
    int64_t version = 16;
    auto refused = [&](const std::string& bad) {
      o = run(files, spec, code, false, version++, nullptr, true, bad.c_str());
      CHECK(o.result == shader_prep::kComplete && !exists(name(0x1111)));
      CHECK(logged("shaders: the APK's shader pack is NOT used: "));
    };
    refused(root + "/none.apk:0:100");
    refused("nospec");
    for (const Bytes* b : {&magic, &table, &past, &order}) refused(write_apk(*b));
    // The good one, by the same way, is used.
    at = write_apk(good);
    o = run(files, spec, code, false, version++, nullptr, true, at.c_str());
    CHECK(o.result == shader_prep::kComplete && exists(name(0x1111)) && exists(name(0x2222)));
  }

  // 10. After a whole list the cache holds no binary that this build cannot look up: another
  //     translation's or driver's goes; the list's programs stay, and so do the pairs of its
  //     programs with either vertex program, which play made (pairs false: none is made here).
  //     Files of another name stay. A list that is not whole deletes nothing.
  {
    const std::string dir = files + "/shader-cache/";
    auto bin = [&](uint64_t k) {
      char s[32];
      snprintf(s, sizeof s, "%016llx.bin", (unsigned long long)k);
      return dir + s;
    };
    o = run(files, spec, code, false, 101);
    uint64_t frag = 0;
    {
      std::lock_guard<std::mutex> l(g_mu);
      for (const std::string& t : g_texts)
        if (t[0] == 'F') frag = 0x3000 + t.size() - 2;
    }
    const uint64_t ours[] = {0x1111, 0x2222, frag, uint64_t(0x1111) << 32 | frag,
                             uint64_t(0x2222) << 32 | frag};
    const uint64_t others[] = {0, 0x99, uint64_t(0x1112) << 32 | frag, 0xFFFFFFFFFFFF0001u};
    for (const uint64_t k : ours) put(bin(k), Bytes(3, 'x'));
    for (const uint64_t k : others) put(bin(k), Bytes(3, 'y'));
    put(dir + "preload.keys", Bytes(1, '\n'));
    put(dir + "0000000000000099.bin.keep", Bytes(1, 'z'));
    o = run(files, spec, files + "/no-such.elf", false, 102);
    CHECK(o.result == shader_prep::kIncomplete);
    for (const uint64_t k : others) CHECK(exists(bin(k)));
    o = run(files, spec, code, false, 103);
    CHECK(o.result == shader_prep::kComplete && g_pair_links.load() == 0);
    for (const uint64_t k : ours) CHECK(exists(bin(k)));
    for (const uint64_t k : others) CHECK(!exists(bin(k)));
    CHECK(exists(dir + "preload.keys") && exists(dir + "0000000000000099.bin.keep"));
    CHECK(exists(dir + "vertex.keys") && exists(stamp));
    CHECK(logged("shaders: 4 binaries of other builds deleted, 5 kept"));
    put(bin(0x99), Bytes(3, 'y'));
    o = run(files, spec, code, false, 103);  // the stamp is current: nothing is looked at
    CHECK(o.result == shader_prep::kCurrent && exists(bin(0x99)));
  }

  puts("PASS shader_link");
  return 0;
}
