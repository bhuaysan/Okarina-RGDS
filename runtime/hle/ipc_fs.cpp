// The file system service "fs:USER" and the files it opens (docs/overnight/026-mutex-recursion.md,
// 028-romfs-open.md, 029-romfs-read.md, 052-save-archive-read.md, 056-b-save-write.md).
// Command headers:
// docs/reference/Filesystem services - 3dbrew.html; request and reply of each command: its own
// saved page. Only the commands the game's own run has asked for are answered.
// HLE-STATUS [fs:USER] partial: RomFS read in place; SaveData as a host directory (D11), DeleteFile of a closed existing file; savestate: stored, the save files copied, an open one reopened by its name
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "handles.h"
#include "ipc.h"
#include "state.h"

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

// A save file is at most this large: SetSize beyond it stops. The game asks for 0x14DC
// (ledger A82); the archive's real quota is on no saved page.
constexpr uint64_t kSaveFileMax = 0x100000;

// The one path form the game sends to the save archive (OpenFile, DeleteFile): UTF16 (Filesystem
// services: PathType), "/" and a name of letters, digits, '_', '-' and '.' (not first), then the
// terminator, `size` bytes in all, descriptor "(size << 14) | 2". No guest path can leave the
// archive's directory. `name` (0x100 bytes) gets the ASCII name with its "/"; anything else
// stops, naming `what`.
void save_path_name(const char* what, uint32_t type, uint32_t size, uint32_t desc, uint32_t ptr,
                    char* name) {
  if (type != 4 || size < 6 || size > 0x200 || size % 2 != 0 || desc != ((size << 14) | 2) ||
      !guest_range_ok(ptr, size))
    hle_stop("%s path type %u size %u", what, unsigned(type), unsigned(size));
  const uint32_t chars = size / 2 - 1;
  for (uint32_t i = 0; i <= chars; ++i) {
    uint16_t c;
    memcpy(&c, reinterpret_cast<const char*>(ptr) + 2 * i, 2);   // may be unaligned
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
    const bool ok = i == chars ? c == 0 : i == 0 ? c == '/' : letter || (c == '.' && i > 1);
    if (!ok)
      hle_stop("%s path character %u of %u: 0x%04x", what, unsigned(i), unsigned(chars),
               unsigned(c));
    name[i] = char(c);
  }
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

namespace {

// `n` bytes at `at` of the level-3 image; false when they do not lie inside it.
bool romfs_pread(uint64_t at, void* to, size_t n) {
  if (at > g_romfs_size || n > g_romfs_size - at) return false;
  for (size_t done = 0; done < n;) {
    const ssize_t r = pread64(g_romfs_fd, static_cast<char*>(to) + done, n - done,
                              off64_t(g_romfs_offset + at + done));
    if (r <= 0) return false;
    done += size_t(r);
  }
  return true;
}

// One metadata entry of a table (docs/reference/RomFS - 3dbrew.html, "Directory Metadata
// Structure", "File Metadata Structure"): `words` words at `at` of the table, the last of them the
// name's length in bytes, the name (UTF-16) right after them. True when it lies inside the table
// and its name is the `n` ASCII characters at `name`.
bool romfs_entry(uint32_t table, uint32_t length, uint32_t at, uint32_t* w, uint32_t words,
                 const char* name, size_t n, bool* same) {
  const uint64_t head = uint64_t(words) * 4;
  if (at > length || head > length - at || !romfs_pread(uint64_t(table) + at, w, head))
    return false;
  const uint32_t bytes = w[words - 1];
  if (bytes > length - at - head) return false;
  *same = false;
  if (bytes != 2 * n) return true;
  uint16_t text[255];
  if (!romfs_pread(uint64_t(table) + at + head, text, bytes)) return false;
  for (size_t i = 0; i < n; ++i)
    if (text[i] != uint16_t(static_cast<unsigned char>(name[i]))) return true;
  *same = true;
  return true;
}

}  // namespace

bool fs_romfs_given() { return g_romfs_fd >= 0; }

bool fs_romfs_file(const char* path, uint64_t* offset, uint64_t* size, const char** why) {
  *why = "an \"@ romfs\" anchor needs --romfs";
  if (g_romfs_fd < 0) return false;
  static char text[320];
  snprintf(text, sizeof text, "the RomFS has no file %s with data", path);
  *why = text;
  // RomFS - 3dbrew.html, "Level 3 Header Format": words 3/4 the directory metadata table's offset
  // and length, 7/8 the file metadata table's, 9 the file data's offset. The root directory is
  // the directory table's first entry (offset 0, its parent "self if Root"); every unused link is
  // 0xFFFFFFFF.
  uint32_t h[10];
  if (*path != '/' || !romfs_pread(0, h, sizeof h)) return false;
  const uint32_t dirs = h[3], dirs_length = h[4], files = h[7], files_length = h[8];
  // Every entry is at least 0x18 bytes: more steps than that is a loop in the links.
  uint32_t steps = (dirs_length + files_length) / 0x18 + 1;
  uint32_t dir = 0;
  for (const char* p = path + 1;;) {
    const char* slash = strchr(p, '/');
    const size_t n = slash != nullptr ? size_t(slash - p) : strlen(p);
    // A directory: parent, next sibling, first child directory, first file, next in the hash
    // bucket, name length. A file: parent, next sibling, the u64 data offset (from the file data's
    // offset), the u64 data size, next in the hash bucket, name length.
    uint32_t d[6], f[8];
    bool same = false;
    if (n == 0 || n > 255 || !romfs_entry(dirs, dirs_length, dir, d, 6, "", 0, &same)) return false;
    uint32_t at = slash != nullptr ? d[2] : d[3];
    for (;; at = slash != nullptr ? d[1] : f[1]) {
      if (at == 0xFFFFFFFFu || steps-- == 0) return false;
      const bool ok = slash != nullptr ? romfs_entry(dirs, dirs_length, at, d, 6, p, n, &same)
                                       : romfs_entry(files, files_length, at, f, 8, p, n, &same);
      if (!ok) return false;
      if (same) break;
    }
    if (slash != nullptr) {
      dir = at;
      p = slash + 1;
      continue;
    }
    const uint64_t begin = uint64_t(h[9]) + (f[2] | uint64_t(f[3]) << 32);
    const uint64_t bytes = f[4] | uint64_t(f[5]) << 32;
    if (bytes == 0 || begin > g_romfs_size || bytes > g_romfs_size - begin) return false;
    *offset = begin;
    *size = bytes;
    return true;
  }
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
      file->b = 1u << 1;   // open flags 1, Read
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
    case 0x080D0144: {  // ControlArchive (docs/reference/FS_ControlArchive - 3dbrew.html)
      // Words: 1-2 the u64 archive handle, 3 action, 4 input size, 5 output size,
      // 6 "(inputSize << 4) | 0xA", 7 input, 8 "(outputSize << 4) | 0xC", 9 output. Answered:
      // what the game sends (ledger A82) - action 0 "Commits save data changes", input and
      // output "None". The game still passes one byte each, two bytes of its stack it neither
      // sets nor reads (0x002FC070-0x002FC0B8): sizes 1, and neither buffer is touched. Host
      // files are written through (D11), so there is nothing to commit. Reply: header, result.
      const uint64_t handle = cmd[1] | uint64_t(cmd[2]) << 32;
      if (!archive_open(handle))
        hle_stop("ControlArchive 0x%llx: not open", (unsigned long long)handle);
      if (cmd[3] != 0 || cmd[4] != 1 || cmd[5] != 1 || cmd[6] != 0x1A || cmd[8] != 0x1C)
        hle_stop("ControlArchive action %u input 0x%x output 0x%x", unsigned(cmd[3]),
                 unsigned(cmd[4]), unsigned(cmd[5]));
      cmd[0] = ipc_header(0x80D, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    case 0x080201C2: {  // OpenFile (docs/reference/FS_OpenFile - 3dbrew.html)
      // Words: 1 transaction, 2-3 the u64 archive handle, 4/5 path type/size (with the
      // terminator), 6 open flags, 7 attributes, 8 "(Size << 14) | 2", 9 the path. Answered:
      // what the game sends (ledgers A74, A82) - a UTF16 path (Filesystem services: PathType)
      // of one name in the archive's root, attributes 0, open flags (OpenFlags: bit 0 Read,
      // 1 Write, 2 Create) either 1 Read, or 6 Write|Create: the file is made, empty, when it
      // does not exist.
      const uint64_t archive = cmd[2] | uint64_t(cmd[3]) << 32;
      if (!archive_open(archive))
        hle_stop("OpenFile archive 0x%llx: not open", (unsigned long long)archive);
      const uint32_t flags = cmd[6];
      if ((flags != 1 && flags != 6) || cmd[7] != 0)
        hle_stop("OpenFile open flags 0x%x attributes 0x%x", unsigned(flags), unsigned(cmd[7]));
      char name[0x100];
      save_path_name("OpenFile", cmd[4], cmd[5], cmd[8], cmd[9], name);
      hid_input_open_seen(name);   // an "@ open" anchor of --input-script (round 113)
      char path[4400];
      snprintf(path, sizeof path, "%s/savedata%s", g_save_dir, name);
      // Never through a link, and never waiting for a writer of a FIFO: either is the host's,
      // not the game's, and stops below (review 102).
      const int mode = flags == 1 ? O_RDONLY : O_WRONLY | O_CREAT;
      const int fd = open(path, mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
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
      // Its name, "/" and the name, for a savestate: a load reopens the file by it (KObject::p,
      // freed by Close).
      char* kept = strdup(name);
      if (kept == nullptr) hle_stop("OpenFile: out of memory");
      KObject* file = object_new(ObjKind::session);
      file->a = kServiceFsFile;
      file->b = flags << 1;         // its open flags; bit 0 is set by Close
      file->c = uint32_t(fd) + 1;   // a save file; 0 is the RomFS image
      file->p = kept;
      // Reply (the page, Response): header, result, the moved-handle descriptor, the handle.
      cmd[0] = ipc_header(0x802, 1, 2);
      cmd[1] = 0;   // result
      cmd[2] = 0x10;
      cmd[3] = handle_open(file);
      return;
    }
    case 0x08040142: {  // DeleteFile (docs/reference/FS_DeleteFile - 3dbrew.html)
      // Words: 1 transaction, 2-3 the u64 archive handle, 4/5 path type/size, 6 "(Size << 14)
      // | 2", 7 the path; reply header and result. Answered: a file of the open SaveData
      // archive, by the path form OpenFile takes. The page names no errors and no game call
      // site settles one, so a file that does not exist, one that is still open as a file
      // session, or anything but a regular file stops; the host file is unlinked (D11).
      const uint64_t archive = cmd[2] | uint64_t(cmd[3]) << 32;
      if (!archive_open(archive))
        hle_stop("DeleteFile archive 0x%llx: not open", (unsigned long long)archive);
      char name[0x100];
      save_path_name("DeleteFile", cmd[4], cmd[5], cmd[6], cmd[7], name);
      for (const KObject* o = objects_first(); o != nullptr; o = o->live_next)
        if (o->kind == ObjKind::session && o->a == kServiceFsFile && o->c != 0 && (o->b & 1) == 0 &&
            strcmp(static_cast<const char*>(o->p), name) == 0)
          hle_stop("DeleteFile %s: still open as a file", name);
      char path[4400];
      snprintf(path, sizeof path, "%s/savedata%s", g_save_dir, name);
      struct stat64 st;
      if (lstat64(path, &st) != 0) {
        if (errno == ENOENT) hle_stop("DeleteFile %s: no such file", name);
        hle_stop("DeleteFile: cannot stat %s", path);
      }
      if (!S_ISREG(st.st_mode)) hle_stop("DeleteFile: %s is not a file", path);
      if (unlink(path) != 0) hle_stop("DeleteFile: cannot unlink %s", path);
      cmd[0] = ipc_header(0x804, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    default:
      hle_stop("service fs:USER command 0x%08x", unsigned(cmd[0]));
  }
}

// A file session: from OpenFileDirectly the RomFS level-3 image (KObject::c 0), from OpenFile a
// save file (KObject::c its host descriptor + 1). KObject::b: bit 0 is set once the game has
// sent Close (the handle itself goes with CloseHandle), bits 1-3 are the open flags. Read needs
// flag Read, SetSize and Write need flag Write; without it they stop (no saved page gives the
// result a console answers).
void fs_file_request(KObject* file, uint32_t* cmd) {
  if ((file->b & 1) != 0) hle_stop("file command 0x%08x after Close", unsigned(cmd[0]));
  const uint32_t flags = file->b >> 1;
  const bool write = cmd[0] == 0x08030102 || cmd[0] == 0x08050080;
  if ((cmd[0] == 0x080200C2 && (flags & 1) == 0) || (write && (flags & 2) == 0))
    hle_stop("file command 0x%08x on a file opened with flags 0x%x", unsigned(cmd[0]),
             unsigned(flags));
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
      // pread into a read-only page fails (EFAULT) and would stop as "gave no data" (review 058).
      if (!guest_range_writable(cmd[5], size))
        hle_stop("FSFile Read into 0x%08x, 0x%x bytes: read-only memory", unsigned(cmd[5]),
                 unsigned(size));
      char* to = reinterpret_cast<char*>(cmd[5]);
      // --capture's write tracking: the kernel writes the bytes, so no fault marks them (A217).
      capture_will_write(cmd[5], size);
      for (uint32_t done = 0; done < size;) {
        const ssize_t n = pread64(fd, to + done, size - done, off64_t(base + offset + done));
        if (n <= 0)
          hle_stop("FSFile Read: the %s gave no data at 0x%llx",
                   file->c != 0 ? "save file" : "RomFS file", (unsigned long long)(offset + done));
        done += uint32_t(n);
      }
      if (file->c == 0) hid_input_romfs_read_seen(offset, size);   // an "@ romfs" anchor (round 113)
      // Reply (the page, Response): header, result, "Total read data".
      cmd[0] = ipc_header(0x802, 2, 0);
      cmd[1] = 0;   // result
      cmd[2] = size;
      return;
    }
    case 0x08050080: {  // SetSize (docs/reference/FSFile_SetSize - 3dbrew.html)
      // Words 1-2 the u64 new size; reply header and result. Only a save file (a RomFS file is
      // opened Read only); bytes it adds read as zeros (ftruncate).
      const uint64_t size = cmd[1] | uint64_t(cmd[2]) << 32;
      if (size > kSaveFileMax)
        hle_stop("FSFile SetSize 0x%llx: above 0x%llx", (unsigned long long)size,
                 (unsigned long long)kSaveFileMax);
      if (ftruncate64(int(file->c - 1), off64_t(size)) != 0)
        hle_stop("FSFile SetSize: the save file cannot be resized");
      cmd[0] = ipc_header(0x805, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    case 0x08030102: {  // Write (docs/reference/FSFile_Write - 3dbrew.html)
      // Words 1-2 the u64 file offset, 3 the size, 4 WriteOption, 5 "(Size << 4) | 0xA" (a
      // buffer mapping the server reads, IPC), 6 the data. Answered: what the game sends (ledger
      // A82) - WriteOption 0x101, "Flush" and "Update Time Stamp" (Filesystem services,
      // WriteOption): the host write is made at once, and the host sets the time. A write that
      // does not lie inside the file as large as it is now stops: the game sets the size first,
      // and how the server answers one past the end is not on a saved page.
      const uint64_t offset = cmd[1] | uint64_t(cmd[2]) << 32;
      const uint32_t size = cmd[3];
      const int fd = int(file->c - 1);
      if (size > 0x0FFFFFFF || cmd[5] != ((size << 4) | 0xA))
        hle_stop("FSFile Write descriptor 0x%08x for 0x%x bytes", unsigned(cmd[5]), unsigned(size));
      if (cmd[4] != 0x101) hle_stop("FSFile Write option 0x%x", unsigned(cmd[4]));
      struct stat64 st;
      if (fstat64(fd, &st) != 0) hle_stop("FSFile Write: the save file cannot be read");
      const uint64_t total = uint64_t(st.st_size);
      if (offset > total || size > total - offset)
        hle_stop("FSFile Write 0x%x bytes at 0x%llx beyond the save file (0x%llx bytes)",
                 unsigned(size), (unsigned long long)offset, (unsigned long long)total);
      if (!guest_range_ok(cmd[6], size))
        hle_stop("FSFile Write from 0x%08x, 0x%x bytes: not guest memory", unsigned(cmd[6]),
                 unsigned(size));
      const char* from = reinterpret_cast<const char*>(cmd[6]);
      for (uint32_t done = 0; done < size;) {
        const ssize_t n = pwrite64(fd, from + done, size - done, off64_t(offset + done));
        if (n <= 0)
          hle_stop("FSFile Write: the save file took no data at 0x%llx",
                   (unsigned long long)(offset + done));
        done += uint32_t(n);
      }
      // Reply (the page, Response): header, result, "Total written data".
      cmd[0] = ipc_header(0x803, 2, 0);
      cmd[1] = 0;   // result
      cmd[2] = size;
      return;
    }
    case 0x08080000:  // Close (docs/reference/FSFile_Close - 3dbrew.html): header and result
      file->b |= 1;
      if (file->c != 0) close(int(file->c - 1));   // a save file's host descriptor
      free(file->p);
      file->p = nullptr;
      cmd[0] = ipc_header(0x808, 1, 0);
      cmd[1] = 0;   // result
      return;
    default:
      hle_stop("service fs:USER file command 0x%08x", unsigned(cmd[0]));
  }
}

// --- savestates (state.h, docs/savestate.md) -------------------------------------------------
// Stored: the open archives and the next archive handle; each open save file's name (its session
// is an OBJECT record: flags in b; its host descriptor is not stored). The save files themselves
// are copied into the state (<dir>/savedata/, state.cpp), and a load copies them into its own
// --save-dir, which must not hold any yet, and reopens every open save file by its name with its
// flags. The RomFS image is the loading run's own --romfs.
namespace {
// A name OpenFile admits (its loop above): "/" and 1 to 254 letters, digits, '_', '-' and '.'
// (not first).
bool name_ok(const char* name, size_t max) {
  const size_t n = strnlen(name, max);
  if (n < 2 || n >= max || n > 255 || name[0] != '/') return false;
  for (size_t i = 1; i < n; ++i) {
    const char c = name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
          c == '-' || (c == '.' && i > 1)))
      return false;
  }
  return true;
}
char g_fs_why[512];
}  // namespace

const char* fs_save_dir() { return g_save_dir; }

const char* fs_savedata_dir() {
  static char dir[4200];
  snprintf(dir, sizeof dir, "%s/savedata", g_save_dir);
  return dir;
}

bool fs_save_name_ok(const char* name) { return name_ok(name, 257); }

void fs_state_save(StateFs* s) {
  *s = StateFs{};
  for (uint32_t i = 0; i < 16; ++i) s->archives[i] = g_archives[i];
  s->archive_next = g_archive_next;
}

uint32_t fs_state_files(StateFsFile* out, uint32_t max) {
  uint32_t n = 0;
  for (const KObject* o = objects_first(); o != nullptr && n < max; o = o->live_next) {
    if (o->kind != ObjKind::session || o->a != kServiceFsFile || o->c == 0 || (o->b & 1) != 0) continue;
    StateFsFile& f = out[n++];
    f = StateFsFile{};
    f.object = o->index;
    snprintf(f.name, sizeof f.name, "%s", static_cast<const char*>(o->p));
  }
  return n;
}

const char* fs_state_check(const StateFs& s, const StateFsFile* files, uint32_t files_n,
                           const StateObject* objects, uint32_t n) {
  // Archive handles: OpenArchive hands out g_archive_next and counts up from 1, so every open
  // one is below the next, and none twice.
  bool ok = s.archive_next >= 1;
  for (uint32_t i = 0; ok && i < 16; ++i) {
    ok = s.archives[i] < s.archive_next;
    for (uint32_t j = 0; ok && j < i; ++j) ok = s.archives[i] == 0 || s.archives[i] != s.archives[j];
  }
  if (!ok) return "the fs:USER record is malformed";
  for (uint32_t k = 0; k < files_n; ++k) {
    const StateFsFile& f = files[k];
    const StateObject* o = f.object < n ? &objects[f.object] : nullptr;
    if (o == nullptr || o->kind != uint32_t(ObjKind::session) || o->a != kServiceFsFile || o->c == 0 ||
        (o->b & 1) != 0 || f.pad != 0 || !name_ok(f.name, sizeof f.name))
      return "an FSFILE record is malformed";
    for (uint32_t j = 0; j < k; ++j)
      if (files[j].object == f.object) return "an FSFILE record is malformed";
  }
  // Every file session as OpenFileDirectly (RomFS: c 0, Read) or OpenFile (c the descriptor + 1,
  // Read or Write|Create) makes it, bit 0 set by Close; an open save file has its FSFILE record.
  for (uint32_t i = 0; i < n; ++i) {
    const StateObject& o = objects[i];
    if (o.kind != uint32_t(ObjKind::session) || o.a != kServiceFsFile) continue;
    const uint32_t flags = o.b >> 1;
    bool named = false;
    for (uint32_t k = 0; k < files_n; ++k) named |= files[k].object == i;
    snprintf(g_fs_why, sizeof g_fs_why, "object %u is an fs:USER file no OpenFile could have left", unsigned(i));
    if ((flags != 1 && flags != 6) || (o.c == 0 && flags != 1) || (o.c != 0 && (o.b & 1) == 0 && !named))
      return g_fs_why;
    if (o.c == 0 && (o.b & 1) == 0 && !fs_romfs_given()) return "the state has the RomFS open: give --romfs";
  }
  return nullptr;
}

const char* fs_state_load(const StateFs& s, const StateFsFile* files, uint32_t files_n,
                          KObject* const* objects, uint32_t n) {
  for (uint32_t i = 0; i < 16; ++i) g_archives[i] = s.archives[i];
  g_archive_next = s.archive_next;
  // A closed save file keeps a c that is not 0 (it was a save file) and no descriptor.
  for (uint32_t i = 0; i < n; ++i) {
    KObject* o = objects[i];
    if (o->kind == ObjKind::session && o->a == kServiceFsFile && o->c != 0) o->c = 0xFFFFFFFFu;
  }
  for (uint32_t k = 0; k < files_n; ++k) {
    KObject* o = objects[files[k].object];
    char path[4400];
    snprintf(path, sizeof path, "%s/savedata%s", g_save_dir, files[k].name);
    const int mode = (o->b >> 1) == 1 ? O_RDONLY : O_WRONLY | O_CREAT;
    const int fd = open(path, mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
    struct stat64 st;
    if (fd < 0 || fstat64(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
      if (fd >= 0) close(fd);
      snprintf(g_fs_why, sizeof g_fs_why, "cannot reopen the save file %s", path);
      return g_fs_why;
    }
    o->c = uint32_t(fd) + 1;
    o->p = strdup(files[k].name);
    if (o->p == nullptr) return "out of memory";
  }
  return nullptr;
}
