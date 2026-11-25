// The file system service "fs:USER" and the files it opens (docs/overnight/026-mutex-recursion.md,
// 028-romfs-open.md). Command headers:
// docs/reference/Filesystem services - 3dbrew.html; request and reply of each command: its own
// saved page. Only the commands the game's own run has asked for are answered.
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"

namespace {

// The RomFS level-3 image: a byte range of the user's own container, read in place
// (PLAN.md §6.3). Set once from the --romfs argument; -1 while none was given.
int g_romfs_fd = -1;
uint64_t g_romfs_offset = 0;
uint64_t g_romfs_size = 0;
char g_romfs_spec[4096];

// One number of the --romfs argument, decimal or 0x-hex; the whole text, nothing after it.
bool parse_u64(const char* text, uint64_t* out) {
  if (*text == 0) return false;
  char* end = nullptr;
  *out = strtoull(text, &end, 0);
  return *end == 0;
}

}  // namespace

bool fs_romfs_set(const char* spec, const char** why) {
  // "<file>:<offset>:<size>", as `romtool romfs-range` prints it. The numbers follow the last
  // two colons, so the file name may contain colons of its own.
  *why = "expected <file>:<offset>:<size>";
  const size_t length = strlen(spec);
  if (length >= sizeof g_romfs_spec) return false;
  memcpy(g_romfs_spec, spec, length + 1);
  char* size_text = strrchr(g_romfs_spec, ':');
  if (size_text == nullptr) return false;
  *size_text++ = 0;
  char* offset_text = strrchr(g_romfs_spec, ':');
  if (offset_text == nullptr) return false;
  *offset_text++ = 0;
  uint64_t offset = 0, size = 0;
  if (g_romfs_spec[0] == 0 || !parse_u64(offset_text, &offset) || !parse_u64(size_text, &size) ||
      size == 0)
    return false;
  const int fd = open(g_romfs_spec, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    *why = "cannot open the file";
    return false;
  }
  struct stat64 st;
  if (fstat64(fd, &st) != 0 || offset > uint64_t(st.st_size) ||
      size > uint64_t(st.st_size) - offset) {
    close(fd);
    *why = "the range does not lie inside the file";
    return false;
  }
  g_romfs_fd = fd;
  g_romfs_offset = offset;
  g_romfs_size = size;
  return true;
}

void fs_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x08010002:  // Initialize (docs/reference/FS_Initialize - 3dbrew.html)
      // Request word 1 "Must be value 32 (ProcessId Header)": descriptor 0x20, "Let kernel set
      // value to calling process ProcessID" in word 2 (docs/reference/IPC - 3dbrew.html,
      // Handle Translation). The reply is the header and the result code (the page, Response).
      if (cmd[1] != 0x20) hle_stop("fs:USER Initialize word 1 0x%08x", unsigned(cmd[1]));
      cmd[0] = ipc_header(0x801, 1, 0);
      cmd[1] = 0;   // result
      return;
    case 0x08030204: {  // OpenFileDirectly (docs/reference/FS_OpenFileDirectly - 3dbrew.html)
      // Words: 1 transaction, 2 archive ID, 3/4 archive path type/size, 5/6 file path type/size,
      // 7 open flags, 8 attributes, 9/10 and 11/12 the two paths' descriptors and pointers.
      // Answered: what the game sends (ledger A47) - archive 0x3 SelfNCCH, an EMPTY archive
      // path, and a 0xC-byte BINARY file path of zeros, "the main CXI RomFS", which is the
      // level-3 image; open flags bit 0 Read only (Filesystem services: Archives, PathType,
      // RomFS, OpenFlags). Anything else stops.
      if (cmd[2] != 3) hle_stop("OpenFileDirectly archive 0x%08x", unsigned(cmd[2]));
      if (cmd[3] != 1 || cmd[4] != 1 || cmd[9] != ((1u << 14) | 0x802))
        hle_stop("OpenFileDirectly archive path type %u size %u", unsigned(cmd[3]),
                 unsigned(cmd[4]));
      if (cmd[5] != 2 || cmd[6] != 12 || cmd[11] != ((12u << 14) | 2) ||
          !guest_range_ok(cmd[12], 12))
        hle_stop("OpenFileDirectly file path type %u size %u", unsigned(cmd[5]), unsigned(cmd[6]));
      uint32_t path[3];
      memcpy(path, reinterpret_cast<const void*>(cmd[12]), sizeof path);   // may be unaligned
      if ((path[0] | path[1] | path[2]) != 0)
        hle_stop("OpenFileDirectly SelfNCCH file path %08x %08x %08x", unsigned(path[0]),
                 unsigned(path[1]), unsigned(path[2]));
      if (cmd[7] != 1 || cmd[8] != 0)
        hle_stop("OpenFileDirectly open flags 0x%08x attributes 0x%08x", unsigned(cmd[7]),
                 unsigned(cmd[8]));
      if (g_romfs_fd < 0) hle_stop("OpenFileDirectly RomFS: no --romfs was given");
      KObject* file = object_new(ObjKind::session);
      file->a = kServiceFsFile;
      // Reply (the page, Response): header, result, word 2, the file session handle. Word 2 is
      // the handle's translate descriptor, 0x10: moved (IPC, Handle Translation; ledger A48).
      cmd[0] = ipc_header(0x803, 1, 2);
      cmd[1] = 0;   // result
      cmd[2] = 0x10;
      cmd[3] = handle_open(file);
      return;
    }
    default:
      hle_stop("service fs:USER command 0x%08x", unsigned(cmd[0]));
  }
}

// A file OpenFileDirectly opened: the RomFS level-3 image. No file command is answered yet;
// each stops by name.
void fs_file_request(KObject* /*file*/, uint32_t* cmd) {
  hle_stop("service fs:USER file command 0x%08x", unsigned(cmd[0]));
}
