// The file system service "fs:USER" and the files it opens (docs/overnight/026-mutex-recursion.md,
// 028-romfs-open.md, 029-romfs-read.md). Command headers:
// docs/reference/Filesystem services - 3dbrew.html; request and reply of each command: its own
// saved page. Only the commands the game's own run has asked for are answered.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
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

// The save data, by the owner's rule D11: one host file per guest file under --save-dir, one
// subdirectory per archive. Archive 0x4 SaveData is "<save-dir>/savedata"; when it is missing,
// OpenArchive creates it: the game's first boot sees it formatted and empty (ledger A73).
char g_save_dir[4096] = "build/save";
// The u64 handles OpenArchive gave out and CloseArchive has not taken back; 0 is none.
uint64_t g_archives[16];
uint64_t g_archive_next = 1;

bool archive_open(uint64_t handle) {
  for (const uint64_t a : g_archives)
    if (handle != 0 && a == handle) return true;
  return false;
}

}  // namespace

bool fs_save_dir_set(const char* dir, const char** why) {
  // Any name the host takes; the directory and its archive subdirectories are made when the
  // game opens an archive.
  *why = "the directory name is empty or too long";
  const size_t length = strlen(dir);
  if (length == 0 || length >= sizeof g_save_dir) return false;
  memcpy(g_save_dir, dir, length + 1);
  return true;
}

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
    case 0x080C00C2: {  // OpenArchive (docs/reference/FS_OpenArchive - 3dbrew.html)
      // Words: 1 archive ID, 2 path type, 3 path size, 4 "(PathSize << 14) | 2", 5 the path.
      // Answered: what the game sends (ledger A73) - archive 0x4 SaveData with an EMPTY path
      // (Filesystem services: Archives, PathType); the path's bytes are not read. Anything
      // else stops.
      if (cmd[1] != 4) hle_stop("OpenArchive archive 0x%08x", unsigned(cmd[1]));
      if (cmd[2] != 1 || cmd[4] != ((cmd[3] << 14) | 2))
        hle_stop("OpenArchive SaveData path type %u size %u", unsigned(cmd[2]), unsigned(cmd[3]));
      char dir[4200];
      snprintf(dir, sizeof dir, "%s/savedata", g_save_dir);
      if ((mkdir(g_save_dir, 0755) != 0 && errno != EEXIST) ||
          (mkdir(dir, 0755) != 0 && errno != EEXIST))
        hle_stop("OpenArchive SaveData: cannot create %s", dir);
      uint32_t slot = 0;
      while (slot < 16 && g_archives[slot] != 0) ++slot;
      if (slot == 16) hle_stop("OpenArchive: 16 archives open");
      g_archives[slot] = g_archive_next++;
      // Reply (the page, Response): header, result, the u64 archive handle.
      cmd[0] = ipc_header(0x80C, 3, 0);
      cmd[1] = 0;   // result
      cmd[2] = uint32_t(g_archives[slot]);
      cmd[3] = uint32_t(g_archives[slot] >> 32);
      return;
    }
    case 0x080E0080: {  // CloseArchive (docs/reference/FS_CloseArchive - 3dbrew.html)
      // Words 1-2 the u64 archive handle; reply header and result. Host files are written
      // through, so there is nothing to flush. A handle that is not open stops.
      const uint64_t handle = cmd[1] | uint64_t(cmd[2]) << 32;
      if (!archive_open(handle))
        hle_stop("CloseArchive 0x%llx: not open", (unsigned long long)handle);
      for (uint64_t& a : g_archives)
        if (a == handle) a = 0;
      cmd[0] = ipc_header(0x80E, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    case 0x080201C2: {  // OpenFile (docs/reference/FS_OpenFile - 3dbrew.html)
      // Words: 1 transaction, 2-3 the u64 archive handle, 4/5 path type/size (with the
      // terminator), 6 open flags, 7 attributes, 8 "(Size << 14) | 2", 9 the path. Answered:
      // what the game sends (ledger A74) - a UTF16 path (Filesystem services: PathType) of
      // one name in the archive's root, open flags 1 Read (OpenFlags), attributes 0.
      const uint64_t archive = cmd[2] | uint64_t(cmd[3]) << 32;
      if (!archive_open(archive))
        hle_stop("OpenFile archive 0x%llx: not open", (unsigned long long)archive);
      if (cmd[6] != 1 || cmd[7] != 0)
        hle_stop("OpenFile open flags 0x%x attributes 0x%x", unsigned(cmd[6]), unsigned(cmd[7]));
      const uint32_t size = cmd[5];
      if (cmd[4] != 4 || size < 6 || size > 0x200 || size % 2 != 0 ||
          cmd[8] != ((size << 14) | 2) || !guest_range_ok(cmd[9], size))
        hle_stop("OpenFile path type %u size %u", unsigned(cmd[4]), unsigned(size));
      // "/" and a name of letters, digits, '_', '-' and '.' (not first), then the terminator:
      // no guest path can leave the archive's directory.
      char name[0x100];
      const uint32_t chars = size / 2 - 1;
      for (uint32_t i = 0; i <= chars; ++i) {
        uint16_t c;
        memcpy(&c, reinterpret_cast<const char*>(cmd[9]) + 2 * i, 2);   // may be unaligned
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '_' || c == '-';
        const bool ok = i == chars ? c == 0 : i == 0 ? c == '/' : letter || (c == '.' && i > 1);
        if (!ok)
          hle_stop("OpenFile path character %u of %u: 0x%04x", unsigned(i), unsigned(chars),
                   unsigned(c));
        name[i] = char(c);
      }
      char path[4400];
      snprintf(path, sizeof path, "%s/savedata%s", g_save_dir, name);
      const int fd = open(path, O_RDONLY | O_CLOEXEC);
      if (fd < 0) {
        if (errno != ENOENT) hle_stop("OpenFile: cannot open %s", path);
        // No such file: 0xC8804478, "Object doesn't exist / failed to open object(file)"
        // (docs/reference/Filesystem services PXI - 3dbrew.html, Errors; ledger A74).
        cmd[0] = ipc_header(0x802, 1, 0);
        cmd[1] = 0xC8804478;
        return;
      }
      struct stat64 st;
      if (fstat64(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        hle_stop("OpenFile: %s is not a file", path);
      }
      KObject* file = object_new(ObjKind::session);
      file->a = kServiceFsFile;
      file->c = uint32_t(fd) + 1;   // a save file; 0 is the RomFS image
      // Reply (the page, Response): header, result, the moved-handle descriptor, the handle.
      cmd[0] = ipc_header(0x802, 1, 2);
      cmd[1] = 0;   // result
      cmd[2] = 0x10;
      cmd[3] = handle_open(file);
      return;
    }
    default:
      hle_stop("service fs:USER command 0x%08x", unsigned(cmd[0]));
  }
}

// A file session: from OpenFileDirectly the RomFS level-3 image (KObject::c 0), from OpenFile a
// save file (KObject::c its host descriptor + 1). KObject::b is 1 once the game has sent
// Close; the handle itself goes with CloseHandle.
void fs_file_request(KObject* file, uint32_t* cmd) {
  if (file->b != 0) hle_stop("file command 0x%08x after Close", unsigned(cmd[0]));
  switch (cmd[0]) {
    case 0x080200C2: {  // Read (docs/reference/FSFile_Read - 3dbrew.html)
      // Words 1-2 the u64 file offset, 3 the size, 4 "(Size << 4) | 0xC" (a buffer mapping
      // the server writes, IPC, Buffer Mapping Translation), 5 the buffer.
      const uint64_t offset = cmd[1] | uint64_t(cmd[2]) << 32;
      const uint32_t size = cmd[3];
      if (size > 0x0FFFFFFF || cmd[4] != ((size << 4) | 0xC))
        hle_stop("FSFile Read descriptor 0x%08x for 0x%x bytes", unsigned(cmd[4]), unsigned(size));
      int fd = g_romfs_fd;
      uint64_t base = g_romfs_offset, total = g_romfs_size;
      struct stat64 st;
      if (file->c != 0) {   // a save file: all of it, as large as it is now
        fd = int(file->c - 1);
        base = 0;
        if (fstat64(fd, &st) != 0) hle_stop("FSFile Read: the save file cannot be read");
        total = uint64_t(st.st_size);
      }
      // How the server answers a read past the end is not on a saved page: that stops.
      if (offset > total || size > total - offset)
        hle_stop("FSFile Read 0x%x bytes at 0x%llx beyond the %s (0x%llx bytes)", unsigned(size),
                 (unsigned long long)offset, file->c != 0 ? "save file" : "RomFS image",
                 (unsigned long long)total);
      if (!guest_range_ok(cmd[5], size))
        hle_stop("FSFile Read into 0x%08x, 0x%x bytes: not guest memory", unsigned(cmd[5]),
                 unsigned(size));
      char* to = reinterpret_cast<char*>(cmd[5]);
      for (uint32_t done = 0; done < size;) {
        const ssize_t n = pread64(fd, to + done, size - done, off64_t(base + offset + done));
        if (n <= 0)
          hle_stop("FSFile Read: the %s gave no data at 0x%llx",
                   file->c != 0 ? "save file" : "RomFS file", (unsigned long long)(offset + done));
        done += uint32_t(n);
      }
      // Reply (the page, Response): header, result, "Total read data".
      cmd[0] = ipc_header(0x802, 2, 0);
      cmd[1] = 0;   // result
      cmd[2] = size;
      return;
    }
    case 0x08080000:  // Close (docs/reference/FSFile_Close - 3dbrew.html): header and result
      file->b = 1;
      if (file->c != 0) close(int(file->c - 1));   // a save file's host descriptor
      cmd[0] = ipc_header(0x808, 1, 0);
      cmd[1] = 0;   // result
      return;
    default:
      hle_stop("service fs:USER file command 0x%08x", unsigned(cmd[0]));
  }
}
