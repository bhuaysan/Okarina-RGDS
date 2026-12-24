// The app's portable core (app.cpp) and what it asks of the platform it
// runs on. The core is the run: the render thread, the guest's start and end, saves and
// savestates, the end log and the end reason, the layout, the presents and their pacing; it
// includes no Android header (tests/app/run.sh compiles it with none on the include path). The
// platform - on Android the glue in app_android.cpp (JNI, the native windows, liblog, the
// display's frame timestamps) - defines the functions of namespace platform below and app_log
// (app_log.h), and calls the core's entry points (namespace core). The other platform services
// keep their own seams: the audio sink (audio.h), input (input.h), the gyroscope (motion.h).
#ifndef APP_JNI_APP_CORE_H
#define APP_JNI_APP_CORE_H

#include <EGL/egl.h>
#include <stdint.h>

namespace menu { enum Finger : int; }

namespace platform {

// --- The EGL display and the presents ------------------------------------------------------
// The EGL display the run's context and surfaces are made on (once per run, on the render
// thread): Android's default display; on Linux the display of the GBM device the panels' surfaces
// come from (EGL_PLATFORM_GBM_KHR).
EGLDisplay egl_display();
// Shows what was drawn to surface s of window i: eglSwapBuffers, and on a platform that scans
// the window's buffers out itself (Linux KMS) the page flip to the swapped buffer. On the render
// thread, on the core's present lock. False (logged by the platform when it is not EGL's) when
// the picture cannot be shown; the core logs eglGetError() and fails the present.
bool swap(int i, EGLDisplay display, EGLSurface s);

// --- The two windows: 0 the 3DS top screen, 1 the bottom screen ---------------------------
// Each is called on the core's present lock (g_present_mu: the render thread at its start, the
// core's pause() and resume()), never at the same time as another of them.

// Whether window i is there to make a surface on.
bool has_window(int i);
// A window surface on window i (which is there) for `config`; EGL_NO_SURFACE when none can be
// made (the core logs eglGetError()).
EGLSurface window_surface(int i, EGLDisplay display, EGLConfig config);
// Window i is released (nothing when it is not there); its surface was destroyed before.
void release_window(int i);

// --- The display's clock: when the presented pictures reach the display --------------------
// All on the render thread; times are CLOCK_MONOTONIC nanoseconds. A surface is one the core
// made with window_surface. The core paces and measures its presents on these (DisplayClock in
// app.cpp: the queue to a refresh, the MEASURE and LATE lines); a platform without them returns
// frames false and the presents are shown as soon as they are ready, uncounted.

// A picture's times, in the order the core reads them (late_cause, app.cpp).
enum Stamp : int {
  kRenderingComplete,       // the application's rendering to the surface completed
  kLatch,                   // the compositor chose the picture for its next composition
  kFirstCompositionStart,   // its first composition started
  kCompositionGpuFinished,  // that composition's GPU work finished (0: composed by the display)
  kDisplayPresentTime,      // it started to scan out to the display
  kLastCompositionStart,    // its last composition started
  kStamps
};
// A time not known: the picture was never shown / the event did not occur, or not yet.
constexpr int64_t kStampInvalid = -1, kStampPending = -2;

struct DisplayTimes {
  bool frames;        // per picture: next_frame, frame_times, frame_time_supported
  bool compositor;    // compositor_timing
  bool presentation;  // present_at
};
// Once per run, before the first surface is used, with the EGL display's extension string. May log.
DisplayTimes display_times(const char* egl_ext);
// Collection of the times on for surface s (a new surface: each once, before its first frame).
bool frame_times_on(EGLDisplay display, EGLSurface s);
// Whether surface s reports `name` (a time not supported is never asked for).
bool frame_time_supported(EGLDisplay display, EGLSurface s, Stamp name);
// The id of the next frame swapped on s.
bool next_frame(EGLDisplay display, EGLSurface s, uint64_t* id);
// n times of frame `id` of s into times[] (each a time, kStampInvalid or kStampPending); false
// when they cannot be read (the frame is past the platform's history).
bool frame_times(EGLDisplay display, EGLSurface s, uint64_t id, int n, const Stamp* names,
                 int64_t* times);
// The compositor's next deadline for a new picture, its interval (the refresh period) and its
// latency from composition to the display: v[0], v[1], v[2].
bool compositor_timing(EGLDisplay display, EGLSurface s, int64_t v[3]);
// The next swap on s is shown no earlier than `t`.
bool present_at(EGLDisplay display, EGLSurface s, int64_t t);

// --- What the in-game menu shows and sets (menu.h) -----------------------------------------
// All on the render thread. A platform that has none of it returns -1 and does nothing.
// The battery's charge in percent, or -1.
int battery();
// Whether the platform's start reads the menu's size of the top screen (menu.h, Settings::render).
bool chooses_size();

}  // namespace platform

