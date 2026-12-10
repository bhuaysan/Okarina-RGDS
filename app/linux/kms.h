// The panels of okarina-linux (ROADMAP item 147, D63): which DRM connector shows which 3DS
// screen, on which CRTC and in which mode, and the presents to them by KMS page flips. The logic
// here sees the device only through Ops - on the device drm_ops.cpp over libdrm and libgbm, in
// the host tests a fake (tests/app/t_linux_kms.cpp) - so that the choice, the order of the mode
// set and the flips and every refusal run on the host.
//
// The present of one panel (Screens::present, after eglSwapBuffers on its GBM surface): the
// panel's last flip is waited for (its DRM event), the surface's new front buffer is locked and
// made a framebuffer, and that buffer is scanned out - by a mode set on the panel's first present
// (drmModeSetCrtc: "executed immediately"), then by a page flip, which "schedules your page-flip
// for the next vblank" (drmModePageFlip with DRM_MODE_PAGE_FLIP_EVENT; its event read by
// drmHandleEvent): `docs/reference/drm-kms.7 - libdrm.html` (Page-Flipping),
// `docs/reference/drmHandleEvent.3 - libdrm.html`. A buffer goes back to the
// surface once the flip that replaced it on the panel has completed: at most three of a surface's
// buffers are held - the one scanned out, the one queued, the one being drawn.
#ifndef APP_LINUX_KMS_H
#define APP_LINUX_KMS_H

#include <stddef.h>
#include <stdint.h>

namespace kms {

constexpr int kMaxModes = 32, kMaxCrtcs = 8, kMaxConnectors = 16;

struct Mode {
  uint32_t width, height, vrefresh;
  bool preferred;  // DRM_MODE_TYPE_PREFERRED
};

// A connector as the device lists it.
struct Connector {
  uint32_t id;
  // The connector type's name, '-', its type id ("DSI-1"): the kernel's sysfs name
  // /sys/class/drm/card0-DSI-1 without the card.
  char name[32];
  bool connected;
  int modes;
  Mode mode[kMaxModes];
  uint32_t possible_crtcs;  // bit k: the device's k-th CRTC (the union over its encoders)
  int current_crtc;         // the index of the CRTC it is driven by now, -1 none
};

// A panel and how it is driven: the connector (its index in the list and id), the mode (its index
// in the connector's list), the CRTC (its index and id).
struct Panel {
  int connector;
  uint32_t connector_id;
  int mode;
  uint32_t width, height, vrefresh;
  int crtc;
  uint32_t crtc_id;
  char name[32];
};

// "card0-DSI-1" -> "DSI-1": a name given as the kernel's sysfs name is taken without its card.
const char* strip_card(const char* name);

// The panels of the top (0) and the bottom (1) screen: the connectors named `names` (with or
// without "cardN-"), connected, each in its preferred mode (else its first), each on a CRTC of its
// own - the one that drives it now when it may, else the first free one it may use. False with
// `err` naming what is missing (a connector, a connection, a mode, a free CRTC).
bool choose(const Connector* c, int n, const uint32_t* crtc_ids, int ncrtc,
            const char* const names[2], Panel out[2], char* err, size_t err_size);

// The device: libdrm and libgbm on the device (drm_ops.cpp), a fake in the tests. `ctx` is passed
// back to each call. Results: 0 or a negative errno.
struct Ops {
  void* ctx;
  // A GBM surface of w x h in `format` (a DRM fourcc) for scan-out and rendering; null if none.
  void* (*surface_create)(void* ctx, uint32_t w, uint32_t h, uint32_t format);
  void (*surface_destroy)(void* ctx, void* surface);
  // The surface's buffer last swapped (gbm_surface_lock_front_buffer); null if none.
  void* (*lock_front)(void* ctx, void* surface);
  void (*release)(void* ctx, void* surface, void* bo);  // gbm_surface_release_buffer
  // A framebuffer for `bo` (made once per buffer, removed with it).
  int (*framebuffer)(void* ctx, void* bo, uint32_t* fb);
  // Scans out `fb` on the panel: its CRTC, its connector, its mode.
  int (*set_crtc)(void* ctx, const Panel& p, uint32_t fb);
  // Queues `fb` on the CRTC at its next vertical blank; when that flip has completed, an event
  // carries `data` back (wait_event calls Screens::flipped(data)).
  int (*page_flip)(void* ctx, uint32_t crtc_id, uint32_t fb, void* data);
  // Waits up to timeout_ms for the device's events and handles them: 1 handled, 0 none came.
  int (*wait_event)(void* ctx, int timeout_ms);
};

// The two panels' surfaces and presents. Not locked: the platform calls it on the core's present
// lock only (app_core.h: window_surface, swap, release_window).
class Screens {
 public:
  // A flip not completed within this is a display that has gone: the present fails by name.
  // ASSUMPTION: a queued flip completes at the panel's next vertical blank (about 17 ms at
  // 60 Hz); flips if a working panel's flip is reported late by more than this.
  static constexpr int kFlipTimeoutMs = 1000;

  void open(const Ops& ops, const Panel panels[2]);
  // Panel i's GBM surface in `format` (the EGL config's EGL_NATIVE_VISUAL_ID); null, logged,
  // when none can be made. Made once until release(i).
  void* surface(int i, uint32_t format);
  // Shows the buffer just swapped on panel i's surface; false, logged by name, when it cannot.
  bool present(int i);
  // Panel i's surface is gone (its EGL surface was destroyed): the flip in flight is waited for,
  // every buffer released, the surface destroyed; the next surface sets the mode again.
  void release(int i);
  // The event of a flip queued with `data`.
  static void flipped(void* data);

  // For the tests: how many buffers panel i holds (scanned out, queued), and its mode sets.
  int held(int i) const;
  int mode_sets(int i) const { return state_[i].mode_sets; }

 private:
  struct State {
    Screens* owner = nullptr;
    void* surface = nullptr;
    void* shown = nullptr;    // the buffer scanned out
    void* queued = nullptr;   // the buffer of the flip in flight
    bool mode_set = false;    // the CRTC scans out this surface's buffers
    int mode_sets = 0;
  };
  bool wait_flip(int i);
  Ops ops_ = {};
  Panel panel_[2] = {};
  State state_[2];
};

}  // namespace kms

#endif  // APP_LINUX_KMS_H
