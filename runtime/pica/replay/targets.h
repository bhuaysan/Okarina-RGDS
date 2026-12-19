// The PICA200's colour and depth buffers as GL objects (cards 067-a, 068-a; ROADMAP D13, D15): an
// RGBA8 texture and a DEPTH24_STENCIL8 texture on one framebuffer object, the size of
// FRAMEBUFFER_DIM. They are the GPU's framebuffer cache: loaded from the replay's image of VRAM
// when a draw binds buffers they do not hold. A flush marks what draws changed as owed to VRAM;
// VRAM gets those bytes, in the PICA's tiled layout, only when something else reads or writes
// VRAM there, when the draws move to buffers that share bytes with them, or at the end of a
// replay (the lazy write-back, ledger A126). So VRAM stays the one memory truth for every reader
// the replay has: each calls sync() first.
//
// Round 086 (ROADMAP queue item 71): the flush copies nothing (until then it copied the changed
// buffers into a second pair of textures inside GL, the replay's largest stage on the RG DS,
// review 180). The write-back reads the buffers themselves, which hold the flushed bytes only
// while no draw follows the flush. So a reader of memory, an INVALIDATE or the end of a replay
// that meets a buffer flushed and then drawn into, where the flushed bytes and the buffer differ,
// stops by name (stop_case(), ROADMAP D16) instead of seeing the flushed bytes; a writer there
// stops as before. The game's title never does (review 185).
//
// Round 081 (ROADMAP queue item 66): up to kSets pairs of buffers are held at once, so that draws
// that move between buffers sharing no byte (the game's two screens) neither write the old ones
// back nor load the new ones from VRAM; and a DisplayTransfer from a held colour buffer runs in
// GL (transfer()), its output a GL texture that the screens are presented from (screen_texture())
// and that reaches memory, like the buffers, only when something reads or writes it there or at
// the end. Each reader and writer still calls sync() first, so it sees what it saw before.
//
// 2026-12-19: a TextureCopy of a whole held colour buffer into a tiled image of its own width or
// wider runs in GL too (texture_copy()), and a texture that holds that image gets its pixels from GL
// (sync_texture()): the ending's last picture turns sepia this way, one copy and one draw a step.
#pragma once

#include <stdint.h>

#include "pica.h"
#include "texunit.h"
#include "transfer.h"

