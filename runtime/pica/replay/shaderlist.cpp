// The program list (shaderlist.h).
//
// Every format fact of the walk and the decode is tools/material-sweep.py's, read from code.elf
// (USA Rev 1; REA on Ghidra 12.2; addresses, never bytes). REA Evidence: ev_3b0ac124495d7bff (the
// materials' parse, sub_004C34AC), ev_8000700a4797c9df (CmbRes, sub_0031FF64), ev_df50d837f8a8d15d
// (a stage's words, sub_003146E4), ev_6fda07d83afe3f5b (the combiner's enum tables),
// ev_1c3c841d33dca3a3 (the material bind, sub_003F9B5C), ev_971ee9bd3e8a4f2b (the fragment state,
// sub_003FAD68). The sweep's docstring holds the whole account; each fact is cited again where
// the code below rests on it.
// No per-title values: the EUR and JPN builds hold the same bytes at the same data addresses this
// file reads (docs/spikes/S38-regions.md, "Question 1", the shader.* rows).
#include "shaderlist.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "texunit.h"

namespace shaderlist {

namespace {

uint64_t fnv(const void* p, size_t bytes) {
  uint64_t h = 0xCBF29CE484222325u;
  for (size_t b = 0; b < bytes; ++b) h = (h ^ static_cast<const uint8_t*>(p)[b]) * 0x100000001B3u;
  return h;
}

void say(char* out, size_t size, const char* fmt, ...) {
  if (out == nullptr || size == 0) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(out, size, fmt, ap);
  va_end(ap);
}

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return le32(p) | uint64_t(le32(p + 4)) << 32; }

// One RomFS file, read through pread in a window that grows to the largest read asked for: the
// decode reads small fields close together (the ZAR tables, a room's commands, a model's
// materials), so most reads hit the window.
class View {
 public:
  View() = default;
  View(const View&) = delete;
  View& operator=(const View&) = delete;
  ~View() { free(buf_); }
  void open(int fd, uint64_t at, uint64_t size) {
    fd_ = fd, at_ = at, size_ = size, from_ = 0, have_ = 0;
  }
  uint64_t size() const { return size_; }
  // Bytes [off, off + n) of the file, valid until the next call; nullptr when past its end or
  // when the read fails.
  const uint8_t* at(uint64_t off, uint64_t n) {
    if (off > size_ || n > size_ - off) return nullptr;
    if (off >= from_ && off + n <= from_ + have_) return buf_ + (off - from_);
    uint64_t want = n > kWindow ? n : kWindow;
    if (want > size_ - off) want = size_ - off;
    if (want > cap_) {
      uint8_t* b = static_cast<uint8_t*>(realloc(buf_, want));
      if (b == nullptr) return nullptr;
      buf_ = b, cap_ = want;
    }
    uint64_t got = 0;
    while (got < want) {
      const ssize_t r = pread(fd_, buf_ + got, want - got, off_t(at_ + off + got));
      if (r <= 0) break;
      got += uint64_t(r);
    }
    from_ = off, have_ = got;
    return got >= n ? buf_ : nullptr;
  }

 private:
  static constexpr uint64_t kWindow = 64 * 1024;
  int fd_ = -1;
  uint64_t at_ = 0, size_ = 0, from_ = 0, have_ = 0, cap_ = 0;
  uint8_t* buf_ = nullptr;
};

// A UTF-16LE name of `bytes` bytes as UTF-8 into `out` (always terminated; a name too long is
// cut at a character). An unpaired surrogate becomes U+FFFD.
void utf8_of(const uint8_t* p, uint32_t bytes, char* out, size_t size) {
  size_t o = 0;
  for (uint32_t i = 0; i + 1 < bytes; i += 2) {
    uint32_t cp = le16(p + i);
    if (cp >= 0xD800 && cp < 0xDC00 && i + 3 < bytes && le16(p + i + 2) >= 0xDC00 &&
        le16(p + i + 2) < 0xE000) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (le16(p + i + 2) - 0xDC00);
      i += 2;
    } else if (cp >= 0xD800 && cp < 0xE000) {
      cp = 0xFFFD;
    }
    char e[4];
    size_t k = 0;
    if (cp < 0x80) e[k++] = char(cp);
    else if (cp < 0x800) e[k++] = char(0xC0 | cp >> 6), e[k++] = char(0x80 | (cp & 0x3F));
    else if (cp < 0x10000)
      e[k++] = char(0xE0 | cp >> 12), e[k++] = char(0x80 | (cp >> 6 & 0x3F)),
      e[k++] = char(0x80 | (cp & 0x3F));
    else
      e[k++] = char(0xF0 | cp >> 18), e[k++] = char(0x80 | (cp >> 12 & 0x3F)),
      e[k++] = char(0x80 | (cp >> 6 & 0x3F)), e[k++] = char(0x80 | (cp & 0x3F));
    if (o + k >= size) break;
    memcpy(out + o, e, k);
    o += k;
  }
  out[o] = 0;
}

bool ends_with(const char* s, const char* tail) {
  const size_t a = strlen(s), b = strlen(tail);
  return a >= b && strcmp(s + a - b, tail) == 0;
}

// --- the RomFS (docs/rom-layout.md, "RomFS": the level-3 header's ten u32, the directory and
// file metadata entries; tools/material-sweep.py romfs_files) -------------------------------------
using FileFn = bool (*)(void* ctx, const char* path, uint64_t offset, uint64_t size);

struct Tree {
  const RomFs* fs;
  uint8_t* dm;
  uint8_t* fm;
  uint32_t dm_size, fm_size;
  uint64_t data;
  FileFn fn;
  void* ctx;
  uint32_t steps;  // entries visited: more than the tables can hold is a cycle
  char* err;
  size_t err_size;
};

bool read_at(const RomFs& fs, uint64_t off, void* out, uint64_t n) {
  if (off > fs.size || n > fs.size - off) return false;
  uint64_t got = 0;
  while (got < n) {
    const ssize_t r = pread(fs.fd, static_cast<uint8_t*>(out) + got, n - got,
                            off_t(fs.base + off + got));
    if (r <= 0) return false;
    got += uint64_t(r);
  }
  return true;
}

// Directory `dr`'s files, then its subdirectories, each with its path (the sweep's walk(): the
// root is "/", a directory "<parent><name>/").
bool walk_dir(Tree& t, uint32_t dr, const char* prefix, uint32_t depth) {
  if (depth > 64 || uint64_t(dr) + 0x18 > t.dm_size)
    return say(t.err, t.err_size, "RomFS directory entry 0x%x outside its table", dr), false;
  const uint8_t* d = t.dm + dr;
  const uint32_t nl = le32(d + 0x14);
  if (uint64_t(dr) + 0x18 + nl > t.dm_size)
    return say(t.err, t.err_size, "RomFS directory name at 0x%x outside its table", dr), false;
  char full[1024];
  if (dr == 0) {
    snprintf(full, sizeof full, "/");
  } else {
    char name[512];
    utf8_of(d + 0x18, nl, name, sizeof name);
    snprintf(full, sizeof full, "%s%s/", prefix, name);
  }
  for (uint32_t x = le32(d + 0xC); x != 0xFFFFFFFFu;) {
    if (++t.steps > t.dm_size + t.fm_size || uint64_t(x) + 0x20 > t.fm_size)
      return say(t.err, t.err_size, "RomFS file entry 0x%x outside its table", x), false;
    const uint8_t* f = t.fm + x;
    const uint32_t fl = le32(f + 0x1C);
    if (uint64_t(x) + 0x20 + fl > t.fm_size)
      return say(t.err, t.err_size, "RomFS file name at 0x%x outside its table", x), false;
    char name[512], path[1600];
    utf8_of(f + 0x20, fl, name, sizeof name);
    snprintf(path, sizeof path, "%s%s", full, name);
    if (!t.fn(t.ctx, path, t.data + le64(f + 0x8), le64(f + 0x10))) return false;
    x = le32(f + 0x4);
  }
  for (uint32_t c = le32(d + 0x8); c != 0xFFFFFFFFu;) {
    if (++t.steps > t.dm_size + t.fm_size || uint64_t(c) + 0x18 > t.dm_size)
      return say(t.err, t.err_size, "RomFS directory entry 0x%x outside its table", c), false;
    if (!walk_dir(t, c, full, depth + 1)) return false;
    c = le32(t.dm + c + 0x4);
  }
  return true;
}

