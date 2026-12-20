// The replay's textures (textures.h).
#include "textures.h"

#include "cache_storage.h"

#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#include "profile.h"
#include "texture.h"

namespace textures {

Storage storage = Storage::kAuto;
bool scan_all = false;

namespace {
// glTextureView as this driver's extension names it, or null (textures.h, Storage). Looked up once
// with a context current: a process has one driver.
struct View {
  PFNGLTEXTUREVIEWEXTPROC make;
  bool panfrost;
};
const View& view() {
  static const View v = [] {
    View r = {nullptr, false};
    const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    if (ext != nullptr && strstr(ext, "GL_EXT_texture_view") != nullptr)
      r.make = reinterpret_cast<PFNGLTEXTUREVIEWEXTPROC>(eglGetProcAddress("glTextureViewEXT"));
    else if (ext != nullptr && strstr(ext, "GL_OES_texture_view") != nullptr)
      r.make = reinterpret_cast<PFNGLTEXTUREVIEWEXTPROC>(eglGetProcAddress("glTextureViewOES"));
    r.panfrost = renderer != nullptr && strstr(renderer, "Panfrost") != nullptr;
    return r;
  }();
  return v;
}

}  // namespace

bool through_view() {
  return storage != Storage::kRgba8 && view().make != nullptr &&
         (storage == Storage::kView || view().panfrost);
}

namespace {
// GPUREG_TEXUNITi_PARAM's wraps as GL's (texunit.h): 0 clamp to edge, 2 repeat, 3 mirrored.
GLint wrap(uint8_t w) {
  return w == pica::kWrapRepeat ? GL_REPEAT : w == pica::kWrapMirror ? GL_MIRRORED_REPEAT
                                                                     : GL_CLAMP_TO_EDGE;
}

// A texture of `levels` levels as GL_RGBA8UI storage and the GL_RGBA8 view of it, left bound.
Cache::Viewed make_viewed(uint32_t levels, uint32_t width, uint32_t height) {
  Cache::Viewed v = {};
  glGenTextures(1, &v.made);
  glBindTexture(GL_TEXTURE_2D, v.made);
  glTexStorage2D(GL_TEXTURE_2D, GLsizei(levels), GL_RGBA8UI, GLsizei(width), GLsizei(height));
  glGenTextures(1, &v.view);
  view().make(v.view, GL_TEXTURE_2D, v.made, GL_RGBA8, 0, levels, 0, 1);
  glBindTexture(GL_TEXTURE_2D, v.view);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(levels - 1));
  return v;
}

// Decodes level after level into a new GL texture; false (nothing kept) when texture_decode()
// refuses one, with *bad set, or when GL fails. With `gl_ns` (profile::tex_slow_ns), adds the GL
// calls' time to *gl_ns (the texture's creation, glGenTextures to glTexStorage2D and its
// parameters, also to *storage_ns) and the decode's to *decode_ns. `spare`: the texture to use
// (Cache::take), or null. `plain`: GL_RGBA8 storage in any case (textures.h, bind).
bool upload(const pica::TexUnit& t, const uint8_t* src, const Cache::Viewed* spare, bool plain,
            GLuint* texture, bool* bad,
            uint64_t* decode_ns = nullptr, uint64_t* gl_ns = nullptr,
            uint64_t* storage_ns = nullptr) {
  const auto now = [&]() { return gl_ns != nullptr ? profile::now_ns() : 0; };
  *bad = false;
  // One buffer for every upload, grown as needed: one made anew for each took the kernel's zeroed
  // pages each time. Only the replay's thread uploads.
  static uint8_t* rgba = nullptr;
  static size_t room = 0;
  if (const size_t need = size_t(t.width) * t.height * 4; need > room) {
    free(rgba);
    rgba = static_cast<uint8_t*>(malloc(need));
    room = rgba != nullptr ? need : 0;
    if (!rgba) {
      if (spare) {
        glDeleteTextures(1, &spare->view);
        glDeleteTextures(1, &spare->made);
      }
      return false;
    }
  }
  uint64_t t0 = now();
  const bool viewed = spare != nullptr || (!plain && through_view());
  Cache::Viewed v = {};
  if (viewed) {
    v = spare != nullptr ? *spare : make_viewed(t.levels, t.width, t.height);
    *texture = v.view;
    glBindTexture(GL_TEXTURE_2D, v.made);
  } else {
    glGenTextures(1, texture);
    glBindTexture(GL_TEXTURE_2D, *texture);
    glTexStorage2D(GL_TEXTURE_2D, GLsizei(t.levels), GL_RGBA8, GLsizei(t.width), GLsizei(t.height));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(t.levels - 1));
  }
  const GLenum format = viewed ? GL_RGBA_INTEGER : GL_RGBA;
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  uint64_t t1 = now();
  if (gl_ns != nullptr) *gl_ns += t1 - t0, *storage_ns += t1 - t0;
  size_t at = 0;
  bool ok = true;
  for (uint32_t l = 0; ok && l < t.levels; ++l) {
    const uint32_t w = t.width >> l, h = t.height >> l;
    const size_t bytes = pica::texture_bytes(t.format, w, h);
    // Row 0 of the decoded image is the first row in memory; GL's first row is t = 0, which is
    // the last row in memory (A151), so the rows are asked for last first.
    if (pica::texture_decode(t.format, w, h, src + at, t.bytes - at, rgba, true) !=
        pica::TexResult::kOk) {
      *bad = true;
      ok = false;
      break;
    }
    t0 = now();
    if (decode_ns != nullptr) *decode_ns += t0 - t1;
    glTexSubImage2D(GL_TEXTURE_2D, GLint(l), 0, 0, GLsizei(w), GLsizei(h), format,
                    GL_UNSIGNED_BYTE, rgba);
    t1 = now();
    if (gl_ns != nullptr) *gl_ns += t1 - t0;
    at += bytes;
  }
  t0 = now();
  if (viewed) {  // the view holds the storage: the name it was made with can go
    glBindTexture(GL_TEXTURE_2D, v.view);
    glDeleteTextures(1, &v.made);
  }
  if (ok) ok = glGetError() == GL_NO_ERROR;
  if (!ok) glDeleteTextures(1, texture);
  if (gl_ns != nullptr) *gl_ns += now() - t0;
  return ok;
}