namespace targets {

// The replay's linear heap: kFcramBytes from physical kFcramPhysical (the start of FCRAM).
constexpr uint32_t kFcramPhysical = 0x20000000, kFcramBytes = 0x08000000;

// Native resolution (ROADMAP item 109; the app's --ei native 1, pica-replay's
// PICA_REPLAY_NATIVE=1): render the screens at the RG DS panels' own pixel size. Off (the
// default), every pair of buffers is held at 1x. On, a pair whose memory size is a screen's, or
// twice a screen's along the 240 axis, is held in GL at that panel's size, turned (the top panel's
// 640x384 as 384x640, the bottom's 640x480 as 480x640; app/jni/blit.h, place): 240x400 at 8/5,
// 480x400 at 4/5 along x and 8/5 along y, 240x320 at 2/1, 480x320 at 1/1 along x and 2/1 along y
// (Targets::scale_of). A pair twice a screen's width is the game's own 2x supersampling along the
// 240 axis, halved by its DisplayTransfer (the top screen's 480x400 colour buffer at 0x182447C0 in
// the walk capture, docs/spikes/S19-native-resolution.md): held at the panel's size,
// that supersampling is dropped and the transfer copies the GL pixels 1:1 (Targets::transfer()).
// Every other pair stays 1x. Set before the first bind and not changed while a Targets is in use.
extern bool native_screens;
// The size native_screens holds each screen at, in GL pixels: screen_size[screen][0] along the
// screen's 240 axis, [1] along its rows (400 the top's, 320 the bottom's). The default is the RG
// DS's placement, 384x640 and 480x640. The RG DS Plus's app sets its panels' 768x1024 for both
// (app/linux/cli.cpp start): 240x400 then at 16/5 and 64/25, 240x320 at 16/5. Not used with
// twice_screens. Set as native_screens is.
extern uint32_t screen_size[2][2];
// 2x (ROADMAP item 111, D45; the app's --ei native 2, pica-replay's PICA_REPLAY_NATIVE=2): with
// native_screens on and twice_screens on, the same pairs are held at twice each screen's size along
// both axes instead of the panel's: 240x400 and 240x320 at 2/1 (480x800, 480x640), 480x400 and
// 480x320 at 1/1 along x and 2/1 along y (the game's supersampling dropped, as at the panel's
// size). The top's 800x480 is then larger than its 640x384 place; the app reduces it when it
// draws it there (app/jni/blit.h). Off by default; meaningless with native_screens off. Set as
// native_screens is.
extern bool twice_screens;

// The size of a render target's GL buffers over its size in memory: GL pixels = memory pixels x
// xn / xd along x (memory's width, the screens' 240 axis) and x yn / yd along y (its rows). Guest
// memory always holds the 1x bytes in the 1x layout; only GL holds more pixels. 1/1 is the 1x
// renderer.
struct Scale {
  uint32_t xn = 1, xd = 1, yn = 1, yd = 1;
  bool one() const { return xn == xd && yn == yd; }
  static Scale k(uint32_t num, uint32_t den) { return {num, den, num, den}; }
};
// round(v x num / den), halves away from zero: a viewport's corner at the scale (ROADMAP item
// 109's rule: x0 = round(k x), x1 = round(k (x + w))), so adjacent viewports meet without a gap.
inline int32_t scaled(int32_t v, uint32_t num, uint32_t den) {
  const int64_t a = 2 * int64_t(v) * num, b = 2 * int64_t(den);
  return int32_t(a >= 0 ? (a + den) / b : -((-a + den) / b));
}
inline int32_t scaled_x(int32_t v, Scale s) { return scaled(v, s.xn, s.xd); }
inline int32_t scaled_y(int32_t v, Scale s) { return scaled(v, s.yn, s.yd); }

// Told of each range of memory the targets write (card 074-b): what was made from those bytes,
// the texture cache's decoded textures and the pipeline's kept arrays (kept.h), is no longer what
// memory holds.
class Watcher {
 public:
  virtual void written(uint32_t addr, uint32_t size) = 0;  // physical

 protected:
  ~Watcher() = default;
};

// The part of a texture whose pixels are a TextureCopy's, held in GL (Targets::sync_texture):
// w x h texels from (x, y), GL's rows from t = 0, colour attachment 0 of the framebuffer object
// `fbo`. `made` tells one copy from the next (from 1 on); fbo 0: no such part.
struct Patch {
  uint32_t fbo = 0, x = 0, y = 0, w = 0, h = 0;
  uint64_t made = 0;
};

class Targets final : public pica::Renderer {
 public:
  // `vram`: the replay's image of VRAM, pica::kVramBytes bytes from physical pica::kVramPhysical;
  // `fcram` (or nullptr): its linear heap, kFcramBytes from physical kFcramPhysical. A transfer
  // into memory that is not given runs on the CPU (transfer()).
  explicit Targets(uint8_t* vram, uint8_t* fcram = nullptr) : vram_(vram), fcram_(fcram) {}
  Targets(const Targets&) = delete;
  Targets& operator=(const Targets&) = delete;
  ~Targets();

  // For a draw, with a current GLES 3.2 context (headless::open): binds the framebuffer object
  // of the buffers the registers name, loading them from VRAM when they are not held, and marks
  // the buffers the draw may write (COLORBUFFER_WRITE, DEPTHBUFFER_WRITE) as changed. Buffers
  // held that share a byte with the new ones are written back (what a flush left) and dropped
  // first; when kSets pairs are held, the one bound longest ago is. Returns pica::kNumRegs, or
  // the register to stop at: pica::framebuffer()'s, or, while a changed buffer is held
  // unflushed, the first of COLORBUFFER_LOC, DEPTHBUFFER_LOC, FRAMEBUFFER_DIM that names other
  // buffers (ledger A123).
  uint32_t bind(const pica::Gpu& gpu);

