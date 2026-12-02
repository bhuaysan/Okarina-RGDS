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
#pragma once

#include <stdint.h>

#include "pica.h"
#include "transfer.h"

namespace targets {

// The replay's linear heap: kFcramBytes from physical kFcramPhysical (the start of FCRAM).
constexpr uint32_t kFcramPhysical = 0x20000000, kFcramBytes = 0x08000000;

// Told of each range of memory the targets write (card 074-b): what was made from those bytes,
// the texture cache's decoded textures, is no longer what memory holds.
class Watcher {
 public:
  virtual void written(uint32_t addr, uint32_t size) = 0;  // physical

 protected:
  ~Watcher() = default;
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
  // a MEMORY record of a recording, a texture, vertices, indices, a screen. Writes back what a
  // flush left in each pair held that has a buffer in the range; before a write there, the pair
  // is also no longer held, so that the next bind loads what was written. A transfer's output
  // held in GL in the range reaches memory first; a write that covers all of it drops it
  // instead. Returns false, changing nothing, when `write` meets a held buffer while draws are
  // not flushed (the game never does, A126); when a reader meets a pair whose buffer owes a
  // flush's bytes and was drawn into since (round 086), with stop_case() set; or when GL fails.
  bool sync(uint32_t addr, uint32_t size, bool write);

  // A DisplayTransfer (pica::display_transfer's, transfer.h) of `in_bytes` from physical `src`
  // to `out_bytes` at `dst`, which do not overlap. When its source is exactly the colour buffer
  // of a held pair, flushed, not drawn into since and not yet in VRAM, and nothing else held in
  // GL shares a byte with the source or a held buffer with the destination, it runs in GL: from
  // that buffer into a texture that holds the output until sync() or finish() writes it to
  // memory; *done is set. Otherwise nothing is done and *done is cleared: the caller syncs and
  // runs it on the CPU. False when GL fails (gl_failure()).
  bool transfer(const pica::Transfer& t, uint32_t src, uint32_t in_bytes, uint32_t dst,
                uint32_t out_bytes, bool* done);

  // The screen whose framebuffer is `rows` rows of 240 pixels B, G, R at physical `addr`
  // (replay.h, session_screen) as a GL texture 240 x `rows`: texel (p, r) pixel p of row r,
  // R, G, B in r, g, b. The texture of a transfer output held in GL that is exactly that
  // framebuffer, else one of `screen`'s own (0 or 1) loaded from memory after a sync. 0 when the
  // framebuffer is not in the memory the targets were given, or GL fails (gl_failure()). Valid
  // until the next call of anything here.
  uint32_t screen_texture(uint32_t addr, uint32_t rows, int screen);

  // The end of a replay: writes back everything a flush left and every transfer output held in
  // GL. False when GL fails, and false with stop_case() set when a buffer that owes a flush's
  // bytes was drawn into since (round 086): that buffer is not written, everything else is.
  bool finish();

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

  // Round 152: how many of this class's own passes (the depth/stencil read-back, the transfer)
  // have run. Each puts back the state it saved, but glEnable(GL_BLEND) enables the blend of
  // every draw buffer, so a caller that keeps GL state of its own (the pipeline) sets it again.
  uint32_t state_restores() const { return restores_; }
  // The framebuffer object bind() bound last, 0 none (profile.h, DrawChanges).
  uint32_t bound_fbo() const { return current_ >= 0 ? set_[current_].fbo : 0; }

  // Round 118 (ledger A360): attaches `texture`, an R8 texture the size of the colour buffer
  // bind() bound last, or 0 for none, to that pair's framebuffer object at colour attachment 1,
  // with the draw buffers attachments 0 and 1, or 0 alone. It is the pipeline's record of where
  // that buffer's alpha was left unknown; nothing here reads or writes it. Call after bind().
  void tag(uint32_t texture);

  static constexpr int kSets = 4, kOutputs = 8;

 private:
  // A pair of buffers (colour [0], depth and stencil [1]) as GL holds them.
  struct Set {
    pica::Framebuffer fb = {};
    // Held; each buffer changed by a draw since the last flush; flushed, and those bytes not yet
    // written to VRAM.
    bool held = false, changed[2] = {}, unwritten[2] = {};
    // The buffers draws go to (fbo, colour, depth).
    uint32_t fbo = 0, colour = 0, depth = 0, width = 0, height = 0;
    uint32_t tag = 0;    // the texture at colour attachment 1 (tag()), 0 none
    uint64_t bound = 0;  // when it was bound last (bind()'s count)
  };
  // A transfer's output in GL: `bytes` at physical `addr`, `width` pixels by `rows`, owed to
  // memory while `owed`.
  struct Output {
    uint32_t addr = 0, bytes = 0, width = 0, rows = 0, texture = 0, fbo = 0;
    bool owed = false;
    uint64_t made = 0;
  };
  uint8_t* memory(uint32_t addr, uint32_t size) const;
  uint32_t moved(const Set& s, const pica::Framebuffer& fb) const;
  bool write_back(Set& s);
  // A buffer of `s` owes VRAM a flush's bytes and was drawn into since (round 086).
  static bool after_flush(const Set& s);
  bool write_output(Output& o);
  bool read_depth_stencil(uint32_t texture, uint32_t w, uint32_t h, uint32_t* linear);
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
  uint32_t pack_width_[kPacks] = {}, pack_height_[kPacks] = {}, pack_next_ = 0;
  // The transfer's program (round 081) and the screens' own textures (screen_texture()).
  uint32_t transfer_program_ = 0, screen_[2] = {};
  uint8_t* vram_;
  uint8_t* fcram_;
  Set set_[kSets];
  int current_ = -1;  // the pair bound last, -1 none
  uint64_t binds_ = 0, transfers_ = 0;
  Output output_[kOutputs];
  Watcher* watcher_ = nullptr;
  uint32_t restores_ = 0;  // state_restores()
};

}  // namespace targets
