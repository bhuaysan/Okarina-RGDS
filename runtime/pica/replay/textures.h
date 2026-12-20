// The replay's textures (card 074-b; S12 card 9): the texture units'
// images decoded (pica::texture_decode) into GL textures, every mipmap level, kept in a cache
// keyed by address, format, size and levels, and bound with a sampler per unit for a draw.
//
// A cached texture is what memory held when it was decoded. Every writer of the replay's memory
// therefore tells the cache (written()): the MEMORY records and DisplayTransfer destinations
// (replay.cpp, through Pipeline::written) and the render targets' write-back to VRAM
// (targets::Watcher). A texture whose bytes a writer touched is dropped and decoded again at its
// next use (ledger A153). A TextureCopy whose output stays in GL (Targets::texture_copy) writes no
// memory: the textures made from its destination stay, and bind() copies its pixels over them.
#pragma once

#include <stdint.h>

#include "calls.h"
#include "targets.h"
#include "texunit.h"

namespace textures {

// How a new texture's memory is made. Panfrost keeps a GL_RGBA8 texture in AFBC, Arm's framebuffer
// compression, and takes every glTexSubImage2D level through a staging buffer and a GPU blit. With
// the storage made as GL_RGBA8UI, a format it does not compress, and drawn through a GL_RGBA8 view
// of it (GL_EXT_texture_view or GL_OES_texture_view; same bits, GL_VIEW_CLASS_32_BITS), it writes
// the texels straight into the texture. On the RG DS Plus (Mesa 25.0.7, 2026-12-16) a bench of 41
// textures with 172 levels, 3.09 MB, took 39.7 ms the first way and 11.0 ms the second, every
// level read back equal.
// Only the textures leave AFBC; the render targets (targets.cpp) keep it.
enum class Storage {
  kAuto,  // the view on Panfrost with one of the two extensions, else GL_RGBA8 (the default)
  kRgba8,  // GL_RGBA8 always: the path before, for A/B (pipeline.h kLeverTexRgba8)
  kView    // the view wherever an extension gives it: the host's tests
};
extern Storage storage;  // read at each upload; set before the first
// Set: every write to memory is compared with every texture held, the path before 2026-12-18, kept for
// A/B (pipeline.h kLeverWords). Clear (the default): only a write to a page a texture was made from.
extern bool scan_all;
// Whether an upload goes through a view now. Needs a current GLES context.
bool through_view();

class Cache final : public targets::Watcher {
 public:
  Cache() = default;
  Cache(const Cache&) = delete;
  Cache& operator=(const Cache&) = delete;
  ~Cache();

  // Binds unit n's texture to GL texture unit n with a sampler of `t`'s filters, wraps and
  // levels. `src` holds its t.bytes bytes (every level). From the cache, or decoded and uploaded
  // so that GL's t = 0 is the last row in memory (A151). Returns pica::kNumRegs, the unit's
  // ADDR1 when texture_decode() refuses the data (an ETC1 block it leaves undefined), or 0x111
  // when GL fails. An essential cache allocation failure returns cache_storage::kNoRoom.
  // Needs a current GLES context.
  // The sampler's parameters and the binds go through `gl` (calls.h: listed under the pipeline's
  // kLeverDirect); a miss's decode and upload into a new texture object are made at once. So is the
  // copy of `patch`'s pixels (Targets::sync_texture; nullptr none) over the texture, when it does
  // not hold them yet. No listed draw samples the texture then: the TextureCopy that made the
  // patch had the list made first (Targets::before_gl), and this is the first use after it.
  // Such a texture has plain GL_RGBA8 storage, never a view (Storage): Mesa's glCopyTexSubImage2D
  // into the GL_RGBA8 view of GL_RGBA8UI storage writes wrong values, 255 for 87 on radeonsi (Mesa
  // on the host, tests/pica/run.sh textured-copy) and a flat bright picture on Panfrost (the RG DS
  // Plus, the ending at frame 91000), both 2026-12-19. One held as a view is made anew.
  uint32_t bind(uint32_t n, const pica::TexUnit& t, const uint8_t* src,
                calls::Log& gl = calls::direct(), const targets::Patch* patch = nullptr);