  // FRAMEBUFFER_FLUSH: marks each changed buffer of the pair bound last as owed to VRAM, to be
  // written there later from the buffer itself, and holds it as unchanged; with none changed,
  // nothing is done and no register is read. FRAMEBUFFER_INVALIDATE: changes not flushed are lost
  // ("it does not flush the cache"): what earlier flushes left is written to VRAM and the pair is
  // no longer held; when a buffer that owes a flush's bytes was drawn into since, it stops at
  // 0x110 with stop_case() set (round 086). With no change held, GL already holds what VRAM
  // holds, and nothing is done (A126).
  bool flush(const pica::Gpu& gpu, uint32_t* stop) override;
  bool invalidate(const pica::Gpu& gpu, uint32_t* stop) override;

  // Before anything else reads (`write` false) or writes (`write` true) the physical range
  // [addr, addr + size) of VRAM or the linear heap: a DisplayTransfer's source or destination,
  // a MEMORY record of a recording, a texture, vertices, indices, a screen. Before a read, writes
  // back what a flush left in each held buffer in the range, and leaves the pair's other buffer
  // owed; before a write, what it left in both buffers of each pair that has one in the range, and
  // the pair is no longer held, so that the next bind loads what was written. A transfer's output
  // held in GL in the range reaches memory first; a write that covers all of it drops it
  // instead. Returns false, changing nothing, when `write` meets a held buffer while draws are
  // not flushed (the game never does, A126); when a reader meets a pair whose buffer owes a
  // flush's bytes and was drawn into since (round 086), with stop_case() set; or when GL fails.
  bool sync(uint32_t addr, uint32_t size, bool write);
  // Whether sync() of a reader of this range would have bytes to write back, or would refuse it.
  bool owes(uint32_t addr, uint32_t size) const;

  // A DisplayTransfer (pica::display_transfer's, transfer.h) of `in_bytes` from physical `src`
  // to `out_bytes` at `dst`, which do not overlap. A source held at a scale gives an output held
  // at that scale (targets.cpp, kTransferFragment; a halved source twice a screen's width: at the
  // panel's size, transfer()). When its source is exactly the colour buffer of a held pair, flushed, not drawn into since and not yet in VRAM, and nothing else held in
  // GL shares a byte with the source or a held buffer with the destination, it runs in GL: from
  // that buffer into a texture that holds the output until sync() or finish() writes it to
  // memory; *done is set. Otherwise nothing is done and *done is cleared: the caller syncs and
  // runs it on the CPU. False when GL fails (gl_failure()).
  bool transfer(const pica::Transfer& t, uint32_t src, uint32_t in_bytes, uint32_t dst,
                uint32_t out_bytes, bool* done);

  // A TextureCopy of `in_bytes` from physical `src` to `out_bytes` at `dst`, which do not overlap.
  // When it reads exactly the whole colour buffer of a held pair, with no gap, under transfer()'s
  // conditions, and writes it as a tiled image of the same width and height inside one at least
  // as wide (no gap, or lines of one row of tiles with a gap of whole tiles after each), it runs
  // in GL: the buffer's 1x pixels (kDownFragment, the ones a write-back gives) into a texture that
  // holds them until sync() or finish() writes them to memory, the gaps untouched; *done is set.
  // Otherwise as transfer(). The caller does not drop the textures made from the destination:
  // sync_texture() has the new pixels for them.
  bool texture_copy(const pica::TextureCopy& c, uint32_t src, uint32_t in_bytes, uint32_t dst,
                    uint32_t out_bytes, bool* done);
  // sync() before a texture is read. A TextureCopy's output held in GL that lies in the RGBA8
  // texture of one level as a rectangle of its tiles is not written to memory: it is named in
  // *patch, to be copied over the texture made from memory (textures::Cache::bind).
  bool sync_texture(const pica::TexUnit& t, Patch* patch);