double ms(const timeval& a, const timeval& b) {
  return double(b.tv_sec - a.tv_sec) * 1e3 + double(b.tv_usec - a.tv_usec) / 1e3;
}

}  // namespace

Cache::~Cache() {
  for (uint32_t i = 0; i < n_; ++i) glDeleteTextures(1, &entries_[i].texture);
  for (uint32_t i = 0; i < sizes_n_; ++i)
    for (uint32_t k = 0; k < sizes_[i].n; ++k) {
      glDeleteTextures(1, &sizes_[i].spare[k].view);
      glDeleteTextures(1, &sizes_[i].spare[k].made);
    }
  if (samplers_[0] != 0) glDeleteSamplers(3, samplers_);
  free(entries_);
  free(pages_);
}

Cache::Size* Cache::size_of(uint32_t width, uint32_t height, uint32_t levels) {
  for (uint32_t i = 0; i < sizes_n_; ++i)
    if (Size& z = sizes_[i]; z.width == width && z.height == height && z.levels == levels) return &z;
  if (sizes_n_ == kSizes || width * height > kSpareMax) return nullptr;
  Size& z = sizes_[sizes_n_++];
  z = {};
  z.width = width, z.height = height, z.levels = levels;
  for (uint32_t l = 0; l < levels; ++l) z.bytes += (width >> l) * (height >> l) * 4;
  return &z;
}