bool each_file(const RomFs& fs, FileFn fn, void* ctx, char* err, size_t err_size) {
  uint8_t h[0x28];
  if (!read_at(fs, 0, h, sizeof h))
    return say(err, err_size, "the RomFS header cannot be read"), false;
  Tree t = {&fs, nullptr, nullptr, le32(h + 0x10), le32(h + 0x20), le32(h + 0x24), fn, ctx, 0,
            err, err_size};
  bool ok = false;
  t.dm = static_cast<uint8_t*>(malloc(t.dm_size + 1u));
  t.fm = static_cast<uint8_t*>(malloc(t.fm_size + 1u));
  if (t.dm == nullptr || t.fm == nullptr) say(err, err_size, "no memory for the RomFS tables");
  else if (!read_at(fs, le32(h + 0xC), t.dm, t.dm_size) || !read_at(fs, le32(h + 0x1C), t.fm, t.fm_size))
    say(err, err_size, "the RomFS tables cannot be read");
  else ok = walk_dir(t, 0, "", 0);
  free(t.dm);
  free(t.fm);
  return ok;
}

// --- the decode (tools/material-sweep.py) ----------------------------------------------------
// The enum tables, in the code's order (first equal entry wins).
constexpr uint16_t kSources[] = {0x8577, 0x6210, 0x6211, 0x84C0, 0x84C1, 0x84C2, 0x84C3, 0x8577,
                                 0x8577, 0x8577, 0x8577, 0x8577, 0x8577, 0x8579, 0x8576,
                                 0x8578};                                           // sub_00307B50
constexpr uint16_t kOpsRgb[] = {0x300, 0x301, 0x302,  0x303,  0x8580, 0x8583, 0x300,
                                0x300, 0x8581, 0x8584, 0x300, 0x300, 0x8582, 0x8585};  // sub_00409740
constexpr uint16_t kOpsAlpha[] = {0x302, 0x303, 0x8580, 0x8583,
                                  0x8581, 0x8584, 0x8582, 0x8585};                  // sub_004097C8
constexpr uint16_t kCombineRgb[] = {0x1E01, 0x2100, 0x104,  0x8574, 0x8575,
                                    0x84E7, 0x86AE, 0x86AF, 0x6401, 0x6402};        // sub_00409640
constexpr uint16_t kCombineAlpha[] = {0x1E01, 0x2100, 0x104,  0x8574, 0x8575,
                                      0x84E7, 0x1E01, 0x86AF, 0x6401, 0x6402};      // sub_004096C0
constexpr uint16_t kBlendFactors[] = {0x0,    0x1,    0x300,  0x301, 0x306, 0x307,
                                      0x302,  0x303,  0x304,  0x305, 0x8001, 0x8002,
                                      0x8003, 0x8004, 0x308,  0x0};  // 0x004EA320 = 0x004EA340
constexpr uint16_t kBlendEqs[] = {0x8006, 0x800A, 0x800B, 0x8007, 0x8008, 0x0};  // 0x004EA360
constexpr uint16_t kCompares[] = {0x200, 0x207, 0x202, 0x205,
                                  0x201, 0x203, 0x204, 0x206};                      // 0x004EA36C
constexpr uint16_t kNoBuffer = 0x8579;  // sub_003146D0: an input equal to it is the previous buffer
constexpr uint32_t kInv255 = 0x3B808081;  // the f32 at 0x003FAF54
constexpr uint64_t kMatSize = 0x15C, kRecSize = 0x28;

// A decode that cannot go on: the row's reason (the sweep's Undecoded).
struct Why {
  char text[160];
  bool set;
};

template <size_t N>
bool look(const uint16_t (&table)[N], uint16_t value, const char* site, uint32_t* index, Why* why) {
  for (uint32_t i = 0; i < N; ++i)
    if (table[i] == value) return *index = i, true;
  say(why->text, sizeof why->text, "enum 0x%04x not in the table of %s", value, site);
  return why->set = true, false;
}

// vcvt.u32.f32: toward zero, NaN and negatives 0, saturating (ARM ARM A8.8.306).
uint32_t vcvt_u32(float x) {
  if (!(x > 0.0f)) return 0;
  if (x >= 4294967296.0f) return 0xFFFFFFFFu;
  return uint32_t(x);
}

// A model: its bytes run from `at` to the end of its file (CmbRes reads by offset, no size).
struct Model {
  View* v;
  uint64_t at;
  uint64_t size() const { return at <= v->size() ? v->size() - at : 0; }
  const uint8_t* bytes(uint64_t off, uint64_t n, Why* why) const {
    const uint8_t* p = off <= size() && n <= size() - off ? v->at(at + off, n) : nullptr;
    if (p == nullptr) {
      say(why->text, sizeof why->text, "read past the model at +0x%llx", (unsigned long long)off);
      why->set = true;
    }
    return p;
  }
};

// SOURCE, OPERAND, COMBINER, SCALE of one combiner record (sub_003146E4). A record holds u16
// GL-style enums: +0x0/+0x2 the combine modes (sub_00409640, sub_004096C0), +0x4/+0x6 the scales
// (sub_00307B20: 1, 2, 4 -> 0, 1, 2, else 0), +0x8/+0xA the buffer inputs, +0xC the three RGB
// sources and +0x18 the alpha ones (sub_00307B50), +0x12/+0x1E the operands (sub_00409740,
// sub_004097C8). A value in no entry makes the game read past the table (undefined): UNDECODED.
bool stage_words(const uint8_t* rec, uint32_t out[4], Why* why) {
  auto g = [rec](uint32_t k) { return le16(rec + 2 * k); };
  uint32_t src = 0, op = 0, x = 0;
  for (uint32_t j = 0; j < 3; ++j) {
    if (!look(kSources, g(6 + j), "sub_00307B50", &x, why)) return false;
    src |= x << (4 * j);
    if (!look(kSources, g(12 + j), "sub_00307B50", &x, why)) return false;
    src |= x << (16 + 4 * j);
    if (!look(kOpsRgb, g(9 + j), "sub_00409740", &x, why)) return false;
    op |= x << (4 * j);
    if (!look(kOpsAlpha, g(15 + j), "sub_004097C8", &x, why)) return false;
    op |= x << (12 + 4 * j);
  }
  uint32_t rgb = 0, alpha = 0;
  if (!look(kCombineRgb, g(0), "sub_00409640", &rgb, why)) return false;
  if (!look(kCombineAlpha, g(1), "sub_004096C0", &alpha, why)) return false;
  auto scale = [](uint16_t s) { return s == 2 ? 1u : s == 4 ? 2u : 0u; };
  out[0] = src, out[1] = op, out[2] = rgb | alpha << 16, out[3] = scale(g(2)) | scale(g(3)) << 16;
  return true;
}

// What a lit material (byte +0x0 not 0) itself says of its lighting, of which its program's text
// depends: LIGHTING_CONFIG0 (0x1C3), CONFIG1 (0x1C4), LUTINPUT_SELECT (0x1D1) and
// LUTINPUT_SCALE (0x1D2), the rest of them as every lit draw seen has it (CONFIG0 bits 8-11 4
// and bit 31, CONFIG1 0xFF7FFFFF). The fields, GL-style enums: +0xDC the normal map's texture
// unit (0x84C0 + n: CONFIG0 bits 22-23), +0xDE the bump mode (0x62C8 none, 0x62C9 a normal map:
// bits 28-29 1), +0xE0 not 0: the normal is renormalized (bit 30 0), +0xEB not 0: the table D0 is
// on (CONFIG1 bit 16 0), +0xF2 its input (0x62A0 the normal and the half vector: 0; 0x62A2 the
// normal and the view vector: 2), +0xF4 its scale, an f32. Read off the registers of six draws
// beside their materials (menu_link omote 0, 1 and 2, frezad 0, lightbox4 0, morpha 0; 2026-12-15
// on the PC): their programs, which the list missed while it took every lit material with D0 and
// the normal map off, are in it since. Other values of +0xDC, +0xDE, +0xF2 and +0xF4: UNDECODED.
// ASSUMPTION: +0xEA not 0 is "clamp highlights" (CONFIG0 bit 27); one lit material has it
// (zelda_gi_map 1), whose draw was not seen; flips if that draw meets a program the list misses.
template <typename Put>
bool light_words(const uint8_t* m, Put put, Why* why) {
  const uint32_t unit = le16(m + 0xDC) - 0x84C0u, mode = le16(m + 0xDE) - 0x62C8u;
  const uint32_t input = le16(m + 0xF2);
  const bool d0 = m[0xEB] != 0;
  if (unit > 2 || mode > 1 ||
      (d0 && ((input != 0x62A0 && input != 0x62A2) || le32(m + 0xF4) != 0x3F800000u))) {
    say(why->text, sizeof why->text,
        "lighting: unit 0x%04x, bump mode 0x%04x, D0 %d of input 0x%04x, scale 0x%08x",
        le16(m + 0xDC), le16(m + 0xDE), d0, input, le32(m + 0xF4));
    return why->set = true, false;
  }
  uint32_t config0 = 0x80000400u | (m[0xEA] != 0 ? 1u << 27 : 0);
  if (mode == 1) config0 |= 1u << 28 | unit << 22 | (m[0xE0] != 0 ? 0 : 1u << 30);
  put(0x1C3, config0);
  put(0x1C4, d0 ? 0xFF7EFFFFu : 0xFF7FFFFFu);
  put(0x1D1, d0 ? input - 0x62A0 : 0);
  put(0x1D2, 0);
  return true;
}

