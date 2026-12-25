// The self-extracting launcher carries this display separately from the player.
// It can explain a broken download before there is an installation on disk.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "app_log.h"
#include "message.h"

void app_log(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vfprintf(stderr, fmt, args);
  va_end(args);
  fputc('\n', stderr);
}

namespace {
// The producer closes the stream before the next dialog or the player takes KMS.
bool progress(kms::Device* device, kms::Panel* panels, const char* title, const char* hint,
              char* error, size_t size) {
  message::Board board;
  if (!message::board_open(device, panels, &board, error, size)) return false;
  message::board_draw(&board, panels, title, hint);
  char line[1024];
  while (fgets(line, sizeof line, stdin)) {
    int percent;
    if (sscanf(line, "import: %d %%", &percent) != 1 || percent < 0 || percent > 100) continue;
    char bar[21], text[512];
    for (int i = 0; i < 20; ++i) bar[i] = i < percent / 5 ? '#' : '-';
    bar[20] = 0;
    snprintf(text, sizeof text, "%s\n\n[%s] %d%%", title, bar, percent);
    message::board_draw(&board, panels, text, hint);
  }
  message::board_close(device, &board);
  return true;
}
}  // namespace

int main(int argc, char** argv) {
  const bool stream = argc == 4 && !strcmp(argv[1], "progress");
  uint32_t mask = 0, key = 0;
  if (!stream && (argc != 5 || !message::parse_keys(argv[1], &mask))) return 2;
  char error[512] = {};
  kms::Device* device = kms::device_open("/dev/dri/card0", error, sizeof error);
  if (!device) {
    LOG("%s", error);
    return 1;
  }
  int nc = 0, nr = 0;
  const auto* connectors = kms::connectors(device, &nc);
  const auto* crtcs = kms::crtcs(device, &nr);
  const char* names[] = {"DSI-2", "DSI-1"};
  kms::Panel panels[2];
  bool ok = kms::choose(connectors, nc, crtcs, nr, names, panels, error, sizeof error);
  if (ok && stream) {
    ok = progress(device, panels, argv[2], argv[3], error, sizeof error);
  } else if (ok) {
    const int timeout = !strcmp(argv[4], "auto") ? 2 : 600;
    ok = message::show(device, panels, argv[2], argv[3], mask, timeout,
                       "/dev/input", &key, error, sizeof error) >= 0;
    if (ok) puts(message::key_name(key));
  }
  kms::device_close(device);
  if (!ok) LOG("%s", error);
  return ok ? 0 : 1;
}