bool Cache::take(const pica::TexUnit& t, Viewed* v) {
  if (!through_view()) return false;
  Size* z = size_of(t.width, t.height, t.levels);
  if (z == nullptr) return false;
  constexpr uint32_t kMost = sizeof z->spare / sizeof z->spare[0];
  if (++z->frame > z->want && z->want < kMost) ++z->want;
  if (z->n == 0) return false;
  *v = z->spare[--z->n];
  --spares_, spare_bytes_ -= z->bytes, ++spares_used_;
  return true;
}

void Cache::new_frame() {
  for (uint32_t i = 0; i < sizes_n_; ++i) sizes_[i].frame = 0;
}

void Cache::idle(uint64_t budget_ns) {
  static const uint8_t* zeros = nullptr;
  const uint64_t until = profile::now_ns() + budget_ns;
  for (uint32_t i = 0; i < sizes_n_; ++i) {
    Size& z = sizes_[i];
    while (z.n < z.want && spare_bytes_ + z.bytes <= kSpareBytes) {
      if (zeros == nullptr) zeros = static_cast<const uint8_t*>(calloc(kSpareMax, 4));
      if (zeros == nullptr) return;
      const Viewed v = make_viewed(z.levels, z.width, z.height);
      // Written once, so that the kernel has given the pages before the texture is needed.
      glBindTexture(GL_TEXTURE_2D, v.made);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      for (uint32_t l = 0; l < z.levels; ++l)
        glTexSubImage2D(GL_TEXTURE_2D, GLint(l), 0, 0, GLsizei(z.width >> l), GLsizei(z.height >> l),
                        GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, zeros);
      if (glGetError() != GL_NO_ERROR) {  // no memory for it: the size goes without more
        glDeleteTextures(1, &v.view);
        glDeleteTextures(1, &v.made);
        z.want = z.n;
        return;
      }
      z.spare[z.n++] = v;
      ++spares_, spare_bytes_ += z.bytes;
      if (profile::now_ns() >= until) return;
    }
  }
}

Cache::Entry* Cache::find(const pica::TexUnit& t) const {
  for (uint32_t i = 0; i < n_; ++i) {
    Entry& e = entries_[i];
    if (e.addr == t.addr && e.format == t.format && e.width == t.width && e.height == t.height &&
        e.levels == t.levels)
      return &e;
  }
  return nullptr;
}