// The words of material i of the chunk at `mats` (`m` its 0x15C bytes, `count` the chunk's
// material count), the sweep's material_words(): CmbRenderer, the material bind sub_003F9B5C and
// the fragment state sub_003FAD68, called through the vtable at 0x004EBD98.
bool material_words(const Model& md, uint64_t mats, uint32_t count, const uint8_t* m,
                    bool override, Word* out, uint32_t* n, Why* why) {
  uint32_t k = 0;
  auto put = [&](uint32_t reg, uint32_t value) { out[k++] = {uint16_t(reg), value}; };
  const uint64_t recs = mats + 0xC + kMatSize * count;
  // LIGHTING_ENABLE0 (0x08F), LIGHTING_ENABLE1 (0x1C6): byte +0x0 zero gives the block at
  // 0x004E2F54 (0, 1), else the one at 0x004E2F44 (1, 0) (sub_003FA34C, 0x003FA368).
  const bool on = m[0] != 0;
  put(0x08F, on ? 1 : 0);
  put(0x1C6, on ? 0 : 1);
  if (on && !light_words(m, put, why)) return false;
  // Stages 0-5 (sub_003F9B5C 0x003F9CA0-0x003F9CF0): stage i < the s32 at +0x120 takes record
  // s16[+0x124 + 2i]; stage i >= the count: sub_0031466C, SOURCE 0x0FFF0FFF (stage 0: 0),
  // OPERAND 0, COMBINER 0, COLOR 0xFFFFFFFF, SCALE 0. TEXENV_UPDATE_BUFFER (0x0E0) bits 8-11
  // (12-15): stage k's (1-4) RGB (alpha) buffer input is not 0x8579 (sub_003146D0), stage k >=
  // the count 0 (sub_00409428, mask byte 1 only).
  const int32_t stages = int32_t(le32(m + 0x120));
  uint32_t buf[2] = {0, 0};
  for (int32_t s = 0; s < 6; ++s) {
    const uint32_t reg = pica::texenv_reg(uint32_t(s));
    if (s < stages) {
      const int16_t idx = int16_t(le16(m + 0x124 + 2 * s));
      const uint64_t rec = recs + kRecSize * uint64_t(idx < 0 ? 0 : idx);
      const uint8_t* r = idx < 0 || rec + kRecSize > md.size() ? nullptr : md.v->at(md.at + rec, kRecSize);
      if (r == nullptr) {
        say(why->text, sizeof why->text, "stage %d's record %d is outside the model", s, idx);
        return why->set = true, false;
      }
      uint8_t copy[kRecSize];
      memcpy(copy, r, kRecSize);
      uint32_t w[4];
      if (!stage_words(copy, w, why)) return false;
      put(reg, w[0]), put(reg + 1, w[1]), put(reg + 2, w[2]), put(reg + 4, w[3]);
      if (s >= 1 && s <= 4) {
        buf[0] |= uint32_t(le16(copy + 0x8) != kNoBuffer) << (s - 1);
        buf[1] |= uint32_t(le16(copy + 0xA) != kNoBuffer) << (s - 1);
      }
    } else {
      put(reg, s ? 0x0FFF0FFFu : 0), put(reg + 1, 0), put(reg + 2, 0), put(reg + 3, 0xFFFFFFFFu);
      put(reg + 4, 0);
    }
  }
  put(0x0E0, buf[0] << 8 | buf[1] << 12);
  // COLOR_OPERATION (0x100) 0x00E40100: byte 1 = 1 (sub_003141CC 0x003141F0), bytes 0, 2, 3 from
  // the mode 0x6030 (sub_00314034: 0, 0xE4, 0).
  put(0x100, 0x00E40100);
  // BLEND_FUNC (0x101), BLEND_COLOR (0x103): byte +0x138 == 1 (sub_004C34AC 0x004C358C), else
  // 0x01010000 and 0. Under the override flag (renderer +0x10, byte +0xB) a blend-off material
  // (byte 0) gets the 12 bytes the literal at 0x003FAF34 names (sub_003FAD68 0x003FADD0): enable
  // 1, sources 6, 1, destinations 7, 0, equations 0, colour 0xFFFFFFFF; another byte leaves the
  // parse's record unset (UNDECODED).
  bool blend = m[0x138] == 1;
  if (override && m[0x138] == 0) {
    put(0x101, 0x01760000), put(0x103, 0xFFFFFFFFu);
    blend = true;
  } else if (override && !blend) {
    say(why->text, sizeof why->text,
        "override with blend byte %d: the parse leaves its record unset", m[0x138]);
    return why->set = true, false;
  } else if (blend) {
    // Equations +0x140 (RGB), +0x148 (alpha) through 0x004EA360, sources +0x13C, +0x144
    // (0x004EA320), destinations +0x13E, +0x146 (0x004EA340); BLEND_FUNC = eq | eq_a << 8 |
    // src << 16 | dst << 20 | src_a << 24 | dst_a << 28 (sub_003141CC).
    uint32_t e = 0, ea = 0, s = 0, d = 0, sa = 0, da = 0;
    if (!look(kBlendEqs, le16(m + 0x140), "0x004EA360", &e, why) ||
        !look(kBlendEqs, le16(m + 0x148), "0x004EA360", &ea, why) ||
        !look(kBlendFactors, le16(m + 0x13C), "0x004EA320", &s, why) ||
        !look(kBlendFactors, le16(m + 0x13E), "0x004EA340", &d, why) ||
        !look(kBlendFactors, le16(m + 0x144), "0x004EA320", &sa, why) ||
        !look(kBlendFactors, le16(m + 0x146), "0x004EA340", &da, why))
      return false;
    // BLEND_COLOR: bytes the f32 at +0x14C..+0x158 times 255, vcvt.u32 (toward zero, negative
    // 0), low byte. One single-precision product per statement (no fused multiply-add: the
    // game's VFP rounds each).
    uint32_t colour = 0;
    for (uint32_t c = 0; c < 4; ++c) {
      float v;
      memcpy(&v, m + 0x14C + 4 * c, 4);
      const float x = v * 255.0f;
      colour |= (vcvt_u32(x) & 0xFF) << (8 * c);
    }
    put(0x101, e | ea << 8 | s << 16 | d << 20 | sa << 24 | da << 28);
    put(0x103, colour);
  } else {
    put(0x101, 0x01010000), put(0x103, 0);
  }
  // FRAGOP_ALPHA_TEST (0x104): (s8 +0x130) | func(u16 +0x132, table 0x004EA36C) << 4 | ref << 8,
  // ref = vcvt.u32(0.5 + (u8 +0x131 * f32 at 0x003FAF54) * 255) (sub_003FAD68 0x003FAEEC,
  // sub_00313EE4); under the override the enable is 0 (0x003FAF10). Each step one rounding.
  float inv;
  memcpy(&inv, &kInv255, 4);
  const float a = float(m[0x131]) * inv;
  const float b = a * 255.0f;
  const float c = 0.5f + b;
  const uint32_t ref = vcvt_u32(c);
  const uint32_t enable = override ? 0 : uint32_t(int32_t(int8_t(m[0x130])));
  uint32_t func = 0;
  if (!look(kCompares, le16(m + 0x132), "0x004EA36C", &func, why)) return false;
  put(0x104, enable | func << 4 | ref << 8);
  // COLORBUFFER_READ (0x112): 0xF when the blend is on, else 0 (sub_00313D6C with the mode
  // 0x6030 and a full colour mask). ASSUMPTION (the sweep's): the colour mask is full (0xF);
  // flips if a draw writes a partial mask.
  put(0x112, blend ? 0xF : 0);
  *n = k;
  return true;
}

// The walk's state: the row visitor, the counts, and the models of the file at hand.
struct Walk {
  Visit visit;
  void* ctx;
  Counts* counts;
  View view;
  uint8_t* mats = nullptr;  // a model's material chunk, copied (the view's window moves)
  uint64_t mats_cap = 0;
  struct Named {
    uint64_t at;
    char name[300];
  };
  Named* models = nullptr;
  uint32_t nmodels = 0, capmodels = 0;
  bool oom = false;
};

