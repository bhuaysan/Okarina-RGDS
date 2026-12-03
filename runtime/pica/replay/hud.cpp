// The top screen's 2D draws under the panel lever (hud.h, docs/spikes/S24-hud-aspect.md).
#include "hud.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace hud {

Stats stats = {};

namespace {

// The bytes of one component of each attribute type ("0 = Byte, 1 = Unsigned byte, 2 = Short,
// 3 = Float", 3dbrew GPUREG_ATTRIBBUFFERS_FORMAT_LOW), read as the GL path feeds them: integers
// converted to float, not normalized (pipeline.cpp kTypes, ledger A127).
constexpr uint32_t kTypeBytes[4] = {1, 1, 2, 4};
// The components an attribute of fewer than four leaves out, as GL fills them (0, 0, 0, 1).
constexpr float kDefault[4] = {0.0f, 0.0f, 0.0f, 1.0f};
// The full box: from at most -kFull to at least kFull (S24: the fades and the title logo's quad
// reach the edges; an element near an edge does not).
constexpr float kFull = 0.95f;
// A box that ends this close past the middle still counts as one half: S24's measured rule.
constexpr float kMiddle = 1e-3f;
// A fit's prediction may differ from the run by this, relative to 1 + |x| + |w| (S24: at most
// 1.9e-6 clip units over 21060 draws).
constexpr float kTolerance = 1e-3f;

uint64_t now_ns() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000000u + uint64_t(t.tv_nsec);
}

uint32_t index_at(const Vertices& m, uint32_t i) {
  uint16_t x;
  memcpy(&x, m.indices + 2 * i, 2);  // the game's memory: no alignment assumed
  return x;
}

// Attribute `a` of vertex `x` into out[0-3] (the components past its size as GL fills them);
// false when its bytes are not all within its buffer's.
bool fetch(const pica::Draw& d, const Vertices& m, const pica::Attribute& a, uint32_t x,
           float out[4]) {
  const uint8_t* base = m.array[a.buffer];
  if (base == nullptr || x < m.lo || a.type > 3 || a.size > 4) return false;
  const uint64_t at = uint64_t(x - m.lo) * d.buffer[a.buffer].stride + a.offset;
  if (at + uint64_t(a.size) * kTypeBytes[a.type] > m.bytes[a.buffer]) return false;
  const uint8_t* q = base + at;
  for (uint32_t k = 0; k < 4; ++k) {
    if (k >= a.size) {
      out[k] = kDefault[k];
      continue;
    }
    switch (a.type) {
      case 0: out[k] = float(int8_t(q[k])); break;
      case 1: out[k] = float(q[k]); break;
      case 2: {
        int16_t h;
        memcpy(&h, q + 2 * k, 2);
        out[k] = float(h);
        break;
      }
      default: memcpy(&out[k], q + 4 * k, 4); break;
    }
  }
  return true;
}

// The inputs with every array component 0 (those past an attribute's size as GL fills them),
// the fixed attributes at their values, every register no attribute feeds 0 (the pipeline stops
// a draw whose program reads one, 0x2BB).
void base_input(const pica::Draw& d, float in[16][4]) {
  memset(in, 0, 16 * 4 * sizeof(float));
  for (uint32_t c = 0; c < d.attributes; ++c) {
    const pica::Attribute& a = d.attr[c];
    if (a.fixed) {
      memcpy(in[a.reg & 15], a.value, 16);
      continue;
    }
    for (uint32_t k = 0; k < 4; ++k) in[a.reg & 15][k] = k < a.size ? 0.0f : kDefault[k];
  }
}

// Vertex `x`'s inputs; false when an attribute is outside its bytes.
bool vertex_input(const pica::Draw& d, const Vertices& m, uint32_t x, float in[16][4]) {
  base_input(d, in);
  for (uint32_t c = 0; c < d.attributes; ++c) {
    const pica::Attribute& a = d.attr[c];
    if (!a.fixed && !fetch(d, m, a, x, in[a.reg & 15])) return false;
  }
  return true;
}

bool usable(float x, float w) { return isfinite(x) && isfinite(w) && w > 0.0f; }

void widen(float x, float w, float* x0, float* x1) {
  const float p = x / w;
  if (p < *x0) *x0 = p;
  if (p > *x1) *x1 = p;
}

uint64_t hash_of(const void* p, size_t bytes) {
  const uint8_t* b = static_cast<const uint8_t*>(p);
  uint64_t h = 0xCBF29CE484222325u;
  for (size_t i = 0; i + 4 <= bytes; i += 4) {
    uint32_t w;
    memcpy(&w, b + i, 4);
    h = (h ^ w) * 0x100000001B3u;
  }
  return h;
}

}  // namespace

