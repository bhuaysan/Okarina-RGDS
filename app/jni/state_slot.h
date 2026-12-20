// Read-only menu discovery. A guest save may still be between its two renames.
#ifndef APP_JNI_STATE_SLOT_H
#define APP_JNI_STATE_SLOT_H

#include <time.h>

#include "../../runtime/shared/state_dir.h"
#include "state_picture.h"

struct StateSlot {
  state_dir::Source source = state_dir::kMissing;
  ino_t inode = 0;
  time_t saved = 0;

  static StateSlot find(const char* states, int slot) {
    if (!states[0]) return {};
    char dir[1300];
    snprintf(dir, sizeof dir, "%s/slot%d", states, slot);
    struct stat st = {};
    const auto source = state_dir::find(dir, &st);
    return {source, st.st_ino, st.st_mtime};
  }

  void date(char* out, size_t size) const {
    struct tm tm;
    out[0] = '\0';
    if (source != state_dir::kMissing && localtime_r(&saved, &tm))
      strftime(out, size, "%m-%d %H:%M", &tm);
  }

  void preview(const char* states, int slot, state_picture::Picture* picture) const {
    picture->clear();
    if (source == state_dir::kMissing) return;
    char path[1300];
    snprintf(path, sizeof path, "%s/slot%d%s/%s", states, slot,
             source == state_dir::kBackup ? ".old" : "", state_picture::kFile);
    state_picture::read(path, picture);
  }
};

#endif