uint32_t Cache::bind(uint32_t n, const pica::TexUnit& t, const uint8_t* src, calls::Log& gl,
                     const targets::Patch* patch) {
  Entry* entry = find(t);
  const bool patched = patch != nullptr && patch->fbo != 0;
  if (patched && entry != nullptr && entry->viewed) {  // made anew with plain storage (textures.h)
    drop(uint32_t(entry - entries_));
    entry = nullptr;
  }
  GLuint texture = entry != nullptr ? entry->texture : 0;
  if (texture == 0) {
    // A deferred draw can still name any earlier texture. Reserve before taking a spare.
    if (!cache_storage::reserve_one(entries_, n_, cap_, 16)) return cache_storage::kNoRoom;
    bool bad;
    profile::Scope scope(profile::kTexUpload);  // a miss's decode and upload
    // upload() binds the new texture on the active unit; that is unit n, which gets it
    // below anyway. On unit 0 it replaced the texture a draw had just bound there for unit 0.
    // Spike S44 (profile.h, TexMiss): a slow miss's parts, its thread's rusage and the memory
    // counters around it; nothing while tex_slow_ns is 0.
    const bool watch = profile::tex_slow_ns != 0;
    profile::TexMiss m;
    rusage r0;
    uint64_t start = 0;
    if (watch) {
      memset(&m, 0, sizeof m);
      if (profile::tex_mem_each) profile::memstat_read(&m.before);
      getrusage(RUSAGE_THREAD, &r0);
      start = profile::now_ns();
    }
    glActiveTexture(GL_TEXTURE0 + n);
    Viewed spare;
    const Viewed* const from = !patched && take(t, &spare) ? &spare : nullptr;
    const bool uploaded =
        watch ? upload(t, src, from, patched, &texture, &bad, &m.decode_ns, &m.gl_ns, &m.storage_ns)
              : upload(t, src, from, patched, &texture, &bad);
    glActiveTexture(GL_TEXTURE0);
    if (watch) {
      m.total_ns = profile::now_ns() - start;
      profile::TexFrame& f = profile::tex_frame;
      f.spares += from != nullptr;
      ++f.n, ++f.by_n[t.format & 15], f.by_texels[t.format & 15] += t.width * t.height;
      f.total_ns += m.total_ns, f.decode_ns += m.decode_ns;
      f.gl_ns += m.gl_ns, f.storage_ns += m.storage_ns;
    }
    if (watch && m.total_ns >= profile::tex_slow_ns) {
      rusage r;
      getrusage(RUSAGE_THREAD, &r);
      m.addr = t.addr, m.format = t.format, m.width = t.width, m.height = t.height;
      m.levels = t.levels, m.bytes = t.bytes;
      m.minflt = r.ru_minflt - r0.ru_minflt, m.majflt = r.ru_majflt - r0.ru_majflt;
      m.nvcsw = r.ru_nvcsw - r0.ru_nvcsw, m.nivcsw = r.ru_nivcsw - r0.ru_nivcsw;
      m.user_ms = ms(r0.ru_utime, r.ru_utime), m.sys_ms = ms(r0.ru_stime, r.ru_stime);
      m.mem_each = profile::tex_mem_each;
      if (!m.mem_each) m.before = profile::tex_mem_marked();
      profile::memstat_read(&m.after);
      if (profile::tex_slow_n < profile::kTexSlowMax) profile::tex_slow[profile::tex_slow_n++] = m;
      else ++profile::tex_slow_lost;
    }
    if (!uploaded) return bad ? pica::texunit_reg(n, 4) : 0x111;
    ++decodes_;
    entries_[n_++] = {t.addr, t.bytes, t.format, t.width, t.height, t.levels, texture, 0,
                       !patched && through_view()};
    entry = &entries_[n_ - 1];
    count_pages(*entry, 1);
  }
  if (patched && entry->patch != patch->made) {
    // The pixels go from one GL texture into the other, none through memory. Unit n gets this
    // texture below anyway.
    profile::Scope scope(profile::kTexUpload);
    GLint read = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, patch->fbo);
    glActiveTexture(GL_TEXTURE0 + n);
    glBindTexture(GL_TEXTURE_2D, texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, GLint(patch->x), GLint(patch->y), 0, 0,
                        GLsizei(patch->w), GLsizei(patch->h));
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(read));
    if (glGetError() != GL_NO_ERROR) return 0x111;
    entry->patch = patch->made;
  }
  if (samplers_[0] == 0) glGenSamplers(3, samplers_);
  const GLuint s = samplers_[n];
  // The PICA's filters as GL's: the minification filter with the mipmap filter, which only acts
  // between the levels the texture has (A150).
  const GLint min = t.min_linear
                        ? (t.mip_linear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
                        : (t.mip_linear ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST);
  // The sampler's parameters are sent only when they differ from those it was sent
  // last; the samplers are this cache's own objects, set nowhere else. On the RG DS these six
  // calls per unit and draw were a tenth of a draw's texture-unit time.
  const Sampler want = {min, t.mag_linear ? GL_LINEAR : GL_NEAREST, GLint(wrap(t.wrap_s)),
                        GLint(wrap(t.wrap_t)), float(t.min_level), float(t.levels - 1), true};
  Sampler& had = sampled_[n];
  if (!had.set || had.min != want.min) gl.sampler_parameteri(s, GL_TEXTURE_MIN_FILTER, want.min);
  if (!had.set || had.mag != want.mag) gl.sampler_parameteri(s, GL_TEXTURE_MAG_FILTER, want.mag);
  if (!had.set || had.wrap_s != want.wrap_s) gl.sampler_parameteri(s, GL_TEXTURE_WRAP_S, want.wrap_s);
  if (!had.set || had.wrap_t != want.wrap_t) gl.sampler_parameteri(s, GL_TEXTURE_WRAP_T, want.wrap_t);
  if (!had.set || had.min_lod != want.min_lod)
    gl.sampler_parameterf(s, GL_TEXTURE_MIN_LOD, want.min_lod);
  if (!had.set || had.max_lod != want.max_lod)
    gl.sampler_parameterf(s, GL_TEXTURE_MAX_LOD, want.max_lod);
  if (!had.set || had.min != want.min || had.mag != want.mag || had.wrap_s != want.wrap_s ||
      had.wrap_t != want.wrap_t || had.min_lod != want.min_lod || had.max_lod != want.max_lod)
    ++sampler_calls_;
  had = want;
  bound_[n] = texture;
  gl.active_texture(GL_TEXTURE0 + n);
  gl.bind_texture(GL_TEXTURE_2D, texture);
  gl.bind_sampler(n, s);
  gl.active_texture(GL_TEXTURE0);
  return glGetError() == GL_NO_ERROR ? pica::kNumRegs : 0x111;
}