void row(Walk& w, const char* archive, const char* model, int32_t material, bool override,
         const Word* words, uint32_t n, const char* why) {
  w.visit(w.ctx, {archive, model, material, override, words, n, why});
}

void undecoded_row(Walk& w, const char* archive, const char* model, const char* why) {
  ++w.counts->rows, ++w.counts->undecoded_rows, w.counts->undecoded_variants += 2;
  row(w, archive, model, -1, false, nullptr, 0, why);
  row(w, archive, model, -1, true, nullptr, 0, why);
}

// The rows of one model (the sweep's model_rows): CmbRes (sub_0031FF64): the u32 at +0x28 is the
// offset of the materials' chunk (sub_004C34AC with model + it): u32 count at +0x8, the materials
// from +0xC, 0x15C bytes each, then the combiner records, 0x28 bytes each.
#ifdef LIVE_CATALOG
// The same mesh signatures as rom-recipes.py layouts(). Each View read
// can move its window, so keep offsets and copy fields before reading again.
bool mesh_layouts(const Model& md, unsigned count, uint8_t* masks, Why* why) {
  auto read = [&](uint64_t at, unsigned n) { return md.bytes(at, n, why); };
  auto p = read(0x30, 4);
  if (!p) return false;
  uint64_t root = le32(p);
  p = read(root, 16);
  if (!p || memcmp(p, "sklm", 4)) return false;
  uint64_t meshes = root + le32(p + 8), shapes = root + le32(p + 12);
  p = read(shapes, 12);
  if (!p || memcmp(p, "shp ", 4)) return false;
  unsigned ns = le32(p + 8);
  p = read(meshes, 12);
  if (!p || memcmp(p, "mshs", 4)) return false;
  unsigned nm = le32(p + 8);
  for (uint64_t i = 0; i < nm; ++i) {
    p = read(meshes + 16 + 4*i, 4);
    if (!p || le16(p) >= ns || p[2] >= count) return false;
    unsigned material = p[2];
    p = read(shapes + 16 + 2*le16(p), 2);
    if (!p) return false;
    p = read(shapes + le16(p), 44 + 7*28 + 4);
    if (!p || memcmp(p, "sepd", 4)) return false;
    constexpr unsigned types[] = {0x1406, 0x1400, 0x1401, 0x1402, 0, 0, 0x1401, 0x1401};
    bool packed = true;
    for (unsigned j = 0; j < 8; ++j)
      if ((le16(p + 10) >> j & 1) && (!types[j] || le32(p + 44 + 28*j) != types[j]))
        packed = false;
    masks[material] |= 1u << packed;
  }
  return true;
}
#endif

void model_rows(Walk& w, const char* archive, const char* name, uint64_t at) {
  Model md = {&w.view, at};
  Why why = {};
  const uint8_t* p = md.bytes(0x28, 4, &why);
  const uint64_t mats = p != nullptr ? le32(p) : 0;
  p = p != nullptr ? md.bytes(mats + 0x8, 4, &why) : nullptr;
  if (p == nullptr) return undecoded_row(w, archive, name, why.text);
  const uint32_t count = le32(p);
  if (count > 0x1000 || mats + 0xC + kMatSize * count > md.size()) {
    say(why.text, sizeof why.text, "material count %u does not fit the model", count);
    return undecoded_row(w, archive, name, why.text);
  }
#ifdef LIVE_CATALOG
  uint8_t layouts[0x1000] = {};
  if (count && !mesh_layouts(md, count, layouts, &why))
    return undecoded_row(w, archive, name, "invalid CMB mesh layout");
#endif
  if (count != 0) ++w.counts->models;  // the sweep counts a model by its material rows
  const uint64_t bytes = kMatSize * count;
  if (bytes > w.mats_cap) {
    uint8_t* b = static_cast<uint8_t*>(realloc(w.mats, bytes));
    if (b == nullptr) return void(w.oom = true);
    w.mats = b, w.mats_cap = bytes;
  }
  if (count != 0) {
    p = md.bytes(mats + 0xC, bytes, &why);
    if (p == nullptr) return undecoded_row(w, archive, name, why.text);
    memcpy(w.mats, p, bytes);
  }
  for (uint32_t i = 0; i < count; ++i) {
    ++w.counts->rows;
    bool any = false;
    for (int v = 0; v < 2; ++v) {
      Word words[kMaxWords];
      uint32_t n = 0;
      Why vwhy = {};
      if (material_words(md, mats, count, w.mats + kMatSize * i, v == 1, words, &n, &vwhy)) {
        const auto* m = w.mats + kMatSize * i;
        Row variant = {archive, name, int32_t(i), v == 1, words, n, nullptr,
                        m[4], m[0x134], m[0x135], le16(m + 0x136)};
#ifdef LIVE_CATALOG
        variant.layouts = layouts[i];
#endif
        w.visit(w.ctx, variant);
      } else {
        any = true;
        ++w.counts->undecoded_variants;
        row(w, archive, name, int32_t(i), v == 1, nullptr, 0, vwhy.text);
      }
    }
    if (any) ++w.counts->undecoded_rows;
  }
}

bool add_model(Walk& w, uint64_t at, const char* name) {
  if (w.nmodels == w.capmodels) {
    const uint32_t cap = w.capmodels ? 2 * w.capmodels : 64;
    Walk::Named* m = static_cast<Walk::Named*>(realloc(w.models, cap * sizeof *m));
    if (m == nullptr) return w.oom = true, false;
    w.models = m, w.capmodels = cap;
  }
  Walk::Named& m = w.models[w.nmodels++];
  m.at = at;
  snprintf(m.name, sizeof m.name, "%s", name);
  return true;
}

bool u32_at(View& v, uint64_t off, uint32_t* out) {
  const uint8_t* p = v.at(off, 4);
  if (p == nullptr) return false;
  *out = le32(p);
  return true;
}

// The cmb models of a ZAR archive (ObjectBankArchive, sub_0031b124 0x0031B124-0x0031B1F8; the cmb
// model getter sub_00358EF8): the header's u16 at +0x8 is the number of types, the u32 at +0xC,
// +0x10 and +0x14 the offsets of the type table, the file table and the data-offset table. A type
// is 16 bytes: +0x0 its file count, +0x4 the offset of its u32 index list, +0x8 the offset of its
// name, which the loader compares with the names of the table at 0x0050BBA0 ("cmb" is entry 0).
// Model k is at start + data[list[k]] (0x00358F5C-0x00358F84). ASSUMPTION (the sweep's): the file
// table's entry i (8 bytes) holds at +0x4 the offset of file i's name; only names rows; flips if
// a cmb's name in the table does not end in ".cmb" (tests/rom/checks/material-sweep.sh).
// False, with `why`, where the sweep's parse raises: the whole archive is one UNDECODED row.
bool zar_models(Walk& w, Why* why) {
  View& v = w.view;
  auto fail = [why](const char* what, uint64_t off) {
    say(why->text, sizeof why->text, "archive: %s at 0x%llx", what, (unsigned long long)off);
    return why->set = true, false;
  };
  const uint8_t* p = v.at(0x8, 2);
  if (p == nullptr) return fail("type count", 0x8);
  const uint32_t types = le16(p);
  uint32_t tt, ft, dt;
  if (!u32_at(v, 0xC, &tt) || !u32_at(v, 0x10, &ft) || !u32_at(v, 0x14, &dt))
    return fail("table offsets", 0xC);
  for (uint32_t t = 0; t < types; ++t) {
    uint32_t count, list, name;
    const uint64_t e = tt + 16ull * t;
    if (!u32_at(v, e, &count) || !u32_at(v, e + 4, &list) || !u32_at(v, e + 8, &name))
      return fail("type entry", e);
    p = v.at(name, 4);
    if (p == nullptr || memcmp(p, "cmb\0", 4) != 0) continue;
    for (uint32_t k = 0; k < count; ++k) {
      uint32_t i, off, no;
      if (!u32_at(v, list + 4ull * k, &i)) return fail("index list", list + 4ull * k);
      if (!u32_at(v, dt + 4ull * i, &off)) return fail("data offset", dt + 4ull * i);
      if (!u32_at(v, ft + 8ull * i + 4, &no)) return fail("file table", ft + 8ull * i + 4);
      // The name: bytes up to the first NUL from `no` (latin-1, as the sweep decodes it).
      char fname[256];
      size_t o = 0;
      bool ended = false;
      for (uint64_t b = no; b < v.size(); ++b) {
        p = v.at(b, 1);
        if (p == nullptr) break;
        if (*p == 0) {
          ended = true;
          break;
        }
        if (*p < 0x80 && o + 1 < sizeof fname) fname[o++] = char(*p);
        else if (*p >= 0x80 && o + 2 < sizeof fname)
          fname[o++] = char(0xC0 | *p >> 6), fname[o++] = char(0x80 | (*p & 0x3F));
      }
      if (!ended) return fail("file name without its end", no);
      fname[o] = 0;
      char model[300];
      snprintf(model, sizeof model, "%u:%s", k, fname);
      if (!add_model(w, off, model)) return false;
    }
  }
  return true;
}

