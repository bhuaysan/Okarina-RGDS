// The program list linked before play, without the platform (ROADMAP item 141 slice 2, item 168):
// the rules (shader_prep.h) given the driver, the list and the links on EGL contexts, for Android
// (app/jni/shaders.cpp: JNI, Main.java's screen) and okarina-linux (app/linux/shaders_linux.cpp:
// the panels' text) alike. The platform names its EGL display and how a context is made; the rest
// - the stamp, the list from the RomFS and the code.elf, the jobs on shader_prep::kThreads
// workers, the log lines - is this one code on both.
//
// Design: each worker has its own EGL context, all in one share group with the first context, as
// spike S29 measured them on the RG DS (12.0 s for the 1032 fragment programs on four threads;
// docs/spikes/s29-shader-list/s29-link.cpp) and spike S45 on the RG DS Plus (25.1 s for the 1064
// programs on four, docs/spikes/S45-linux-prelink.md). The programs themselves are not shared:
// each is saved as a binary into <files>/shader-cache (the directory the run hands fshader) and
// deleted, and the run's own context loads the binaries (fshader.h). The display is never
// terminated: the run's render thread takes the same process-wide EGLDisplay later.
#pragma once

#include <EGL/egl.h>
#include <stdint.h>

#include "seen_instanced.h"
#include "shader_prep.h"

namespace shader_link {

// The platform's EGL. display(): the EGLDisplay the run will use (not yet initialised: prepare
// does it). context(): a GLES 3 context on `config` in `share`'s group. name: what context()
// makes, for the log ("GLES 3.2"). no_surface: where the display offers no pbuffer config, the
// contexts are made current on no surface (EGL_KHR_surfaceless_context,
// `docs/reference/EGL_KHR_surfaceless_context - Khronos.txt`); false: a pbuffer config is required.
struct Egl {
  EGLDisplay (*display)();
  EGLContext (*context)(EGLDisplay display, EGLConfig config, EGLContext share);
  const char* name;
  bool no_surface;
};

struct Args {
  const char* files;     // the run's directory: the cache is <files>/shader-cache
  const char* romfs;     // the run's RomFS, "<path>:<offset>:<size>" (decimal or 0x hex)
  const char* code;      // the run's code.elf
  int64_t version_code;  // the build's identity in the stamp (shader_prep::build_id)
  Egl egl;
  // Whether the linked pairs are made too: each fragment program of the list with the vertex
  // program, then those of `seen` with its instanced variant, saved under the key a draw looks a
  // pair up by (fshader::prelink_pair). false on both handhelds. okarina-linux draws with the
  // separable programs (app/linux/cli.h kShipLever). Android links a pair the first time a draw
  // asks for it, on the pair thread (pairlink.h), and draws with the separable programs until it
  // is there: the fight against Ganondorf linked 115 pairs so, 1.9 s each, with one to three
  // seconds under 58 guest frames and 0.25-0.29 s of silence after the first 10 s (RG DS, three
  // replays from empty caches, 2026-12-16), where all the pairs before play took 9.3 minutes.
  bool pairs;
  // The APK's shader pack, "<path>:<offset>:<size>" (shader_pack.h): a program it has is taken
  // from it instead of linked. nullptr or empty: none.
  const char* pack = nullptr;
  // The fragment programs whose instanced pairs are made (seen_instanced.h), by GLSL hash, each
  // once. One that the list does not hold: the table is stale and every instanced pair is made.
  const uint64_t* seen = kSeenInstanced;
  uint32_t nseen = kSeenInstancedCount;
};

// Blocking: shader_prep::prepare with the device's driver, the list and the links, the cache
// directory checked first (private_dir.h: a refused one links nothing, kFailed); one log line
// with the outcome (app_log.h). After a whole list the cache's binaries that neither the list nor
// a pair of its programs uses are deleted: an older build's, whose GLSL differed, and another
// driver's. `progress` is updated as it goes; `stop` may end it early.
shader_prep::Outcome prepare(const Args& a, shader_prep::Progress* progress,
                             const shader_prep::Stop* stop);

}  // namespace shader_link