namespace core {

// --- The core's entry points, all on the platform's UI thread (Main.java's, on Android) ------
// One run at a time, named by the number start() returns; an entry point given another number
// than the current run's does nothing (an activity a newer one replaced).

// What a run is started with: Main.java's intent extras and directories (docs: Main.java and
// app.cpp's Options). Strings are not kept past start().
struct Start {
  int top_display, bottom_display;  // the display ids, for the log
  const char *files, *libs;
  int frames, interval, warmup_s, measure_s, wait_ms, depthcheck, profile, audio, audio_hw;
  const char *image, *romfs, *save, *input, *fault;
  int quiet_ms, skip, counter_on, place, lever, native_res;
  int vulkan;  // Android: 0 GLES, 1 Vulkan with preparation, 2 live compilation only
  // With native_res 1: the size each screen (0 top, 1 bottom) is rendered at, as it stands on its
  // panel, width x height (targets.h screen_size). 0: the RG DS's 640x384 and 640x480. Android
  // gives the place each screen has on its window (app_android.cpp), okarina-linux the one on its
  // panel (cli.cpp panels).
  int screen_w[2], screen_h[2];
  // 1: a screen drawn larger than it is rendered shows each panel pixel as the mean of the image
  // pixels under it (blit.h, `reduce` 2), 0: the image pixel its centre falls in. Android gives 0.
  int smooth;
  // From this guest frame on, each panel's next picture is written once to <files>/shot-top.ppm
  // and shot-bottom.ppm, as the panel gets it. 0: none. Android gives 0.
  int shot;
  const char* state;
  int gyro, gyro_sens, gyro_invert;
  const char *apk_romfs, *source_dir, *shared_save, *game_romfs, *language;
  int stop_frame, pica_stop_frame;
  // Parts of a measured run's profile (profile 1 or 2) left out, ProfileOff bits (0: all of them).
  // Android gives 0; okarina-linux kProfileOffGpuTimer unless asked (cli.h).
  int profile_off;
  // 1: a new picture is queued as many refreshes after the one before it as the guest's VBlanks
  // between them, 0: at the cadence's fixed spacing (2; one refresh apart as with 1). Android gives 0 (its guest is
  // paced by the audio stream, D24), okarina-linux 1 (no sink yet: cli.cpp).
  int pace;
  // 1: the linked pairs of the shader cache's preload.keys are loaded before the guest starts
  // (preload_keys.h, fshader.h preload), 0: each when a draw first needs it. Android gives 0 (on
  // its Mali a binary loads in ~1 ms), okarina-linux 1 (cli.cpp: Panfrost's take 75-154 ms).
  int preload;
  // With preload: the pairs are loaded only while /proc/meminfo's MemAvailable is at least this
  // many MB (preload_keys.h preload_room), 0: every listed pair. Android gives 0, okarina-linux
  // cli.cpp's kPreloadReserveMb.
  int preload_reserve_mb;
  // 1: `files` lies on a disk whose writes can hold the writer up, so none of the run's threads
  // writes to it while the game runs: the boundary is shared memory without a file
  // (boundary.h create_in_memory), the guest's log and recording go through pipes (guest_file.h);
  // and the shader cache is read ahead (read_ahead.h), so that a draw does not wait for it.
  // 0: they are files in `files`, read when needed. Android gives 0, okarina-linux 1 (BananaOS's /data is an exFAT
  // card).
  int slow_files;
};

// The parts of a measured run's profile (Start::profile, 1 or 2) that Start::profile_off leaves
// out. The display's on-time counts, the WINDOW, LEDGER and MEASURE lines stay with every mask.
enum ProfileOff : int {
  kProfileOffGpuTimer = 1,  // the GpuTimer's TIME_ELAPSED queries per replayed frame
  kProfileOffStages = 2,    // the replay's stage times (profile::on; the WINDOW line's stages read 0)
  kProfileOffGuest = 4,     // the guest's own stage log (its --measure 100, guest.log)
  kProfileOffLate = 8,      // the LATE lines' bookkeeping: schedstat reads, the stages per interval
  kProfileOffClock = 16,    // the display clock's GPU completion, compositor and queue-phase times
  kProfileOffAll = 31,
};

// A run some activity still holds is ended ("a newer activity started a run") and released;
// called before the new run's windows are attached.
void end_older_run();
// Starts a run on the windows the platform has attached; its number, or 0 when it is refused
// (a string longer than its buffer: the windows are then released).
uint64_t start(const Start& a);
// R3: shows or hides the counter of new pictures a second (not in a measurement run).
void counter();
// The in-game menu (menu.h), for the platform's input thread (input_core.cpp).
// The menu key: opens the menu, or closes it when it is open. True when the menu is open after
// the call; false also when there is no picture to stand behind it yet (nothing opens).
bool menu_toggle();
// Whether the menu is open: the input then goes to menu_key, not to the game.
bool menu_showing();
// A key for the open menu (menu::Key); dropped when the menu is closed.
void menu_key(int key);
// The finger on the bottom screen while the menu is open, at (x, y) of its surface from the top
// left, lifted or cancelled. Dropped when the menu is closed.
void menu_touch(menu::Finger what, float x, float y);
// The newest line about a savestate once (nullptr: none since the last call, or another run).
// The text stays valid until the next call.
const char* note(uint64_t id);
// Whether run `id` goes on.
bool running(uint64_t id);
// How run `id` ended, a line for the player (nullptr while it goes on, or another run). The
// text stays valid until the next call.
const char* ended(uint64_t id);
// Whether run `id` has ended because the player chose "Quit game" in the menu: the platform then
// closes the game instead of showing how the run ended.
bool player_quit(uint64_t id);
// The screens left: the surfaces are destroyed and the windows released; the run waits.
void pause(uint64_t id);
// The screens are back: on the present lock, once the run is found paused, attach(ctx) gives
// the platform's new windows; the surfaces are made on them and the run goes on.
void resume(uint64_t id, void (*attach)(void* ctx), void* ctx);
// The activity ends: the run ends and everything it held is released.
// Returns a static warning if an in-game commit failed or was interrupted, otherwise null.
const char* stop(uint64_t id);

}  // namespace core

#endif  // APP_JNI_APP_CORE_H