// The models a room's mesh command reaches (sub_003A590C): the mesh header is at base + the
// command's u32 at +0x4; its byte +0x0 is the kind (0: entries of 8 bytes, two u32 model offsets
// each, 0x003A5968-0x003A59D4; 2: entries of 16 bytes, s16 x, y, z, then two u32 offsets at +0x8
// and +0xC, 0x003A59FC-0x003A5A6C; any other kind loads no model), +0x1 the entry count, the u32
// at +0x4 the entries' offset; an offset 0 is no model; each is relative to base (sub_00317E30
// hands base + offset to CmbRes). ASSUMPTION (the sweep's): base is the file's start + 0x10, where
// its commands begin, 8 bytes each with the code in byte 0, ending at code 0x14, the mesh command
// being code 0x0A; flips if a room's mesh offsets lead to no model the parser accepts
// (tests/rom/checks/material-sweep.sh counts room models).
bool zsi_models(Walk& w, Why* why) {
  View& v = w.view;
  auto fail = [why](const char* what, uint64_t off) {
    say(why->text, sizeof why->text, "archive: %s at 0x%llx", what, (unsigned long long)off);
    return why->set = true, false;
  };
  const uint64_t base = 0x10;
  for (uint64_t c = base; v.size() >= 7 && c < v.size() - 7; c += 8) {
    const uint8_t* p = v.at(c, 1);
    if (p == nullptr) return fail("command", c);
    const uint8_t code = p[0];
    if (code == 0x14) break;
    if (code != 0x0A) continue;
    uint32_t hoff;
    if (!u32_at(v, c + 4, &hoff)) return fail("command", c + 4);
    const uint64_t h = base + hoff;
    p = v.at(h, 2);
    if (p == nullptr) return fail("mesh header", h);
    const uint8_t kind = p[0], count = p[1];
    uint32_t eoff;
    if (!u32_at(v, h + 4, &eoff)) return fail("mesh header", h + 4);
    const uint64_t entries = base + eoff;
    if (kind != 0 && kind != 2) continue;
    const uint64_t size = kind == 0 ? 8 : 16, first = kind == 0 ? 0 : 8;
    for (uint32_t e = 0; e < count; ++e) {
      for (uint32_t s = 0; s < 2; ++s) {
        uint32_t off;
        const uint64_t at = entries + size * e + first + 4 * s;
        if (!u32_at(v, at, &off)) return fail("mesh entry", at);
        if (off == 0) continue;
        char model[32];
        snprintf(model, sizeof model, "mesh %u.%u", e, s);
        if (!add_model(w, base + off, model)) return false;
      }
    }
  }
  return true;
}

struct WalkFiles {
  Walk* w;
  const RomFs* fs;
};

bool walk_file(void* ctx, const char* path, uint64_t offset, uint64_t size) {
  WalkFiles& f = *static_cast<WalkFiles*>(ctx);
  Walk& w = *f.w;
  ++w.counts->files;
  const bool zar = ends_with(path, ".zar"), zsi = ends_with(path, ".zsi"),
             cmb = ends_with(path, ".cmb");
  if (!zar && !zsi && !cmb) return true;
  ++w.counts->archives;
  // The sweep reads the file whole; one that runs past the image is read short.
  if (offset > f.fs->size) offset = f.fs->size;
  if (size > f.fs->size - offset) size = f.fs->size - offset;
  w.view.open(f.fs->fd, f.fs->base + offset, size);
  w.nmodels = 0;
  Why why = {};
  if (cmb) {
    add_model(w, 0, "-");
  } else if (!(zar ? zar_models(w, &why) : zsi_models(w, &why))) {
    if (w.oom) return false;
    undecoded_row(w, path, "-", why.text);
    return true;
  }
  for (uint32_t m = 0; m < w.nmodels && !w.oom; ++m) model_rows(w, path, w.models[m].name, w.models[m].at);
  return !w.oom;
}

// The output map the game's upload of `d`'s executable leaves in SH_OUTMAP_TOTAL (0x04F),
// SH_OUTMAP_O0-O6 (0x050-0x056) and VSH_OUTMAP_MASK (0x2BD), from its output table (SHBIN -
// 3dbrew.html, "Output Table Entry": type, register, component mask) and the semantics of
// GPU_Internal Registers - 3dbrew.html (GPUREG_SH_OUTMAP_Oi: 0x1F for an unused component).
// ASSUMPTION: each register named by an entry is one output, in register order (the mask's bits);
// an entry's i-th set component gets its type's i-th semantic (position 0x00-0x03, normquat
// 0x04-0x07, color 0x08-0x0B, texcoord0 0x0C-0x0D, texcoord0w 0x10, texcoord1 0x0E-0x0F, texcoord2
// 0x16-0x17, view 0x12-0x14), a component past its type's semantics and every other one 0x1F;
// flips if a draw of the game with this program reads another output map (tools/shader-list
// --capture, tests/rom/checks/shader-list.sh, compares every draw's).
constexpr uint8_t kSemBase[9] = {0x00, 0x04, 0x08, 0x0C, 0x10, 0x0E, 0x16, 0xFF, 0x12};
constexpr uint8_t kSemCount[9] = {4, 4, 4, 2, 1, 2, 2, 0, 3};

}  // namespace

bool walk(const RomFs& fs, Visit visit, void* ctx, Counts* counts, char* err, size_t err_size) {
  *counts = {};
  Walk w;
  w.visit = visit, w.ctx = ctx, w.counts = counts;
  WalkFiles f = {&w, &fs};
  const bool ok = each_file(fs, walk_file, &f, err, err_size);
  if (w.oom) say(err, err_size, "no memory for a model's materials");
  free(w.mats);
  free(w.models);
  return ok && !w.oom;
}

bool vertex_from_shbin(const uint8_t* d, size_t n, Vertex* out, char* err, size_t err_size,
                       char** glsl) {
  *out = {};
  if (glsl != nullptr) *glsl = nullptr;
  auto in = [n](uint64_t off, uint64_t len) { return off <= n && len <= n - off; };
  // DVLB: magic, the number of DVLEs, their offsets (relative to the DVLB's start); the DVLP
  // follows the offset table.
  if (!in(0, 8) || memcmp(d, "DVLB", 4) != 0) return say(err, err_size, "not a DVLB"), false;
  const uint32_t ndvle = le32(d + 4);
  if (ndvle == 0 || !in(8, 4ull * ndvle)) return say(err, err_size, "no DVLE"), false;
  const uint64_t dvlp = 8 + 4ull * ndvle;
  if (!in(dvlp, 0x28) || memcmp(d + dvlp, "DVLP", 4) != 0)
    return say(err, err_size, "no DVLP after the header"), false;
  // DVLP +0x8/+0xC the blob's offset (from the DVLP) and size in words, +0x10/+0x14 the
  // operand descriptors' offset and count (8 bytes each).
  const uint64_t code = dvlp + le32(d + dvlp + 0x8), ncode = le32(d + dvlp + 0xC);
  const uint64_t ops = dvlp + le32(d + dvlp + 0x10), nops = le32(d + dvlp + 0x14);
  if (ncode > pica::kShaderCodeWords || nops > pica::kShaderOpdescs || !in(code, 4 * ncode) ||
      !in(ops, 8 * nops))
    return say(err, err_size, "the program or its descriptors do not fit"), false;
  // ASSUMPTION: the game draws its models with the first executable (CmbVShader.shbin has one).
  const uint64_t e = le32(d + 8);
  if (!in(e, 0x40) || memcmp(d + e, "DVLE", 4) != 0 || d[e + 6] != 0)
    return say(err, err_size, "the first DVLE is not a vertex shader"), false;
  const uint32_t main = le32(d + e + 0x8);
  const uint64_t outs = e + le32(d + e + 0x28), nouts = le32(d + e + 0x2C);
  if (!in(outs, 8 * nouts)) return say(err, err_size, "the output table does not fit"), false;
  uint32_t map[16], mask = 0;
  for (uint32_t r = 0; r < 16; ++r) map[r] = 0x1F1F1F1Fu;
  for (uint64_t i = 0; i < nouts; ++i) {
    const uint8_t* o = d + outs + 8 * i;
    const uint32_t type = le16(o), reg = le16(o + 2), comps = le16(o + 4);
    if (type > 8 || type == 7 || reg >= pica::kShaderOutputs || (comps & ~0xFu) != 0)
      return say(err, err_size, "output entry %u: type %u register %u mask %u", unsigned(i), type,
                 reg, comps),
             false;
    mask |= 1u << reg;
    uint32_t next = 0;
    for (uint32_t c = 0; c < 4; ++c) {
      if (!(comps >> c & 1)) continue;
      if (next < kSemCount[type]) {
        map[reg] = (map[reg] & ~(0xFFu << (8 * c))) | uint32_t(kSemBase[type] + next) << (8 * c);
      }
      ++next;
    }
  }
  // ASSUMPTION: the upload writes the blob from code word 0 (CODETRANSFER_INDEX 0) and each
  // operand descriptor as the first u32 of its 8-byte entry from descriptor 0, the entry point
  // the DVLE's main offset (VSH_ENTRYPOINT, 0x7FFF in bits 16-31 as vsh_config() requires); flips
  // if the GLSL of a draw of the game with this program differs (the same --capture check).
  pica::Gpu g;
  auto w = [&g](uint32_t id, uint32_t value) {
    const uint32_t words[2] = {value, id | 0xFu << 16};
    g.submit(words, 2);
  };
  w(0x2CB, 0);
  for (uint64_t i = 0; i < ncode; ++i) w(0x2CC, le32(d + code + 4 * i));
  w(0x2D5, 0);
  for (uint64_t i = 0; i < nops; ++i) w(0x2D6, le32(d + ops + 8 * i));
  w(0x2BA, 0x7FFF0000u | (main & 0xFFFF));
  w(0x2B0, 0x7FFF0000u);
  uint32_t total = 0;
  for (uint32_t r = 0; r < pica::kShaderOutputs; ++r)
    if (mask >> r & 1) w(0x050 + total++, map[r]);
  w(0x04F, total);
  w(0x2BD, mask);
  if (g.status().stop != pica::Stop::kNone)
    return say(err, err_size, "the upload stops at 0x%03x", g.status().id), false;
  uint32_t stop = pica::vsh_config(g, &out->config);
  if (stop != pica::kNumRegs) return say(err, err_size, "vsh_config stops at 0x%03x", stop), false;
  char* source = nullptr;
  stop = pica::vsh_glsl(g, out->config, &source, &out->inputs);
  if (stop != pica::kNumRegs) return say(err, err_size, "vsh_glsl stops at 0x%x", stop), false;
  out->glsl_hash = fnv(source, strlen(source));
  if (glsl != nullptr) *glsl = source;
  else free(source);
  return true;
}

