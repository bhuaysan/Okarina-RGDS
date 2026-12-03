// The top screen's 2D draws under the panel lever (docs/spikes/S24-hud-aspect.md, ROADMAP item
// 111 (b), D45/D46). With the guest's lever bit 3 (runtime/hle/ipc.h kLeverPanel) the game's 3D
// view covers 1.25 times more along the top's vertical axis and the app stretches the 400x240 top
// onto the 4:3 panel (docs/spikes/S23-full-panel-top.md); the game's 2D layout (HUD, text boxes,
// menus) keeps its 400x240 placement and comes out 1.25 times too tall. This finds those draws
// and the half of the screen each sits in, so the vertex shader's pica_squash (vshader.h) can
// bring it back to 1:1 at its own edge.
//
// The top's vertical axis is clip x: the shown top's row y is the colour buffer's pixel 239 - y
// along its 240 axis (replay.cpp screen_shown), GL window x, so clip x = -1 is the screen's
// bottom edge and +1 its top (S24 section 1, checked on the game's minimap and text boxes).
//
// The rule (S24 verdict):
// - a 2D draw is one into a top colour buffer (FRAMEBUFFER_DIM 240 or 480 x 400) whose c3 is
//   (0, 0, 0, 1), the w row of an orthographic projection (S23). 480 x 400, a top drawn at
//   twice its width, is taken as well; every 2D draw of S24's recordings was into 240 x 400.
//   ASSUMPTION: no colour buffer of these sizes but the top's own takes 2D draws (a texture
//   drawn into at 240 x 400 would be squashed too); flips if one is found;
// - its box is the smallest and largest clip x / w over its vertices, run through pica::vsh_run,
//   then clamped to the screen [-1, 1];
// - a box from <= -0.95 to >= 0.95 is full (fades, black backgrounds, the title logo): unchanged,
//   it has to cover the whole panel; one wholly in the lower half (max <= 0) is anchored at the
//   bottom edge: x' = 0.8 x - 0.2 w; wholly in the upper half (min >= 0) at the top edge:
//   x' = 0.8 x + 0.2 w; one across the middle is squashed about the centre: x' = 0.8 x.
//   0.8 = 1 / 1.25, the app's stretch of the top (640 / 400 across, 480 / 240 along: 1.6 / 2.0).
//
// The box costs a vsh_run per vertex done plainly (4-5 us each on the host; a text page of 1084
// vertices took 4.6 ms). Every 2D draw the game made in S24's recordings has a position affine in
// its array inputs (v0.x and v0.y only), so the box is fitted: one run on a base input (every
// array component 0) and one per array component set to 1 give x and w as base + sum g * input,
// which is checked against a real run at the first, middle and last index; then each vertex
// costs its fetch and a dot product. The components that moved the position are learned per
// vertex layout, so later fits probe only those (a failed check probes all of them again). A
// fit is kept per program, uniforms, layout and fixed values (64 of them); a kept one is checked
// at one vertex of each draw that uses it. A draw of at most 8 vertices (by index range), or
// one whose fit fails its check, is run per vertex.
// ASSUMPTION: a position that matches its fit at the checked vertices is affine at all of a
// draw's vertices (S24: the fitted box equalled the per-vertex one within 1.9e-6 on all 21060 2D
// draws of the walk); flips if a 2D program branches on, or multiplies, its array inputs in a
// way the checked vertices do not show - that draw's box, and so its half, would be wrong.
#pragma once

#include <stdint.h>

#include "pica.h"
#include "vsh.h"

