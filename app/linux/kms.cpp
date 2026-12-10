// okarina-linux's panels: the choice of connector, mode and CRTC per screen and the presents by
// mode set and page flip (kms.h).
#include "kms.h"

#include <stdio.h>
#include <string.h>

#include "app_log.h"

namespace kms {

const char* strip_card(const char* name) {
  if (strncmp(name, "card", 4) != 0) return name;
  const char* p = name + 4;
  if (*p < '0' || *p > '9') return name;
  while (*p >= '0' && *p <= '9') ++p;
  return *p == '-' ? p + 1 : name;
}

namespace {
const char* const kScreen[2] = {"top", "bottom"};

// The connectors' names, for an error that names one missing.
void list_names(const Connector* c, int n, char* out, size_t size) {
  size_t used = 0;
  out[0] = '\0';
  for (int k = 0; k < n && used < size; ++k) {
    const int w = snprintf(out + used, size - used, "%s%s", k == 0 ? "" : " ", c[k].name);
    if (w < 0) break;
    used += size_t(w);
  }
  if (n == 0) snprintf(out, size, "none");
}
}  // namespace

bool choose(const Connector* c, int n, const uint32_t* crtc_ids, int ncrtc,
            const char* const names[2], Panel out[2], char* err, size_t err_size) {
  uint32_t taken = 0;  // CRTCs given to a panel already
  for (int s = 0; s < 2; ++s) {
    const char* want = strip_card(names[s]);
    int k = 0;
    while (k < n && strcmp(c[k].name, want) != 0) ++k;
    if (k == n) {
      char all[256];
      list_names(c, n, all, sizeof all);
      snprintf(err, err_size, "kms: no connector %s for the %s screen (the device has: %s)", want,
               kScreen[s], all);
      return false;
    }
    if (s == 1 && k == out[0].connector) {
      snprintf(err, err_size, "kms: connector %s is named for both screens", want);
      return false;
    }
    if (!c[k].connected) {
      snprintf(err, err_size, "kms: connector %s (the %s screen) is not connected", want, kScreen[s]);
      return false;
    }
    if (c[k].modes <= 0) {
      snprintf(err, err_size, "kms: connector %s (the %s screen) lists no mode", want, kScreen[s]);
      return false;
    }
    int m = 0;
    for (int j = 0; j < c[k].modes; ++j)
      if (c[k].mode[j].preferred) {
        m = j;
        break;
      }
    // Its CRTC: the one driving it now if it may use it and it is free, else the first free one
    // its encoders can drive.
    int crtc = -1;
    const int cur = c[k].current_crtc;
    if (cur >= 0 && cur < ncrtc && (c[k].possible_crtcs >> cur & 1) != 0 && (taken >> cur & 1) == 0)
      crtc = cur;
    for (int j = 0; crtc < 0 && j < ncrtc && j < 32; ++j)
      if ((c[k].possible_crtcs >> j & 1) != 0 && (taken >> j & 1) == 0) crtc = j;
    if (crtc < 0) {
      snprintf(err, err_size, "kms: no free CRTC for connector %s (the %s screen; it may use mask 0x%x of %d)",
               want, kScreen[s], c[k].possible_crtcs, ncrtc);
      return false;
    }
    taken |= 1u << crtc;
    Panel& p = out[s];
    p.connector = k, p.connector_id = c[k].id, p.mode = m;
    p.width = c[k].mode[m].width, p.height = c[k].mode[m].height;
    p.vrefresh = c[k].mode[m].vrefresh;
    p.crtc = crtc, p.crtc_id = crtc_ids[crtc];
    snprintf(p.name, sizeof p.name, "%s", c[k].name);
  }
  return true;
}

void Screens::open(const Ops& ops, const Panel panels[2]) {
  ops_ = ops;
  for (int i = 0; i < 2; ++i) {
    panel_[i] = panels[i];
    state_[i] = State();
    state_[i].owner = this;
  }
}

void* Screens::surface(int i, uint32_t format) {
  State& st = state_[i];
  if (st.surface != nullptr) return st.surface;
  st.surface = ops_.surface_create(ops_.ctx, panel_[i].width, panel_[i].height, format);
  if (st.surface == nullptr)
    LOG("FAIL kms: no GBM surface %ux%u in format %c%c%c%c for %s (the %s screen)", panel_[i].width,
        panel_[i].height, char(format), char(format >> 8), char(format >> 16), char(format >> 24),
        panel_[i].name, kScreen[i]);
  return st.surface;
}

void Screens::flipped(void* data) {
  State* st = static_cast<State*>(data);
  if (st->queued == nullptr) return;  // ASSUMPTION: one event per queued flip; flips if never
  if (st->shown != nullptr) st->owner->ops_.release(st->owner->ops_.ctx, st->surface, st->shown);
  st->shown = st->queued;
  st->queued = nullptr;
}

bool Screens::wait_flip(int i) {
  State& st = state_[i];
  // Each call waits at most kFlipTimeoutMs; an event of the other panel ends a wait early, so the
  // whole wait is bounded by the count of events, not by time alone.
  for (int events = 0; st.queued != nullptr; ++events) {
    const int r = ops_.wait_event(ops_.ctx, kFlipTimeoutMs);
    if (r < 0) {
      LOG("FAIL kms: reading the DRM events failed (%s, the %s screen): %s", panel_[i].name,
          kScreen[i], strerror(-r));
      return false;
    }
    if (r == 0 || events >= 64) {
      LOG("FAIL kms: the page flip on %s (the %s screen) did not complete within %d ms",
          panel_[i].name, kScreen[i], kFlipTimeoutMs);
      return false;
    }
  }
  return true;
}

bool Screens::present(int i) {
  State& st = state_[i];
  if (st.surface == nullptr) return false;
  if (!wait_flip(i)) return false;
  void* bo = ops_.lock_front(ops_.ctx, st.surface);
  if (bo == nullptr) {
    LOG("FAIL kms: no front buffer on %s's surface after the swap", panel_[i].name);
    return false;
  }
  uint32_t fb = 0;
  if (const int r = ops_.framebuffer(ops_.ctx, bo, &fb); r != 0) {
    LOG("FAIL kms: no framebuffer for %s's buffer: %s", panel_[i].name, strerror(-r));
    ops_.release(ops_.ctx, st.surface, bo);
    return false;
  }
  if (!st.mode_set) {
    const Panel& p = panel_[i];
    if (const int r = ops_.set_crtc(ops_.ctx, p, fb); r != 0) {
      LOG("FAIL kms: setting %s (the %s screen) to %ux%u@%u on CRTC %u failed: %s%s", p.name,
          kScreen[i], p.width, p.height, p.vrefresh, p.crtc_id, strerror(-r),
          r == -13 ? " (another program holds the display: DRM master)" : "");
      ops_.release(ops_.ctx, st.surface, bo);
      return false;
    }
    LOG("kms: %s (the %s screen) %ux%u@%u on CRTC %u", p.name, kScreen[i], p.width, p.height,
        p.vrefresh, p.crtc_id);
    if (st.shown != nullptr) ops_.release(ops_.ctx, st.surface, st.shown);
    st.shown = bo;
    st.mode_set = true;
    ++st.mode_sets;
    return true;
  }
  if (const int r = ops_.page_flip(ops_.ctx, panel_[i].crtc_id, fb, &st); r != 0) {
    LOG("FAIL kms: the page flip on %s (the %s screen) was refused: %s", panel_[i].name,
        kScreen[i], strerror(-r));
    ops_.release(ops_.ctx, st.surface, bo);
    return false;
  }
  st.queued = bo;
  return true;
}

void Screens::release(int i) {
  State& st = state_[i];
  if (st.surface == nullptr) return;
  if (st.queued != nullptr && !wait_flip(i)) {
    // The flip never completed: its buffer is given back with the rest (the surface goes).
    ops_.release(ops_.ctx, st.surface, st.queued);
    st.queued = nullptr;
  }
  if (st.shown != nullptr) ops_.release(ops_.ctx, st.surface, st.shown);
  st.shown = nullptr;
  ops_.surface_destroy(ops_.ctx, st.surface);
  st.surface = nullptr;
  st.mode_set = false;
}

int Screens::held(int i) const {
  return (state_[i].shown != nullptr ? 1 : 0) + (state_[i].queued != nullptr ? 1 : 0);
}

}  // namespace kms