  // The screen whose framebuffer is `rows` rows of 240 pixels B, G, R at physical `addr`
  // (replay.h, session_screen) as a GL texture 240 x `rows`: texel (p, r) pixel p of row r,
  // R, G, B in r, g, b. The texture of a transfer output held in GL that is exactly that
  // framebuffer, else one of `screen`'s own (0 or 1) loaded from memory after a sync. 0 when the
  // framebuffer is not in the memory the targets were given, or GL fails (gl_failure()). Valid
  // until the next call of anything here. Its GL size goes to *gl_w x *gl_h (each may be
  // nullptr): 240 x `rows` at 1x; with native_screens on, the screen's at its panel's scale
  // (scale_of(240, rows)), a texture from memory loaded up nearest, texel (P, R) then the 1x pixel
  // (floor((P + 0.5) / k), floor((R + 0.5) / k)).
  uint32_t screen_texture(uint32_t addr, uint32_t rows, int screen, uint32_t* gl_w = nullptr,
                          uint32_t* gl_h = nullptr);

  // The end of a replay: writes back everything a flush left and every transfer output held in
  // GL. False when GL fails, and false with stop_case() set when a buffer that owes a flush's
  // bytes was drawn into since (round 086): that buffer is not written, everything else is.
  bool finish();

  // The renderer's part of a savestate (docs/savestate.md): after finish(), VRAM and the linear
  // heap hold everything GL holds, but for draws not flushed yet - a buffer drawn into since the
  // last FRAMEBUFFER_FLUSH, whose pixels are in GL alone. Their name, or nullptr when there are
  // none and finish() makes memory the whole picture (a load then binds buffers from memory).
  const char* save_refusal() const;

  // After sync(), bind(), flush(), invalidate(), transfer(), screen_texture() or finish()
  // failed: what GL could not do (a name, e.g. "the depth/stencil read-back's shader does not
  // compile"), or nullptr when the failure was not GL's (sync()'s write over draws not
  // flushed). Cleared by each of them.
  const char* gl_failure() const { return gl_failure_; }

  // After bind(), invalidate() or sync() failed in GL (gl_failure() set; flush() makes no GL
  // call since round 086): the whole line "GL: <site> 0x<glGetError value> frame <frame>:
  // <what>" into `buf` (site: "bind", "invalidate" or "sync", the call the game's draw or write
  // met it in; the value 0x0000 when GL raised no error, e.g. out of memory or an incomplete
  // framebuffer), and true; else false and `buf` is not touched. The replay prints it as a FAIL
  // (review 179, m13), not as the STOP of the register the call stops at.
  bool gl_line(char* buf, size_t size, uint32_t frame) const;

  // After invalidate(), sync() or finish() returned false for the game's reason, not GL's: the
  // case it stopped at, named after "pica: STOP " (round 086), else nullptr. Cleared by each
  // call that clears gl_failure().
  const char* stop_case() const { return stop_case_; }
  // ROADMAP item 158: after a draw left out in the player's mode (pipeline.h, leave_out), so that
  // a later stop of another kind is not named by this draw's case.
  void forget_stop_case() { stop_case_ = nullptr; }

  // The depth/stencil read-back (round 079, targets.cpp) on `count` values in a texture of its
  // own: depth first + i * step (mod 2^24), stencil 255 minus its low byte, uploaded, read back
  // through the pass and compared. False with gl_failure() naming the first value that came back
  // changed (or the GL failure). Needs a current GLES 3.1 context; holds no buffers. Chooses the
  // pass's depth conversion first if none is chosen yet (targets.cpp), as the first depth
  // read-back of a Targets does; tests/pica/g_targets runs it on all 2^24 depths on the host, and
  // the app with --ei depthcheck 1 on the device. depth_conversion(): the one chosen, -1 none.
  int depth_conversion() const { return depth_model_; }
  bool depth_check(uint32_t first, uint32_t count, uint32_t step);

  // `watcher` (not owned, or nullptr) is told of every write to memory, after it is done.
  void watch(Watcher* watcher) { watcher_ = watcher; }
  // `fn(ctx)` (or nothing, with nullptr) runs first in every call of this class that can
  // run GL work of its own and is not made from inside a draw - invalidate, sync, transfer,
  // screen_texture, finish, depth_check - so that the pipeline makes the draw call it holds
  // before them (Pipeline::draw_held), in the order the game gave them. flush() runs none (it
  // marks the buffers owed, round 086), bind() and tag() are called by the draw itself.
  void before_gl(void (*fn)(void*), void* ctx) { before_ = fn, before_ctx_ = ctx; }
  // A repeat of the draw before (Pipeline, repeats) goes into the pair bind() bound
  // last, still bound: its marks of a draw are set as bind() sets them, with no GL call. False
  // (nothing changed) when bind() would do more: the pair not held, or other buffers than its.
  bool redraw(const pica::Gpu& gpu);

