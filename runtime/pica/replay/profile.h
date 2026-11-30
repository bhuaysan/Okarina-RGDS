// Where a replayed frame's time goes (round 081, ROADMAP queue item 66): the time of each stage
// of the replay, summed, for the per-stage breakdown in docs/perf.md. Off unless a caller turns it
// on (the app with --ei profile 1 or 2); then each Scope adds the time spent in its stage,
// exclusive: entering a stage pauses the one around it, so the stages add up to the time spent
// in them. Times are the CPU's (CLOCK_MONOTONIC) and GL work runs later on the GPU, so a GL
// call that waits for the GPU (glReadPixels, eglSwapBuffers) also carries the GPU time of the
// work queued before it. With `finish` set, gpu_wait() first waits for that work with glFinish,
// in its own stage, and gpu_done() waits in the stage that queued the work, so that a read-back's,
// a load's time is its own (and the draws' GPU time shows as gpu-wait).
#pragma once

#include <stdint.h>

namespace profile {

enum Stage : int {
  kParse,         // session_frame() outside every stage below: records, command lists, registers
  kDraw,          // Pipeline::draw() on the CPU: vertex and index uploads, state, the GL calls
  kFlush,         // Targets::flush(): marking the buffers owed (round 086; a blit until then)
  kLoad,          // loading render targets from VRAM: tiled to linear, upload
  kGpuWait,       // with `finish`: glFinish before a read-back, a load or a flush's copy (the
                  // GPU work queued before it: mostly the draws')
  kReadColour,    // glReadPixels of a colour buffer
  kDetileColour,  // linear to tiled, colour
  kDepthPass,     // the depth/stencil pack pass and its glReadPixels
  kDetileDepth,   // linear to tiled, depth and stencil
  kTransfer,      // DisplayTransfer
  kShader,        // round 111: a vertex or fragment shader not in its cache: translated,
                  // compiled and linked (the cache's misses only)
  kTexUpload,     // round 111: a texture not in its cache: decoded and uploaded
  // Round 119: parts of kDraw (Pipeline::draw), which is what is left of it.
  kDrawArrays,    // the index scan and the index and vertex arrays' copies into the streams
  kDrawConfig,    // the shader, combiner, texture unit and fragment registers decoded, the caches
                  // looked up (a miss's build is kShader)
  kDrawGl,        // the attributes, uniforms and state set, and glDrawElements
  kStages
};

extern bool on;      // accumulate (default false)
extern bool finish;  // glFinish in gpu_wait() (default false)
extern uint64_t ns[kStages];
extern uint64_t count[kStages];  // round 111: how often each stage was entered (a Scope's start)
// Round 153 (ROADMAP item 113 (d)): the count path's glGetQueryObjectuiv (Pipeline::draw, a draw
// over a buffer with unknown alpha): calls and their time while `on`. A part of kDrawGl, not a
// stage of its own, so the stages' sums stay what they were; reset() clears them.
extern uint64_t query_ns, query_count;
uint64_t now_ns();
// Clears every stage's sum and count.
void reset();
// With `finish`: glFinish(), its time in kGpuWait.
void gpu_wait();
// With `finish`: glFinish(), its time in the stage that runs.
void gpu_done();

class Scope {
 public:
  explicit Scope(Stage s);
  ~Scope();
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

 private:
  int previous_ = -1;
  bool active_ = false;
};

}  // namespace profile
