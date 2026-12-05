// ctxb-decode: one RomFS `.ctxb` texture file to raw RGBA8, through the renderer's own decoder
// (pica::texture_decode), so the pixels are the ones the game's texture units sample.
//
//   ctxb-decode <in.ctxb> <out.rgba>
//
// Prints one line `<width> <height> <format name>` and writes width * height * 4 bytes R, G, B, A,
// rows in memory order (texture_decode's row 0 first). tools/extract-ui-assets.py turns that into
// a PNG. Exit 0 on success, 1 on a file it refuses (named on stderr), 2 on a usage or I/O error.
//
// The container, as measured on all 576 `.ctxb` files of the USA Rev 1 RomFS (offsets only):
//   +0x00 "ctxb"  +0x04 u32 file size  +0x08 u32 chunk count (1)  +0x10 u32 chunk offset (0x18)
//   +0x14 u32 texture data offset (0x48)
//   chunk: +0x00 "tex "  +0x04 u32 chunk size (0x30)  +0x08 u32 texture count (1)
//   entry (+0x0C): u32 data size, u32 flags, u16 width, u16 height, u16 GL format, u16 GL type,
//                  then 20 bytes that are zero in every file.
// ASSUMPTION: one chunk with one texture whose data runs from +0x14 to the end of the file, and a
// data size of exactly texture_bytes(); flips if a file has more chunks, textures or mip levels:
// the tool refuses such a file by name rather than guess.
//
// The (GL format, GL type) -> PICA format number map is the game's own: code.elf 0x30807c
// (called from the texture setup at 0x307f00..0x308220) compares the format against
// 0x1908/0x6752, 0x1907/0x6754, 0x190A/0x6758, 0x6700/0x6759, 0x1909/0x6757, 0x1906/0x6756,
// 0x675A, 0x675B and the type against 0x1401, 0x8034, 0x8033, 0x8363, 0x6760, 0x6761, and returns
// the numbers below; the numbers are gbatek's "3DS GPU Texture Format numbers" (texture.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "texture.h"

namespace {

uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint32_t u16(const uint8_t* p) { return p[0] | p[1] << 8; }

const char* const kNames[] = {"RGBA8", "RGB8", "RGBA5551", "RGB565", "RGBA4", "IA8",   "HILO8",
                              "I8",    "A8",   "IA4",      "I4",     "A4",    "ETC1", "ETC1A4"};

// The game's map at code.elf 0x30807c; -1 where it returns its fall-through 0 for a pair it does
// not list (we refuse those instead).
int pica_format(uint32_t fmt, uint32_t type) {
  const bool rgba = fmt == 0x1908 || fmt == 0x6752, rgb = fmt == 0x1907 || fmt == 0x6754;
  const bool la = fmt == 0x190A || fmt == 0x6758, hilo = fmt == 0x6700 || fmt == 0x6759;
  const bool l = fmt == 0x1909 || fmt == 0x6757, a = fmt == 0x1906 || fmt == 0x6756;
  if (rgba && type == 0x1401) return 0;
  if (rgba && type == 0x8034) return 2;
  if (rgba && type == 0x8033) return 4;
  if (rgb && type == 0x1401) return 1;
  if (rgb && type == 0x8363) return 3;
  if (la && type == 0x1401) return 5;
  if (la && type == 0x6760) return 9;
  if (hilo && type == 0x1401) return 6;
  if (l && type == 0x1401) return 7;
  if (l && type == 0x6761) return 10;
  if (a && type == 0x1401) return 8;
  if (a && type == 0x6761) return 11;
  if (fmt == 0x675A) return 12;
  if (fmt == 0x675B) return 13;
  return -1;
}

int refuse(const char* path, const char* why) {
  fprintf(stderr, "ctxb-decode: %s: %s\n", path, why);
  return 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: ctxb-decode <in.ctxb> <out.rgba>\n");
    return 2;
  }
  FILE* f = fopen(argv[1], "rb");
  if (!f) return perror(argv[1]), 2;
  fseek(f, 0, SEEK_END);
  const long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (len < 0x48) return fclose(f), refuse(argv[1], "shorter than a ctxb header");
  uint8_t* b = static_cast<uint8_t*>(malloc(size_t(len)));
  const bool read_ok = b && fread(b, 1, size_t(len), f) == size_t(len);
  fclose(f);
  if (!read_ok) return free(b), perror(argv[1]), 2;

  int rc = 0;
  const uint32_t chunk = u32(b + 0x10), data = u32(b + 0x14);
  const uint8_t* e = b + 0x18 + 0x0C;
  if (memcmp(b, "ctxb", 4) != 0) {
    rc = refuse(argv[1], "no ctxb magic");
  } else if (u32(b + 0x04) != uint32_t(len)) {
    rc = refuse(argv[1], "size field differs from the file size");
  } else if (u32(b + 0x08) != 1 || chunk != 0x18 || data != 0x48) {
    rc = refuse(argv[1], "not one chunk at 0x18 with data at 0x48");
  } else if (memcmp(b + 0x18, "tex ", 4) != 0 || u32(b + 0x20) != 1) {
    rc = refuse(argv[1], "chunk is not one `tex ` texture");
  } else {
    const uint32_t size = u32(e), w = u16(e + 8), h = u16(e + 10);
    const int format = pica_format(u16(e + 12), u16(e + 14));
    if (format < 0) {
      char why[96];
      snprintf(why, sizeof why, "GL format 0x%04x type 0x%04x not in the game's map",
               u16(e + 12), u16(e + 14));
      rc = refuse(argv[1], why);
    } else if (size != uint32_t(len) - data ||
               pica::texture_bytes(uint32_t(format), w, h) != size) {
      rc = refuse(argv[1], "data size is not one level of the stated size and format");
    } else {
      uint8_t* rgba = static_cast<uint8_t*>(malloc(size_t(w) * h * 4));
      const pica::TexResult r =
          rgba ? pica::texture_decode(uint32_t(format), w, h, b + data, size, rgba)
               : pica::TexResult::kNotHandled;
      if (r != pica::TexResult::kOk) {
        rc = refuse(argv[1], "the decoder refused the texture");
      } else {
        FILE* o = fopen(argv[2], "wb");
        if (!o || fwrite(rgba, 4, size_t(w) * h, o) != size_t(w) * h || fclose(o) != 0) {
          perror(argv[2]);
          rc = 2;
        } else {
          printf("%u %u %s\n", w, h, kNames[format]);
        }
      }
      free(rgba);
    }
  }
  free(b);
  return rc;
}