  // Spares: GL textures with their storage made and written once, for the next textures of their
  // size, so that a burst of new ones pays neither glTexStorage2D nor the kernel's fresh pages.
  // Only with through_view(); elsewhere none is made. On the RG DS Plus (2026-12-16) a bench's
  // burst of 41 textures took 12.0 ms with storage made at use (1687 page faults) and 3.5 ms
  // with spares.
  // How many: for each size, the most one frame has needed so far (want), kSpareBytes in all. The
  // game's bursts are a scene's textures seen anew, in much the same sizes each time.
  // new_frame(): a frame record begins. idle(): between frames, with time to spare: makes missing
  // spares until `budget_ns` has passed, one at least. Binds GL_TEXTURE_2D of the active unit.
  void new_frame();
  void idle(uint64_t budget_ns);
  uint32_t spares() const { return spares_; }        // held now
  uint32_t spares_used() const { return spares_used_; }  // so far
  static constexpr uint32_t kSpareBytes = 8u << 20;  // of all spares held, every level
  static constexpr uint32_t kSpareMax = 256 * 256;   // texels of the largest size kept: about 1 ms

  // Physical [addr, addr + size) was written: the textures made from any of those bytes go.
  void written(uint32_t addr, uint32_t size) override;
  // True when a texture held was made from a byte of physical [addr, addr + size): written()
  // would delete it.
  bool made_from(uint32_t addr, uint32_t size) const;

  uint32_t size() const { return n_; }           // textures held
  uint32_t decodes() const { return decodes_; }  // textures decoded so far
  // The GL texture bind() bound last on unit n (0 none yet), and how many sampler parameters it
  // has sent so far (profile.h, DrawChanges).
  uint32_t bound(uint32_t n) const { return bound_[n]; }
  uint32_t sampler_calls() const { return sampler_calls_; }

  // A texture's two names: `made` holds GL_RGBA8UI storage, `view` is drawn with.
  struct Viewed {
    uint32_t made, view;
  };

 private:
  // A size seen: its misses in this frame, the most in one frame, and its spares.
  struct Size {
    uint32_t width, height, levels, bytes;
    uint32_t frame, want, n;
    Viewed spare[32];
  };
  Size* size_of(uint32_t width, uint32_t height, uint32_t levels);
  bool take(const pica::TexUnit& t, Viewed* v);
  static constexpr uint32_t kSizes = 48;  // more sizes than that go without spares
  Size sizes_[kSizes] = {};
  uint32_t sizes_n_ = 0, spares_ = 0, spares_used_ = 0, spare_bytes_ = 0;

  struct Entry {
    uint32_t addr, bytes, format, width, height, levels, texture;
    uint64_t patch;  // Patch::made of the pixels copied over it last, 0 none
    bool viewed;     // made through a view (Storage)
  };
  Entry* find(const pica::TexUnit& t) const;
  Entry* entries_ = nullptr;
  // How many textures held were made from each page of 4 KiB of physical memory, by the page
  // number's low 16 bits (VRAM and FCRAM do not meet there; two pages that did would only be
  // scanned for nothing). The game's uniforms and vertices, some 480 writes a picture in the Ganondorf
  // fight, go to pages no texture came from.
  static constexpr uint32_t kPageBits = 12, kPages = 1u << 16;
  uint16_t* pages_ = nullptr;
  void count_pages(const Entry& e, int by);
  void drop(uint32_t i);
  bool no_texture_in(uint32_t addr, uint32_t size) const;
  uint32_t n_ = 0, cap_ = 0, decodes_ = 0;
  uint32_t samplers_[3] = {}, bound_[3] = {}, sampler_calls_ = 0;
  // What each sampler was last sent (bind()); `set` false before the first.
  struct Sampler {
    int32_t min, mag, wrap_s, wrap_t;
    float min_lod, max_lod;
    bool set;
  };
  Sampler sampled_[3] = {};
};

// Sets the texture uniforms on `program` (current): pica_sampler<n> to texture unit n for each
// unit in `units`, pica_bias to `bias`.
void set_uniforms(uint32_t program, uint32_t units, const float bias[3]);

}  // namespace textures