void squash_of(Class c, float squash[2]) {
  squash[0] = c == Class::kLow || c == Class::kHigh || c == Class::kCentre ? -0.2f : 0.0f;
  squash[1] = c == Class::kLow ? -0.2f : c == Class::kHigh ? 0.2f : 0.0f;
}

bool top_2d(uint32_t width, uint32_t height, const pica::VshConfig& v) {
  return height == 400 && (width == 240 || width == 480) && v.c[3][0] == 0.0f &&
         v.c[3][1] == 0.0f && v.c[3][2] == 0.0f && v.c[3][3] == 1.0f;
}

Class of_box(float x0, float x1) {
  const float lo = x0 > -1.0f ? x0 : -1.0f, hi = x1 < 1.0f ? x1 : 1.0f;
  if (lo <= -kFull && hi >= kFull) return Class::kFull;
  if (hi <= kMiddle) return Class::kLow;
  if (lo >= -kMiddle) return Class::kHigh;
  return Class::kCentre;
}

Classifier::~Classifier() {
  free(fits_);
  free(seen_);
}

bool Classifier::run(const pica::Gpu& gpu, const pica::VshConfig& v, const float in[16][4],
                     float* x, float* w) {
  float out[16][4];
  ++stats.runs;
  if (pica::vsh_run(gpu, v, in, out) != pica::kNumRegs) return false;
  *x = out[key_.pos_x / 4][key_.pos_x % 4];
  *w = out[key_.pos_w / 4][key_.pos_w % 4];
  return true;
}

bool Classifier::box_exact(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                           const Vertices& m, float* x0, float* x1) {
  if (seen_ == nullptr) {
    seen_ = static_cast<uint8_t*>(calloc(65536, 1));
    if (seen_ == nullptr) abort();
  }
  memset(seen_ + m.lo, 0, m.hi - m.lo + 1);
  for (uint32_t i = 0; i < m.count; ++i) {
    const uint32_t x = index_at(m, i);
    if (seen_[x]) continue;
    seen_[x] = 1;
    float in[16][4], px, pw;
    if (!vertex_input(d, m, x, in) || !run(gpu, v, in, &px, &pw) || !usable(px, pw)) return false;
    widen(px, pw, x0, x1);
  }
  return true;
}

bool Classifier::check_fit(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                           const Vertices& m, const Fit& f, uint32_t i) {
  float in[16][4], x, w;
  if (!vertex_input(d, m, index_at(m, i), in) || !run(gpu, v, in, &x, &w)) return false;
  float p[2] = {f.base[0], f.base[1]};
  for (uint32_t t = 0; t < f.n; ++t) {
    const float u = in[d.attr[f.attr[t]].reg & 15][f.k[t]];
    p[0] += f.g[t][0] * u, p[1] += f.g[t][1] * u;
  }
  const float tol = kTolerance * (1.0f + fabsf(x) + fabsf(w));
  return fabsf(p[0] - x) <= tol && fabsf(p[1] - w) <= tol;  // false for a NaN too
}

bool Classifier::make_fit(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                          const Vertices& m, const uint8_t* mask, Fit* f) {
  float in[16][4];
  base_input(d, in);
  if (!run(gpu, v, in, &f->base[0], &f->base[1])) return false;
  f->n = 0;
  for (uint32_t c = 0; c < d.attributes; ++c) {
    const pica::Attribute& a = d.attr[c];
    if (a.fixed) continue;
    for (uint32_t k = 0; k < a.size && k < 4; ++k) {
      if (mask != nullptr && !(mask[c] >> k & 1)) continue;
      float probe[16][4], x, w;
      memcpy(probe, in, sizeof probe);
      probe[a.reg & 15][k] = 1.0f;
      if (!run(gpu, v, probe, &x, &w)) return false;
      const float gx = x - f->base[0], gw = w - f->base[1];
      if (gx == 0.0f && gw == 0.0f) continue;  // does not move the position
      f->attr[f->n] = uint8_t(c), f->k[f->n] = uint8_t(k);
      f->g[f->n][0] = gx, f->g[f->n][1] = gw;
      ++f->n;
    }
  }
  return check_fit(gpu, v, d, m, *f, 0) && check_fit(gpu, v, d, m, *f, m.count / 2) &&
         check_fit(gpu, v, d, m, *f, m.count - 1);
}

