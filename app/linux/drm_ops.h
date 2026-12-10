// okarina-linux's DRM device (ROADMAP item 147, D63): the card opened, its connectors and CRTCs
// listed for kms::choose, a GBM device on it for EGL, and kms::Ops over libdrm and libgbm. Built
// only for the device (the host tests drive kms.cpp over a fake).
#ifndef APP_LINUX_DRM_OPS_H
#define APP_LINUX_DRM_OPS_H

#include <stddef.h>

#include "kms.h"

namespace kms {

struct Device;

// Opens `path` (/dev/dri/card0), its KMS resources and a GBM device on it; null with `err` naming
// what failed.
Device* device_open(const char* path, char* err, size_t err_size);
void device_close(Device* d);

const Connector* connectors(const Device* d, int* n);
const uint32_t* crtcs(const Device* d, int* n);
// The gbm_device, the native display of EGL_PLATFORM_GBM_KHR.
void* gbm(Device* d);
Ops ops(Device* d);

}  // namespace kms

#endif  // APP_LINUX_DRM_OPS_H
