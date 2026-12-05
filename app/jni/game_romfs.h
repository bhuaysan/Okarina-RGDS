// The imported game (ROADMAP item 144, D51; docs/builder.md "The second way"): the shell APK
// copies the player's RomFS into <files>/game/romfs.bin (romcore::import_romfs) and the guest
// reads it whole, "--romfs <files>/game/romfs.bin:0:<size>". Invariant: that path is exactly the
// app's own files directory (Main.java takes it from the system, getFilesDir()) plus
// "/game/romfs.bin", the offset is 0 and the size a plain decimal number above 0 - never a path
// an intent extra gives (plain_name() stays the rule for those). The image beside it is
// <files>/game/code.elf, made by app.cpp from the same directory.
#pragma once

#include <stdio.h>
#include <string.h>

#include "apk_romfs.h"

inline bool game_romfs_ok(const char* spec, const char* files) {
  if (spec == nullptr || files == nullptr || files[0] != '/') return false;
  char path[1200];
  if (size_t(snprintf(path, sizeof path, "%s/game/romfs.bin", files)) >= sizeof path) return false;
  return apk_romfs_ok(spec, path) && strncmp(spec + strlen(path), ":0:", 3) == 0;
}