// --- the list -----------------------------------------------------------------------------------
List::~List() {
  free(vertex_glsl_);
  free(programs_);
  for (uint32_t i = 0; i < ntext_; ++i) free(texts_[i]);
  free(texts_);
  free(hashes_);
}

bool List::seen(uint64_t key) {
  if (key == 0) {
    const bool was = zero_hash_;
    zero_hash_ = true;
    return was;
  }
  if (2 * (nhashes_ + 1) > caphashes_) {
    const uint32_t cap = caphashes_ ? 2 * caphashes_ : 4096;
    uint64_t* t = static_cast<uint64_t*>(calloc(cap, sizeof *t));
    if (t == nullptr) return failed_ = true, true;
    for (uint32_t i = 0; i < caphashes_; ++i) {
      if (hashes_[i] == 0) continue;
      uint32_t j = uint32_t(hashes_[i]) & (cap - 1);
      while (t[j] != 0) j = (j + 1) & (cap - 1);
      t[j] = hashes_[i];
    }
    free(hashes_);
    hashes_ = t, caphashes_ = cap;
  }
  uint32_t j = uint32_t(key) & (caphashes_ - 1);
  for (; hashes_[j] != 0; j = (j + 1) & (caphashes_ - 1))
    if (hashes_[j] == key) return true;
  hashes_[j] = key;
  ++nhashes_;
  return false;
}

const char* List::intern(const char* text) {
  for (uint32_t i = 0; i < ntext_; ++i)
    if (strcmp(texts_[i], text) == 0) return texts_[i];
  if (ntext_ == captext_) {
    const uint32_t cap = captext_ ? 2 * captext_ : 16;
    char** t = static_cast<char**>(realloc(texts_, cap * sizeof *t));
    if (t == nullptr) return failed_ = true, nullptr;
    texts_ = t, captext_ = cap;
  }
  char* copy = strdup(text);
  if (copy == nullptr) return failed_ = true, nullptr;
  return texts_[ntext_++] = copy;
}

bool List::glsl(uint32_t i, char** source) const {
  *source = nullptr;
  if (i >= n_) return false;
  const Program& p = programs_[i];
  return pica::combiner_glsl(p.c, vertex_.config, p.textures, source, p.alpha_func, p.count) ==
         pica::kNumRegs;
}

// The program of these inputs, translated as fshader::Cache::get translates them; listed when
// its text is new. False when combiner_glsl() stops.
bool List::add_program(const pica::Combiner& c, const char* text, uint8_t alpha_func,
                       uint8_t count) {
  char* source = nullptr;
  if (pica::combiner_glsl(c, vertex_.config, text, &source, alpha_func, count) != pica::kNumRegs)
    return false;
  const uint64_t hash = fnv(source, strlen(source));
  free(source);
  if (observe && origin_) observe(*origin_, hash, c.unknown_alpha, c.fog);
  if (seen(hash) || failed_) return true;
  if (n_ == cap_) {
    const uint32_t cap = cap_ ? 2 * cap_ : 256;
    Program* p = static_cast<Program*>(realloc(programs_, cap * sizeof *p));
    if (p == nullptr) return failed_ = true, true;
    programs_ = p, cap_ = cap;
  }
  programs_[n_++] = {c, text, alpha_func, count, hash};
  if (count == pica::kCountFactorNonZero) ++counts_n_;
  return true;
}

// The lighting registers each variant starts from (tools/material-judge.cpp's kLights, the setup
// pica::lighting_check() lets through: one light, ambient only, nothing else enabled), so that a
// lit material's combiner is decoded with what the material itself selects (light_words()); the
// scene's lights are uniforms of the program, not its text.
// With TEXUNIT_CONFIG (0x080) 0x7, which no material writes: units 0-2 on, so that a
// material's texture sources are read as the game's draws read them (a unit that is off reads
// (0, 0, 0, 0), combiner_config()); texture 3 off, as in the game's draws seen (0x00011001).
constexpr uint32_t kLights[][2] = {{0x1C0, 0},          {0x1C2, 0},          {0x1D9, 0},
                                   {0x1C3, 0x80000400}, {0x1C4, 0xFF7FFFFF}, {0x142, 0},
                                   {0x149, 0},          {0x080, 0x7}};

// One decoded variant, in pipeline::Pipeline::draw's order: combiner_config(); the alpha test
// Never makes no program; the texture units the stages read (texunit_coords, texunit_glsl); the
// program with the fog off and on (fog is set by code per scene: both are met in play, S29).
// When the colour channels depend on the lighting's output with lighting off and the draw gets
// past fragment_ops() and lighting_off_shown() (the sweep's MAYBE), the draw counts its
// fragments; under zero_factor() with the kCountFactorNonZero program, listed too.
void List::add(const Row& row) {
  origin_ = &row;
  ++variants_;
  add_variant(row.words, row.n, skips_);
  origin_ = nullptr;
}

bool List::add_variant(const Word* words, uint32_t n, uint32_t* skips) {
  pica::Gpu g;
  for (const auto& r : kLights) {
    const uint32_t w[2] = {r[1], r[0] | 0xFu << 16};
    g.submit(w, 2);
  }
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t w[2] = {words[i].value, uint32_t(words[i].reg) | 0xFu << 16};
    g.submit(w, 2);
  }
  if (g.status().stop != pica::Stop::kNone) return ++skips[kSkipWrite], false;
  pica::Combiner c;
  if (pica::combiner_config(g, &c) != pica::kNumRegs) return ++skips[kSkipCombiner], false;
  pica::Fragment f;
  if (pica::fragment_config(g, &f) != pica::kNumRegs) return ++skips[kSkipFragment], false;
  if (f.alpha_func == 0) return ++skips[kSkipNever], false;
  const uint32_t units = c.sources >> pica::kSrcTexture0 & 7;
  const char* text = nullptr;
  if (units != 0) {
    for (uint32_t u = 0; u < 3; ++u) {
      uint8_t uv[2];
      if ((units >> u & 1) && !pica::texunit_coords(vertex_.config, u, uv))
        return ++skips[kSkipTexcoords], false;
    }
    char buf[1024];
    if (!pica::texunit_glsl(c, vertex_.config, units, buf, sizeof buf))
      return ++skips[kSkipTexcoords], false;
    text = intern(buf);
    if (text == nullptr) return false;
  }
  const bool counted = c.unknown_rgb && pica::fragment_ops(g) == pica::kNumRegs &&
                       pica::lighting_off_shown(c, f) == pica::kNumRegs &&
                       pica::zero_factor(c, nullptr, nullptr);
  for (int fog = 0; fog < 2; ++fog) {
    c.fog = fog != 0;
    if (!add_program(c, text, f.alpha_func, pica::kCountNone)) return ++skips[kSkipGlsl], false;
    if (counted && !add_program(c, text, f.alpha_func, pica::kCountFactorNonZero))
      return ++skips[kSkipGlsl], false;
  }
  return true;
}

