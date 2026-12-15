// okarina-linux's command line (ROADMAP item 147, D63) and the run it starts: the core's Start
// (app_core.h) as Main.java fills it for a player's run, from the options instead of an intent.
#ifndef APP_LINUX_CLI_H
#define APP_LINUX_CLI_H

#include <stddef.h>

#include "app_core.h"

namespace cli {

// The MemAvailable okarina-linux's preload of linked pairs leaves to the run (core::Start::
// preload_reserve_mb). On the RG DS Plus (1 GB, no swap) a preload of all 256 listed pairs got it
// OOM-killed before play; with 64 preloaded, p5-scene2's play after the preload took 253 MB of
// MemAvailable (the guest ~86 MB, the app's own growth, the kernel's), its lowest 362 MB
// (docs/perf.md, round 318). 400 MB is that plus ~150 MB for the pairs a run draws that were not
// preloaded (~4 MB each; a warm rerun loaded 26, S45).
// ASSUMPTION: a run needs at most 400 MB of MemAvailable after the preload; flips if a run whose
// preload stopped at the reserve is OOM-killed, or its MemAvailable falls under ~50 MB in play.
constexpr int kPreloadReserveMb = 400;

// The lever mask of a start without --lever: the core's ship layout (the top on its whole panel
// and its 2D draws 1:1, app.cpp resolve_lever: bits 3 and 4) with each draw's two shaders as
// separable programs (pipeline.h kLeverSeparable, bit 5) instead of one linked pair.
// Measured on the RG DS Plus (981 MB, no swap) on 2026-12-13 with tools/linux/play.sh replay on
// a played boss fight of 13184 frames: with linked pairs the app grew by about 3.5 MB a pair to
// 544 MB and Panfrost's buffer allocation failed at frame 9777 (a played run was OOM-killed);
// with separable programs and no preload the run ended at 76 MB. In play a fragment program's
// binary loaded in 1-2 ms, a linked pair's in 110-135 ms on the render thread.
// ASSUMPTION: on Panfrost a draw with a program pipeline object costs no more than the device
// can afford (the linked pairs were chosen for the RG DS's Mali driver, 40 against 21 us a draw);
// flips if a scene that held 30 pictures a second with --lever 24 does not with this mask.
constexpr int kShipLever = (1 << 3) | (1 << 4) | (1 << 5);
// True when a start with this --lever (-1: none given) draws with separable programs. Such a
// start preloads no linked pairs (cli.cpp start). The first start's list (prelink.h) is linked
// either way: its programs are the single stages, which the separable programs load.
constexpr bool separable(int lever) { return ((lever < 0 ? kShipLever : lever) & (1 << 5)) != 0; }

struct Options {
  const char* card = "/dev/dri/card0";
  // The connectors of the 3DS top and bottom screen (BananaOS's convention on the RG DS: the top
  // panel is DSI-2; spike S28, docs/spikes/S28-linux-host.md "Panels").
  const char* top = "DSI-2";
  const char* bottom = "DSI-1";
  const char* files = nullptr;   // the run's directory: boundary file, guest log, saves, caches
  const char* libs = nullptr;    // the directory of the guest, libguest.so; default: files
  const char* image = nullptr;   // code.elf, a file in `files`
  const char* romfs = nullptr;   // <file>:<offset>:<size>, the file absolute or a name in `files`
  const char* save = "save";     // the save directory, a name in `files`
  // --state: the run starts from the savestate <files>/states/<state> (docs/savestate.md, "In the
  // app"), with `save` as it is; "": from the boot. Not with --input: the guest refuses a state
  // saved with another input script than the run's, and such a state has none.
  const char* state = "";
  const char* language = "";     // the guest's --language (2 to 8 letters a-z); "": the game's
  int frames = 0;                // the guest's --frames; 0: no limit
  int lever = -1, native = -1;   // -1: kShipLever (above) and the core's 2x
  // --render TWxTH:BWxBH: with --native 1, the size the top and the bottom screen are rendered
  // at instead of their place on the panel (cli.cpp screens); the app draws each on its place.
  int render[4] = {0, 0, 0, 0};
  int smooth = 0;                // --smooth: core::Start::smooth
  int shot = 0;                  // --shot: core::Start::shot
  // --pica-stop-frame: core::Start::pica_stop_frame, the replay's test hook (a draw that stops),
  // to see the player's mode on the device; 0 or less: none
  int pica_stop_frame = 0;
  int place = 3;                 // the threads' placement (Main.java's PLACE)
  // How a held page flip waits (kms::Screens::open): 2 submitted by a thread of their own
  // (kms::Screens::kFlipThread, the default since 2026-12-13), 1 both panels' together in the
  // bottom's present, 0 each in its own present; 1 and 0 for an A/B screening on the device.
  int flip = 2;
  // A measured run (docs/perf.md "Profiles", Main.java's extras of the same names): the guest's
  // input script (a name in `files`, played from the boot), the profile (1: the WINDOW, LATE and
  // MEASURE lines), the warm-up and the measure window in seconds (0: none).
  const char* input = "";
  int profile = 0, warmup = 0, measure = 0;
  // The profile's parts left out (core::Start::profile_off, core::ProfileOff bits). Default: the
  // GPU timer queries. On the RG DS Plus (BananaOS, Panfrost) they kept the render thread asleep
  // outside every ledger part for ~260 ms a second and halved p5-scene2 to 15 fps; without them it
  // ran at 30 fps as without --profile, the on-time lines kept (round 298's screening, docs/perf.md
  // rows of 2026-12-11). ASSUMPTION: a TIME_ELAPSED query's begin, end or availability check waits
  // for the GPU on Panfrost; flips if a run with --profile-off 0 there keeps its frame rate.
  int profile_off = core::kProfileOffGpuTimer;
  // The sound (audio_alsa.cpp, ROADMAP item 147 slice 4): 1 the guest's sound to the ALSA PCM
  // `audio_device`, its reading pacing the guest in real time (D24); 0 none, the guest then runs
  // unpaced. "default" is the output BananaOS has chosen (its /etc/asound.conf).
  int audio = 1;
  const char* audio_device = "default";
  // PAN_MESA_DEBUG for the Panfrost driver, set before it loads (main.cpp); "-" (the default)
  // leaves the environment's. noafbc turns Mesa's AFBC off, which also removed the 20 s freezes
  // of a cold Mesa shader cache in the first texture upload after a draw with a vertex program
  // (prelink.h; RG DS Plus, a played run's replay, 2026-12-13: two with AFBC, none with noafbc).
  // Not the default: on the boss replay (seconds 150-215) noafbc had the bottom on time 94.7 %
  // against 97.6 %, and 922 top pictures queued "later" against 333 (2026-12-13, one A/B pair).
  // prelink pays those waits before play instead.
  const char* pan_debug = "-";
  // The sound's slack against a stall of the guest (a screening lever, ROADMAP D39): the ring's
  // high-water mark in audio frames of 4.9 ms (the core's audio_hw, 1-32) and the ALSA buffer
  // asked for in ms (10-500). Default 16 frames and 40 ms (audio_linux.h's ASSUMPTION: the
  // screening on the RG DS Plus of 2026-12-14; Android keeps 8 frames). Sound then lags the
  // picture by up to about 120 ms (it was 24 frames and 80 ms, about 200 ms, before the flip
  // thread).
  int audio_hw = 16, audio_buffer_ms = 40;
  // The input (evdev.h, ROADMAP item 147 slice 3): the bottom touchscreen is the one whose sysfs
  // path holds `touch` (BananaOS's BANANADS_TOUCH default; spike S28); input_log 1 logs every
  // event of an opened device as it arrives; input_check > 0 runs no game: the devices are
  // opened and every event logged with what it maps to for that many seconds (a self-check on
  // the device; --files, --image and --romfs are then not needed).
  const char* touch = "fe5e0000.i2c";
  int input_log = 0, input_check = 0;
  // --message TEXT runs no game (message.h, ROADMAP item 167): TEXT on the top panel, the keys
  // that answer it on the bottom one (message_bottom, else "Press A or Y"), until one of
  // message_keys ("a,y", "any"; the home key always answers) is pressed or message_timeout
  // seconds have passed (0: no limit). --files, --image and --romfs are then not needed.
  const char* message = nullptr;
  const char* message_bottom = nullptr;
  const char* message_keys = "a";
  int message_timeout = 600;
};

// Parses argv into `o`: 0 a run, 1 --help, 2 an error (named in `err`).
int parse(int argc, char** argv, Options* o, char* err, size_t err_size);

// The usage text.
const char* usage();

// The core's Start for `o`: a player's run unless a measurement or an input script is given, with
// sound unless --audio 0, no gyro (the RG DS Plus has no motion sensor, standins.cpp). A RomFS
// file given with an absolute path goes as the core's packaged RomFS ("<file>:<offset>:<size>" with that file as the
// source, apk_romfs.h's exact shape: both numbers decimal, the core refuses any other by name); a
// name goes as the RomFS in `files` (the guest checks its numbers).
core::Start start(const Options& o, char* source, size_t source_size);

// The size each screen is rendered at with --native 1 (core::Start::screen_w, screen_h): the
// place it has on its panel of panel_w[i] x panel_h[i] (0 top, 1 bottom). The top takes the whole
// panel when a's lever has the panel bit (bit 3), else the largest 5:3 place; the bottom the
// largest 4:3 place (app/jni/blit.h). On the RG DS Plus's 1024x768 panels: 1024x768 for both with
// the ship lever, 1024x614 for the top without the panel bit. --render's sizes replace them.
void screens(core::Start* a, const Options& o, const uint32_t panel_w[2], const uint32_t panel_h[2]);

// Mesa's on-disk shader cache for this run (spike S44, docs/spikes/S44-texture-stall.md): on the
// RG DS Plus Panfrost compiles its AFBC staging blit inside glTexSubImage2D, 3-5 s on the render
// thread, whenever the cache lacks it; Mesa's default ($HOME/.cache) cannot be created under
// BananaOS. `env` is the value of MESA_SHADER_CACHE_DIR (nullptr or "" when unset): a set value
// wins and nothing is done (returns 0). Otherwise `<files>/mesa-cache` is created if missing (one
// level, `files` exists) and put in `dir`: returns 1, the caller sets the variable before the
// first EGL/GBM call. A directory that cannot be created returns 2 with one line in `note`; Mesa
// then runs without a disk cache.
int mesa_cache(const char* files, const char* env, char* dir, size_t dir_size, char* note,
               size_t note_size);

}  // namespace cli

#endif  // APP_LINUX_CLI_H
