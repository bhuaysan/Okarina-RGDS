// expect-stop: OpenFile open flags 0x3 attributes 0x0
// save-file: oot3ds save 056
#include "save_test.h"
void test_main(void) {   // Read|Write (3), never sent by the game (review 102 M5)
  static uint8_t path[32];
  const uint32_t fs = sv_session();
  sv_open_file(fs, sv_save_archive(fs), 3, 4, path, sv_utf16(path, 0, "/read.bin"));
  PASS("s_fs_save_open_rw");   // reaching this line is the failure
}