namespace {

struct Find {
  const char* path;
  uint64_t offset, size;
  bool found;
};

bool find_file(void* ctx, const char* path, uint64_t offset, uint64_t size) {
  Find& f = *static_cast<Find*>(ctx);
  if (f.found || strcmp(path, f.path) != 0) return true;
  f.offset = offset, f.size = size, f.found = true;
  return true;
}

void add_row(void* ctx, const Row& r) {
  if (r.why == nullptr) static_cast<List*>(ctx)->add(r);
}

}  // namespace

bool List::make(const RomFs& fs, char* err, size_t err_size) {
  Find f = {kVertexShbin, 0, 0, false};
  if (!each_file(fs, find_file, &f, err, err_size)) return false;
  if (!f.found) return say(err, err_size, "no %s in the RomFS", kVertexShbin), false;
  if (f.size == 0 || f.size > (1u << 20))
    return say(err, err_size, "%s: size %llu", kVertexShbin, (unsigned long long)f.size), false;
  uint8_t* d = static_cast<uint8_t*>(malloc(f.size));
  if (d == nullptr) return say(err, err_size, "no memory for %s", kVertexShbin), false;
  char why[160] = "";
  const bool read = read_at(fs, f.offset, d, f.size);
  free(vertex_glsl_);
  vertex_glsl_ = nullptr;
  const bool vertex =
      read && vertex_from_shbin(d, f.size, &vertex_, why, sizeof why, &vertex_glsl_);
  free(d);
  if (!vertex)
    return say(err, err_size, "%s: %s", kVertexShbin, read ? why : "cannot be read"), false;
  if (!walk(fs, add_row, this, &counts_, err, err_size)) return false;
  if (failed_) return say(err, err_size, "no memory for the list"), false;
  return true;
}

// --- the code's materials (code.elf) ------------------------------------------------------------
// A code material is a template of 0x118 bytes the game hands sub_00348F34, which copies it into
// a draw object; the draw binds it with sub_003FB9AC (from sub_003FB5EC): the s32 at +0x24 is the
// stage count, stage i < it takes the combiner record at +0x28 + 0x28 i (the CMB's 0x28-byte
// layout, decoded by the same sub_003146E4 as stage_words()), stage i >= it sub_0031466C's
// defaults (0x003FBA18-0x003FBA8C). The facts below are code.elf's (USA Rev 1; addresses, never
// bytes), read with llvm-objdump at the call sites each names; REA's decompiler did not run on
// this image in this round (no procedure at those addresses in its analysis).
namespace {

// The loaded segments of an ELF32 (little-endian ARM, as romtool's write_code_elf makes it).
struct Elf {
  const uint8_t* d;
  size_t n;
  struct Seg {
    uint32_t va, off, size;
  } seg[8];
  uint32_t nseg;
  // Bytes [va, va + len) of one segment's file image, or nullptr.
  const uint8_t* at(uint32_t va, uint32_t len) const {
    for (uint32_t i = 0; i < nseg; ++i)
      if (va >= seg[i].va && len <= seg[i].size && va - seg[i].va <= seg[i].size - len)
        return d + seg[i].off + (va - seg[i].va);
    return nullptr;
  }
};

bool elf_open(const uint8_t* d, size_t n, Elf* e, char* err, size_t err_size) {
  *e = {d, n, {}, 0};
  if (d == nullptr || n < 0x34 || memcmp(d, "\x7F" "ELF", 4) != 0 || d[4] != 1 || d[5] != 1)
    return say(err, err_size, "code.elf is not a little-endian ELF32"), false;
  const uint32_t phoff = le32(d + 0x1C), phent = le16(d + 0x2A), phnum = le16(d + 0x2C);
  if (phent < 0x20 || phnum == 0 || phoff > n || uint64_t(phent) * phnum > n - phoff)
    return say(err, err_size, "code.elf's program headers do not fit"), false;
  for (uint32_t i = 0; i < phnum; ++i) {
    const uint8_t* p = d + phoff + uint64_t(phent) * i;
    if (le32(p) != 1) continue;  // PT_LOAD
    const uint32_t off = le32(p + 4), va = le32(p + 8), size = le32(p + 0x10);
    if (off > n || size > n - off || e->nseg == 8)
      return say(err, err_size, "code.elf's segment %u does not fit", i), false;
    e->seg[e->nseg++] = {va, off, size};
  }
  if (e->nseg == 0) return say(err, err_size, "code.elf has no loaded segment"), false;
  return true;
}

constexpr uint32_t kTemplateSize = 0x118;  // sub_004138F4: two templates 0x118 apart
// The combiner record table (7 records from 0x004FA528) that static initializers copy into
// templates at start, three groups as they copy them: sub_00413570 the three from 0x004FA528 into
// the template at 0x0051B79C (+0x28, +0x50, +0x78; its count 3), sub_00414228 the three from
// 0x004FA5A0 into the template at 0x0051F470 and the one at 0x004FA618 into the next one's first
// stage (+0x140), 0x004135BC that one into the template at 0x0051E908. ASSUMPTION: every
// template whose stages code fills at start (its records zero in the image) gets one of these
// groups as a whole, its count the group's size; flips if a draw of a code material meets a
// program the list does not hold (tools/shader-list --capture prints it as a miss).
constexpr uint32_t kRecordGroups[][3] = {
    {0x004FA528, 0x004FA550, 0x004FA578}, {0x004FA5A0, 0x004FA5C8, 0x004FA5F0}, {0x004FA618}};
constexpr uint32_t kGroupSize[] = {3, 3, 1};
// Templates the game draws with, whose records are in the image: the 79 of the table at
// 0x004FA640 (sub_004A3638 takes entry r5 for sub_00348F34, and entry r5 of the table at
// 0x004FA77C, its next, with the same index: 79 entries), and the two sub_0033AB60 hands it
// (0x0033AC64, 0x0033ACA0). sub_003432D4 is a second constructor, sub_00348F34 without its
// setting of the template's flag bits 0x40 and 0x80 (0x00348FB0): sub_004A3638 hands it
// entries 15, 46 and 47 (0x004A3680-0x004A368C), sub_002925AC the template at 0x005246E0
// (0x00292608). The seven after it in kTemplates were found from the other side (2026-12-15):
// replays met seven programs the list missed, whose stages are those templates' records, and one
// literal names each template (0x004509FC, 0x00472D78, 0x0044F9F4, 0x001A7B44, 0x0024C63C,
// 0x00231CB8, 0x003F80D0). ASSUMPTION: a draw of a second-class template has the alpha test off
// or on with Greater (the recorded draws of 0x005246E0: on, Greater; of first-class ones: off);
// both are listed; flips if a draw of one meets a program the list does not hold.
constexpr uint32_t kTemplateTable = 0x004FA640, kTemplateTableEntries = 79;
constexpr uint32_t kSecondClassEntries[] = {15, 46, 47};
struct Named {
  uint32_t va;
  bool second;
};
constexpr Named kTemplates[] = {{0x0051D10C, false}, {0x0051D224, false}, {0x005246E0, true},
                                {0x004DAB68, false}, {0x004DB3A8, false}, {0x004DD954, false},
                                {0x00516044, false}, {0x00529F44, false}, {0x00535E9C, false},
                                {0x004D76E8, false}};
constexpr uint32_t kNamedTemplates = sizeof kTemplates / sizeof kTemplates[0];
// FRAGOP_ALPHA_TEST of a code material: off, and on with Greater (6) and the reference 0 (the
// reference is a uniform, not part of the program).
constexpr uint32_t kAlphaOff = 0, kAlphaGreater = 0x61;
// A combiner sub_002DA99C builds in code (0x002DAA58-0x002DAADC; sub_002DAE70, sub_004A4158 and
// sub_004C8E70 build the same) on the stack: one stage, the record's u16 below, the RGB operand
// of its second source 0x0302 when a texture's format is 0x6756, else 0x0300 (0x002DAA80,
// 0x002DAAA8): both listed.
constexpr uint16_t kBuiltRecord[2][20] = {
    {0x2100, 0x2100, 1, 1, 0x8579, 0x8579, 0x8577, 0x84C0, 0x8576, 0x0300, 0x0300, 0x0300,
     0x8577, 0x84C0, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0},
    {0x2100, 0x2100, 1, 1, 0x8579, 0x8579, 0x8577, 0x84C0, 0x8576, 0x0300, 0x0302, 0x0300,
     0x8577, 0x84C0, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0}};
// A colour filter of five stages, drawn over the picture in two cutscenes (entrance 1024 with
// setup 4 and 1563 with setup 13, tools/scene-sweep.py, 2026-12-15): red, green and blue each
// times a constant and summed, times the primary colour, mixed with the texture. Its records are
// worked back from that draw's registers. ASSUMPTION: code builds it; neither code.elf nor the
// RomFS holds its first record, and the code that writes it was not found; flips if a template
// with these stages turns up (it then belongs in kTemplates).
constexpr uint16_t kBuiltFilter[5][20] = {
    {0x2100, 0x2100, 1, 1, 0x8579, 0x8579, 0x84C0, 0x8576, 0x8576, 0x8580, 0x8580, 0x0300,
     0x84C0, 0x8577, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0},
    {0x6401, 0x1E01, 1, 1, 0x8579, 0x8579, 0x84C0, 0x8576, 0x8578, 0x8581, 0x8581, 0x0300,
     0x8578, 0x8576, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0},
    {0x6401, 0x1E01, 1, 1, 0x8579, 0x8579, 0x84C0, 0x8576, 0x8578, 0x8582, 0x8582, 0x0300,
     0x8578, 0x8576, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0},
    {0x2100, 0x1E01, 1, 1, 0x8579, 0x8579, 0x8578, 0x8577, 0x8576, 0x0300, 0x0300, 0x0300,
     0x8578, 0x8576, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0},
    {0x8575, 0x1E01, 1, 1, 0x8579, 0x8579, 0x8578, 0x84C0, 0x8576, 0x0300, 0x0300, 0x0302,
     0x8578, 0x8576, 0x8576, 0x0302, 0x0302, 0x0302, 0, 0}};

// The register words of a code material of `count` stages (`recs`, 0x28 bytes each), its
// FRAGOP_ALPHA_TEST `alpha`. The bind writes the stages as the CMB's does; the rest is what the
// game's draws of code materials show. ASSUMPTION: a code material's draw has lighting off, the
// combiner buffer's inputs the previous buffer (TEXENV_UPDATE_BUFFER 0) and the blend off (the
// registers of every draw of the six code materials in the owner's 9 recordings:
// LIGHTING_ENABLE0 0, ENABLE1 1, 0x0E0 0); flips if a draw of a code material meets a program
// the list does not hold (tools/shader-list --capture, tests/rom/checks/shader-list.sh).
bool code_words(const uint8_t* const* recs, uint32_t count, uint32_t alpha, Word* out,
                uint32_t* n, Why* why) {
  uint32_t k = 0;
  auto put = [&](uint32_t reg, uint32_t value) { out[k++] = {uint16_t(reg), value}; };
  put(0x08F, 0);
  put(0x1C6, 1);
  for (uint32_t s = 0; s < 6; ++s) {
    const uint32_t reg = pica::texenv_reg(s);
    if (s < count) {
      uint32_t w[4];
      if (!stage_words(recs[s], w, why)) return false;
      put(reg, w[0]), put(reg + 1, w[1]), put(reg + 2, w[2]), put(reg + 4, w[3]);
    } else {
      put(reg, s ? 0x0FFF0FFFu : 0), put(reg + 1, 0), put(reg + 2, 0), put(reg + 3, 0xFFFFFFFFu);
      put(reg + 4, 0);
    }
  }
  put(0x0E0, 0);
  put(0x100, 0x00E40100);
  put(0x101, 0x01010000), put(0x103, 0);
  put(0x104, alpha);
  put(0x112, 0);
  *n = k;
  return true;
}

bool all_zero(const uint8_t* p, uint32_t n) {
  for (uint32_t i = 0; i < n; ++i)
    if (p[i] != 0) return false;
  return true;
}

}  // namespace