namespace hud {

enum class Class : uint8_t {
  kNone,    // not decided (a vertex outside its bytes, a stop in vsh_run, a w not above 0): unchanged
  kFull,    // covers the screen: unchanged
  kLow,     // the lower half: anchored at the bottom edge (clip x -1)
  kHigh,    // the upper half: anchored at the top edge (clip x +1)
  kCentre,  // across the middle: squashed about it
};

// pica_squash of the class (vshader.h, pica::vsh_glsl): (a - 1, b) of x' = a x + b w.
void squash_of(Class c, float squash[2]);

// A draw into a colour buffer of FRAMEBUFFER_DIM `width` x `height` with the vertex shader
// configuration `v` is a 2D draw on the top screen.
// ASSUMPTION: the game's 2D draws have c3 = (0, 0, 0, 1) and its perspective draws do not (S23,
// S24: all 31766 2D draws of the recordings, the 3D tunic of the pause menu untouched); flips if
// a perspective draw into the top ever has the w row (0, 0, 0, 1) in c3, or a 2D draw keeps its
// projection elsewhere.
bool top_2d(uint32_t width, uint32_t height, const pica::VshConfig& v);

// The class of a box of clip x / w, [x0, x1] (not clamped).
Class of_box(float x0, float x1);

// A draw's vertex memory as the pipeline read it (synced with the render targets, pipeline.cpp):
// its `count` 16-bit indices at `indices` (the game's memory: no alignment), the smallest `lo`
// and largest `hi` of them, and per vertex buffer b the bytes from vertex lo on, `bytes[b]` of
// them at `array[b]` (nullptr where the draw uses no such buffer).
struct Vertices {
  const uint8_t* indices;
  uint32_t count, lo, hi;
  const uint8_t* array[12];
  uint32_t bytes[12];
};

// Totals over every classify() (all Classifiers), for pica-replay's line and the tests.
struct Stats {
  uint64_t draws;       // classify() calls
  uint64_t exact;       // of them, boxes from a vsh_run per vertex
  uint64_t fitted;      // boxes from a fit (made or kept)
  uint64_t fits_made;   // fits made (cache misses that passed their check)
  uint64_t fit_failed;  // fits or kept fits that failed their check (then run exactly)
  uint64_t runs;        // pica::vsh_run calls
  uint64_t none;        // draws left kNone
  uint64_t ns;          // time in classify()
};
extern Stats stats;

class Classifier {
 public:
  Classifier() = default;
  Classifier(const Classifier&) = delete;
  Classifier& operator=(const Classifier&) = delete;
  ~Classifier();

  // The class of draw `d` (2D, top_2d()), with vertex shader `v` of `gpu`, from its vertices in
  // `m`; its box in *x0, *x1 when not kNone. kNone, and no box, when a vertex's attribute lies
  // outside the bytes of its buffer, vsh_run stops, or a vertex's w is not finite and above 0.
  Class classify(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                 const Vertices& m, float* x0 = nullptr, float* x1 = nullptr);

  // For the tests: kAuto as above; kExact runs every draw per vertex; kFit fits every draw
  // whatever its size (a failed check still runs it per vertex).
  enum class Path : uint8_t { kAuto, kExact, kFit };
  void set_path(Path p) { path_ = p; }

  static constexpr uint32_t kSmall = 8;     // index ranges of at most this many: per vertex
  static constexpr uint32_t kFits = 64;     // fits kept
  static constexpr uint32_t kLayouts = 16;  // learned component masks kept

 private:
  // What a fit depends on besides the vertices; compared whole (no padding: memset to 0 first).
  struct Key {
    uint64_t program;          // pica::Gpu::vsh_program_hash()
    uint32_t entry, bools;
    uint8_t pos_x, pos_w;      // the output register and component of position x and w
    uint8_t attributes, zero;
    uint8_t layout[12][4];     // per attribute: fixed, register, type, size
    // The layout part ends here (kLayoutBytes): the learned masks are keyed on it.
    float fixed[12][4];
    float c[pica::kFloatUniforms][4];
  };
  static constexpr uint32_t kLayoutBytes = 8 + 4 + 4 + 4 + 48;
  struct Fit {
    uint64_t hash;
    Key key;
    float base[2];         // x and w of the base input
    uint32_t n;            // terms
    uint8_t attr[48], k[48];
    float g[48][2];        // d(x, w) / d(attribute attr[i] component k[i])
  };
  struct Layout {
    uint8_t key[kLayoutBytes];
    uint8_t mask[12];      // per attribute, bit k: component k moved the position
  };
  bool box_exact(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                 const Vertices& m, float* x0, float* x1);
  // Makes a fit into *f (probing only `mask`'s components when not nullptr) and checks it at
  // three vertices; false when a run stops, a fetch fails or the check fails.
  bool make_fit(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                const Vertices& m, const uint8_t* mask, Fit* f);
  bool check_fit(const pica::Gpu& gpu, const pica::VshConfig& v, const pica::Draw& d,
                 const Vertices& m, const Fit& f, uint32_t index_at);
  bool box_fit(const pica::Draw& d, const Vertices& m, const Fit& f, float* x0, float* x1);
  // vsh_run on `in`: the position's x and w; false on a stop.
  bool run(const pica::Gpu& gpu, const pica::VshConfig& v, const float in[16][4], float* x,
           float* w);
  Path path_ = Path::kAuto;
  Fit* fits_ = nullptr;  // kFits of them, calloc'd on the first fit
  uint32_t fits_n_ = 0;
  Layout layouts_[kLayouts] = {};
  uint32_t layouts_n_ = 0;
  uint8_t* seen_ = nullptr;  // 65536 flags, by index, for the per-vertex runs
  Key key_ = {};
};

}  // namespace hud