bool Classifier::box_fit(const pica::Draw& d, const Vertices& m, const Fit& f, float* x0,
                         float* x1) {
  for (uint32_t i = 0; i < m.count; ++i) {
    const uint32_t x = index_at(m, i);
    float p[2] = {f.base[0], f.base[1]}, value[4] = {};
    uint32_t fetched = 12;
    for (uint32_t t = 0; t < f.n; ++t) {
      if (f.attr[t] != fetched) {
        fetched = f.attr[t];
        if (!fetch(d, m, d.attr[fetched], x, value)) return false;
      }
      const float u = value[f.k[t]];
      p[0] += f.g[t][0] * u, p[1] += f.g[t][1] * u;
    }
    if (!usable(p[0], p[1])) return false;
    widen(p[0], p[1], x0, x1);
  }
  return true;
}

Class Classifier::classify(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                           const Vertices& m, float* x0, float* x1) {
  const uint64_t t0 = now_ns();
  ++stats.draws;
  memset(&key_, 0, sizeof key_);
  key_.program = gpu.vsh_program_hash();
  key_.entry = v.entry, key_.bools = v.bools;
  const uint8_t px = v.position[0], pw = v.position[3];
  key_.pos_x = uint8_t((v.out_reg[(px / 4) % pica::kShaderOutputs] & 15) * 4 + px % 4);
  key_.pos_w = uint8_t((v.out_reg[(pw / 4) % pica::kShaderOutputs] & 15) * 4 + pw % 4);
  key_.attributes = uint8_t(d.attributes);
  for (uint32_t c = 0; c < d.attributes; ++c) {  // at most 12 (pica::draw_config)
    const pica::Attribute& a = d.attr[c];
    key_.layout[c][0] = a.fixed, key_.layout[c][1] = a.reg, key_.layout[c][2] = a.type;
    key_.layout[c][3] = a.size;
    if (a.fixed) memcpy(key_.fixed[c], a.value, 16);
  }
  memcpy(key_.c, v.c, sizeof key_.c);
  float b0 = INFINITY, b1 = -INFINITY;
  bool ok = false;
  const bool fit = path_ == Path::kFit || (path_ == Path::kAuto && m.hi - m.lo + 1 > kSmall);
  if (d.count != 0 && fit) {
    if (fits_ == nullptr) {
      fits_ = static_cast<Fit*>(calloc(kFits, sizeof(Fit)));
      if (fits_ == nullptr) abort();
    }
    const uint64_t h = hash_of(&key_, sizeof key_);
    Fit* kept = nullptr;
    for (uint32_t i = 0; i < kFits && i < fits_n_; ++i)
      if (fits_[i].hash == h && memcmp(&fits_[i].key, &key_, sizeof key_) == 0) kept = &fits_[i];
    if (kept != nullptr) {
      ok = check_fit(gpu, v, d, m, *kept, 0) && box_fit(d, m, *kept, &b0, &b1);
      if (!ok) {
        ++stats.fit_failed;
        kept->hash = 0, kept->key.program = ~key_.program;  // never matches again
      }
    } else {
      Layout* layout = nullptr;
      for (uint32_t i = 0; i < kLayouts && i < layouts_n_; ++i)
        if (memcmp(layouts_[i].key, &key_, kLayoutBytes) == 0) layout = &layouts_[i];
      Fit* f = &fits_[fits_n_ % kFits];
      bool made = layout != nullptr && make_fit(gpu, v, d, m, layout->mask, f);
      if (!made) made = make_fit(gpu, v, d, m, nullptr, f);
      if (made) {
        ++stats.fits_made;
        f->hash = h;
        memcpy(&f->key, &key_, sizeof key_);
        ++fits_n_;
        if (layout == nullptr) {
          layout = &layouts_[layouts_n_ % kLayouts];
          ++layouts_n_;
          memset(layout, 0, sizeof *layout);
          memcpy(layout->key, &key_, kLayoutBytes);
        }
        for (uint32_t t = 0; t < f->n; ++t) layout->mask[f->attr[t]] |= uint8_t(1u << f->k[t]);
        ok = box_fit(d, m, *f, &b0, &b1);
      } else {
        ++stats.fit_failed;
        f->hash = 0, f->key.program = ~key_.program;
      }
    }
    if (ok) ++stats.fitted;
    else b0 = INFINITY, b1 = -INFINITY;
  }
  if (!ok && d.count != 0) {
    ok = box_exact(gpu, v, d, m, &b0, &b1);
    if (ok) ++stats.exact;
  }
  Class c = Class::kNone;
  if (ok) {
    c = of_box(b0, b1);
    if (x0 != nullptr) *x0 = b0;
    if (x1 != nullptr) *x1 = b1;
  } else {
    ++stats.none;
  }
  stats.ns += now_ns() - t0;
  return c;
}

}  // namespace hud