bool List::add_code(const uint8_t* elf, size_t size, char* err, size_t err_size) {
  Elf e;
  if (!elf_open(elf, size, &e, err, err_size)) return false;
  const uint32_t before = n_;
  uint32_t skips[kSkips] = {};
  // One code material: its words, then its programs (a second-class template's with the alpha
  // test off and on); one that does not decode or makes no program is undecoded (every one of
  // them is drawn by the game).
  auto material = [&](const uint8_t* const* recs, uint32_t count, bool second = false,
                      uint32_t va = 0) {
    ++code_.materials;
    bool ok = true;
    for (int v = 0; v < (second ? 2 : 1); ++v) {
      Word words[kMaxWords];
      uint32_t n = 0;
      Why why = {};
      Row row = {"", "code", int32_t(code_.materials), false, words, 0, nullptr};
      row.template_va = va;
#ifdef LIVE_CATALOG
      if (va) {
        row.config = e.at(va + 0x1c, 8);
        row.writes = e.at(0x4e0870, 16);
        row.compares = e.at(0x4e0880, 16);
        row.blends = e.at(0x4e07e0, 4*36);
      }
#endif
      ok = ok && code_words(recs, count, v ? kAlphaGreater : kAlphaOff, words, &n, &why);
      row.n = n;
      origin_ = &row;
      ok = ok && add_variant(words, n, skips);
      origin_ = nullptr;
    }
    if (!ok) ++code_.undecoded;
  };
  for (uint32_t g = 0; g < 3; ++g) {
    const uint8_t* recs[3] = {};
    bool ok = true;
    for (uint32_t s = 0; s < kGroupSize[g]; ++s)
      ok = ok && (recs[s] = e.at(kRecordGroups[g][s], kRecSize)) != nullptr;
    if (ok) material(recs, kGroupSize[g]);
    else ++code_.materials, ++code_.undecoded;
  }
  Named templates[kTemplateTableEntries + kNamedTemplates];
  uint32_t nt = 0, ntable = 0;
  const uint8_t* table = e.at(kTemplateTable, 4 * kTemplateTableEntries);
  if (table == nullptr) {
    ++code_.materials, ++code_.undecoded;
  } else {
    for (uint32_t i = 0; i < kTemplateTableEntries; ++i) {
      bool second = false;
      for (uint32_t s : kSecondClassEntries) second = second || s == i;
      templates[nt++] = {le32(table + 4 * i), second};
    }
  }
  ntable = nt;
  for (const Named& t : kTemplates) templates[nt++] = t;
  for (uint32_t i = 0; i < nt; ++i) {
    // A template is listed once per class (the table names some several times).
    bool again = false;
    for (uint32_t j = 0; j < i; ++j)
      again = again || (templates[j].va == templates[i].va &&
                        templates[j].second == templates[i].second);
    if (again) continue;
    // A table's template outside the file's image (in .bss) is built whole by code at run time:
    // its stages are not known here; one with a count of 0 has none to list. The ones named by
    // address are in the image.
    const uint8_t* t = e.at(templates[i].va, kTemplateSize);
    if (t == nullptr) {
      if (i < ntable) ++code_.filled;
      else ++code_.materials, ++code_.undecoded;
      continue;
    }
    const int32_t count = int32_t(le32(t + 0x24));
    if (count == 0) {
      ++code_.filled;
      continue;
    }
    if (count < 0 || count > 6) {
      ++code_.materials, ++code_.undecoded;
      continue;
    }
    if (all_zero(t + 0x28, kRecSize * uint32_t(count))) {
      ++code_.filled;  // its stages come from kRecordGroups, listed above
      continue;
    }
    const uint8_t* recs[6];
    for (int32_t s = 0; s < count; ++s) recs[s] = t + 0x28 + kRecSize * uint32_t(s);
    material(recs, uint32_t(count), templates[i].second, templates[i].va);
  }
  auto bytes = [](const uint16_t (&r)[20], uint8_t* b) {
    for (uint32_t i = 0; i < 20; ++i) b[2 * i] = uint8_t(r[i]), b[2 * i + 1] = uint8_t(r[i] >> 8);
  };
  for (const auto& r : kBuiltRecord) {
    uint8_t b[kRecSize];
    bytes(r, b);
    const uint8_t* recs[1] = {b};
    material(recs, 1);
  }
  uint8_t filter[5][kRecSize];
  const uint8_t* recs[5];
  for (uint32_t s = 0; s < 5; ++s) bytes(kBuiltFilter[s], filter[s]), recs[s] = filter[s];
  material(recs, 5);
  code_programs_ += n_ - before;
  if (failed_) return say(err, err_size, "no memory for the list"), false;
  return true;
}

}  // namespace shaderlist