void Cache::count_pages(const Entry& e, int by) {
  // Only start counting with an empty table. Otherwise a retry would miss older textures.
  if (!pages_ && by > 0 && n_ == 1)
    pages_ = static_cast<uint16_t*>(calloc(kPages, sizeof *pages_));
  if (!pages_) return;
  const uint64_t last = uint64_t(e.addr) + (e.bytes != 0 ? e.bytes - 1 : 0);
  for (uint64_t p = e.addr >> kPageBits; p <= last >> kPageBits; ++p)
    pages_[p % kPages] = uint16_t(pages_[p % kPages] + by);
}

// True only when made_from() would find nothing; a write of many pages is left to the scan.
bool Cache::no_texture_in(uint32_t addr, uint32_t size) const {
  if (n_ == 0 || size == 0) return n_ == 0;
  const uint64_t first = addr >> kPageBits, last = (uint64_t(addr) + size - 1) >> kPageBits;
  if (!pages_ || last - first >= 64) return false;
  for (uint64_t p = first; p <= last; ++p)
    if (pages_[p % kPages] != 0) return false;
  return true;
}

bool Cache::made_from(uint32_t addr, uint32_t size) const {
  if (!scan_all && no_texture_in(addr, size)) return false;
  const uint64_t end = uint64_t(addr) + size;
  for (uint32_t i = 0; i < n_; ++i)
    if (addr < uint64_t(entries_[i].addr) + entries_[i].bytes && entries_[i].addr < end) return true;
  return false;
}

void Cache::drop(uint32_t i) {
  glDeleteTextures(1, &entries_[i].texture);
  count_pages(entries_[i], -1);
  entries_[i] = entries_[--n_];
}

void Cache::written(uint32_t addr, uint32_t size) {
  if (!scan_all && no_texture_in(addr, size)) return;
  const uint64_t end = uint64_t(addr) + size;
  for (uint32_t i = 0; i < n_;) {
    const Entry& e = entries_[i];
    if (addr < uint64_t(e.addr) + e.bytes && e.addr < end) {
      drop(i);
    } else {
      ++i;
    }
  }
}

void set_uniforms(uint32_t program, uint32_t units, const float bias[3]) {
  char name[24];
  for (uint32_t n = 0; n < 3; ++n) {
    if (!(units >> n & 1)) continue;
    snprintf(name, sizeof name, "pica_sampler%u", n);
    glUniform1i(glGetUniformLocation(program, name), GLint(n));
  }
  glUniform1fv(glGetUniformLocation(program, "pica_bias"), 3, bias);
}

}  // namespace textures
