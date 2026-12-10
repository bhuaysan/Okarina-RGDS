// okarina-linux's platform functions (app_core.h) but egl_display, which main.cpp keeps with the
// DRM device: the two windows on the panels' GBM surfaces, the presents by page flip and the
// display's clock from the flips' events (kms.h, "The display clock"). Apart from main.cpp so that
// the host tests run them over a fake device (tests/app/t_linux_clock.cpp).
#ifndef APP_LINUX_PLATFORM_LINUX_H
#define APP_LINUX_PLATFORM_LINUX_H

#include "kms.h"

namespace linux_platform {

// The panels' screens over `ops`, both windows there, held flips as `flip` (kms::Screens::open):
// before core::start.
void open(const kms::Ops& ops, const kms::Panel panels[2], int flip = kms::Screens::kFlipPaired);
// The screens, for the tests.
kms::Screens& screens();

}  // namespace linux_platform

#endif  // APP_LINUX_PLATFORM_LINUX_H
