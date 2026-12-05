// romtool's core for the app's import of the player's ROM (ROADMAP item 144, D51): the same
// checks as builder/oot3d_builder/rom.py and `romtool verif`, the RomFS's range and code.elf,
// without printing. Implemented in romtool.cpp; the app compiles that file with
// -DROMTOOL_NO_MAIN. No exceptions are thrown (the app builds with -fno-exceptions).
#pragma once

#include <cstdint>
#include <string>

namespace romcore {

// Why a ROM is refused. The names are rom.py's RomError kinds (the builder's window words each
// for the player), plus unreadable (the file cannot be opened) and stopped (the progress
// callback asked to stop).
enum class Kind { ok, unreadable, cut_short, not_card, no_game, foreign, encrypted, revision,
                  verif, stopped };

const char* kind_name(Kind k);

struct Check {
  Kind kind = Kind::ok;
  std::string detail;         // for a refusal: what failed, in romtool's words
  uint64_t romfs_offset = 0;  // for ok: the RomFS's level 3 in the file, as `romfs-range`
  uint64_t romfs_size = 0;    //   prints it (the guest's --romfs <file>:<offset>:<size>)
};

// Bytes hashed so far of `total` while the RomFS's hash tree is checked; return false to stop.
using ProgressFn = bool (*)(void* ctx, uint64_t done, uint64_t total);

// Refuses anything but a decrypted, intact CTR-P-AQEE Rev 1 card image, in rom.py's order
// (card, game partition, title, encryption, revision), then verif's hashes (exheader, ExeFS
// files, superblocks, the RomFS's whole hash tree).
Check check(const char* path, ProgressFn progress = nullptr, void* ctx = nullptr);

// <out_dir>/code.elf from the ROM's .code, as `romtool elf` writes it. False with *err set if
// the ROM has no readable .code or the file cannot be written.
bool write_code_elf(const char* path, const char* out_dir, std::string* err);

}  // namespace romcore