  // Round 152: how many of this class's own passes (the depth/stencil read-back, the transfer)
  // have run. Each puts back the state it saved, but glEnable(GL_BLEND) enables the blend of
  // every draw buffer, so a caller that keeps GL state of its own (the pipeline) sets it again.
  uint32_t state_restores() const { return restores_; }
  // The framebuffer object bind() bound last, 0 none (profile.h, DrawChanges).
  uint32_t bound_fbo() const { return current_ >= 0 ? set_[current_].fbo : 0; }
  // The scale and the GL size of the buffers bind() bound last (1/1 and 0 x 0 for none): a
  // draw's viewport and the pipeline's record of unknown alpha (tag()) are at that size.
  Scale bound_scale() const { return current_ >= 0 ? set_[current_].scale : Scale(); }
  uint32_t bound_gl_width() const { return current_ >= 0 ? set_[current_].gw : 0; }
  uint32_t bound_gl_height() const { return current_ >= 0 ? set_[current_].gh : 0; }

  // Round 118 (ledger A360): attaches `texture`, an R8 texture the GL size of the colour buffer
  // bind() bound last (bound_gl_width() x bound_gl_height()), or 0 for none, to that pair's framebuffer object at colour attachment 1,
  // with the draw buffers attachments 0 and 1, or 0 alone. It is the pipeline's record of where
  // that buffer's alpha was left unknown; nothing here reads or writes it. Call after bind().
  void tag(uint32_t texture);

  static constexpr int kSets = 4, kOutputs = 8, kCopies = 2;

 private:
  // A pair of buffers (colour [0], depth and stencil [1]) as GL holds them.
  struct Set {
    pica::Framebuffer fb = {};
    // Held; each buffer changed by a draw since the last flush; flushed, and those bytes not yet
    // written to VRAM.
    bool held = false, changed[2] = {}, unwritten[2] = {};
    // The buffers draws go to (fbo, colour, depth); width x height their size in memory
    // (FRAMEBUFFER_DIM), gw x gh their size in GL, `scale` the one between.
    uint32_t fbo = 0, colour = 0, depth = 0, width = 0, height = 0, gw = 0, gh = 0;
    Scale scale;
    uint32_t tag = 0;    // the texture at colour attachment 1 (tag()), 0 none
    uint64_t bound = 0;  // when it was bound last (bind()'s count)
  };
  // A transfer's output in GL: `bytes` at physical `addr`, `width` pixels by `rows` in memory,
  // gw x gh in GL (its source's `scale`), owed to memory while `owed`.
  struct Output {
    uint32_t addr = 0, bytes = 0, width = 0, rows = 0, texture = 0, fbo = 0, gw = 0, gh = 0;
    Scale scale;
    bool owed = false;
    uint64_t made = 0;
  };
  // A TextureCopy's output in GL at 1x: w x h pixels of a tiled RGBA8 image `stride` pixels wide,
  // its pixel (0, 0) at physical `addr`, `bytes` with the gaps between its rows of tiles. GL's
  // rows as a colour buffer's (targets.cpp, copy()).
  struct Copy {
    uint32_t addr = 0, bytes = 0, w = 0, h = 0, stride = 0, texture = 0, fbo = 0;
    bool owed = false;
    uint64_t made = 0;
  };
  uint8_t* memory(uint32_t addr, uint32_t size) const;
  // The held pair whose colour buffer is w x h at physical `src`, flushed, not yet in VRAM and not
  // drawn into since, when nothing else held in GL shares a byte with it or a held buffer with
  // [dst, dst + out_bytes); else -1 (transfer(), texture_copy()).
  int source_of(uint32_t src, uint32_t in_bytes, uint32_t w, uint32_t h, uint32_t dst,
                uint32_t out_bytes) const;
  // sync(), but for the copy `but` (or nullptr), which stays in GL.
  bool sync_but(uint32_t addr, uint32_t size, bool write, const Copy* but);
  bool write_copy(Copy& o);
  // The scale of a colour/depth pair of w x h pixels in memory.
  static Scale scale_of(uint32_t w, uint32_t h);
  uint32_t moved(const Set& s, const pica::Framebuffer& fb) const;
  // Writes what a flush left in the buffers of `s` in `which` (bit 0 colour, 1 depth) to VRAM.
  bool write_back(Set& s, uint32_t which = 3);
  // A buffer of `s` in `which` owes VRAM a flush's bytes and was drawn into since (round 086).
  static bool after_flush(const Set& s, uint32_t which = 3);
  bool write_output(Output& o);
  // `texture` holds w x h memory pixels at `scale`; `linear` gets w x h words, each the texel
  // that holds the 1x pixel's centre (targets.cpp, kPackFragment).
  bool read_depth_stencil(uint32_t texture, uint32_t w, uint32_t h, Scale scale, uint32_t* linear);
  // The same for the RGBA8 `texture`: its w x h pixels at 1x reduced on the GPU (kDownFragment),
  // then read, RGBA bytes per pixel, GL's rows from its first.
  bool read_colour(uint32_t texture, uint32_t w, uint32_t h, Scale scale, uint32_t* linear);
  // Its pass: draws `texture` reduced to w x h into `fbo` and binds that for reading; under save().
  bool reduce(uint32_t texture, uint32_t w, uint32_t h, Scale scale, uint32_t fbo);
  // One of the kPacks RGBA8 targets at w x h, (re)allocated when none is; under save().
  int pack_target(uint32_t w, uint32_t h);
  // gl_ok(): glGetError() == GL_NO_ERROR, keeping the first error's value for gl_line().
  bool gl_ok();
  // The outermost of bind(), invalidate() and sync() running, for gl_line()'s site.
  struct Entry {
    Entry(Targets& t, const char* site);
    ~Entry();
    Entry(const Entry&) = delete;
    Entry& operator=(const Entry&) = delete;
    Targets& t_;
    bool outer_;
  };
  const char* site_ = nullptr;       // the outermost entry running
  const char* fail_site_ = nullptr;  // the one that ended with gl_failure() set
  uint32_t gl_error_ = 0;
  const char* gl_failure_ = nullptr;
  const char* stop_case_ = nullptr;
  char stop_line_[96] = {};
  bool depth_model();
  bool check(uint32_t first, uint32_t count, uint32_t step);
  int depth_model_ = -1;  // the pass's depth conversion (targets.cpp), -1 until chosen
  char check_line_[448] = {};
  // The passes' programs and vertex array, made once (false with gl_failure() when they cannot).
  bool passes();
  // The depth/stencil read-back's pass (round 079): its two programs (depth, stencil), a vertex
  // array with no attributes, and kPacks RGBA8 textures on framebuffer objects, each kept at its
  // size, so that buffers of two sizes that alternate do not reallocate one each time (review
  // 179); a new size takes them in turn (pack_next_).
  static constexpr int kPacks = 3;
  uint32_t pack_program_[2] = {}, pack_vao_ = 0, pack_texture_[kPacks] = {}, pack_fbo_[kPacks] = {};
  uint32_t down_program_ = 0;  // the reduction of a scaled colour buffer to 1x (read_colour)
  uint32_t pack_width_[kPacks] = {}, pack_height_[kPacks] = {}, pack_next_ = 0;
  // The transfer's program (round 081) and the screens' own textures (screen_texture()).
  uint32_t transfer_program_ = 0, transfer_copy_program_ = 0, screen_[2] = {};
  uint8_t* vram_;
  uint8_t* fcram_;
  Set set_[kSets];
  int current_ = -1;  // the pair bound last, -1 none
  uint64_t binds_ = 0, transfers_ = 0;
  Output output_[kOutputs];
  Copy copy_[kCopies];
  Watcher* watcher_ = nullptr;
  void (*before_)(void*) = nullptr;  // before_gl()
  void* before_ctx_ = nullptr;
  void held() const {
    if (before_ != nullptr) before_(before_ctx_);
  }
  uint32_t restores_ = 0;  // state_restores()
};

}  // namespace targets
