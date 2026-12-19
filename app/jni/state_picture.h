// The picture a savestate's slot shows in the in-game menu (menu.h paint_top): the top screen as it
// stood when the menu saved, made smaller and kept in the slot's directory as picture.ppm (the
// portable pixmap, "P6": a text header, then R, G, B bytes, the top row first, which any viewer
// opens). It is written into the state's <dir>.tmp beside renderer.bin (docs/savestate.md; by the
// guest, from the shared memory, or by the app), so the slot and its picture are replaced by one
// rename. Pure but for the file; tests/app/t_menu.cpp.
#ifndef APP_JNI_STATE_PICTURE_H
#define APP_JNI_STATE_PICTURE_H

#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include <vector>

namespace state_picture {

constexpr char kFile[] = "picture.ppm";
// The kept width at most. The menu shows it at 2/5 of the top screen's width: 480 pixels on the
// RG DDS's 1200, 409 on the RG DS Plus's 1024, 256 on the RG DS's 640, so it is never enlarged.
constexpr int kMaxWidth = 480;
constexpr int kMaxSide = 1024;  // a file that says more is refused

struct Picture {
  int w = 0, h = 0;
  std::vector<uint8_t> rgb;  // w x h pixels of 3 bytes, the top row first; empty: no picture
  bool empty() const { return rgb.empty(); }
  void clear() { w = h = 0, rgb = std::vector<uint8_t>(); }
};

// Draws an sw x sh image on dw x dh pixels: each shows the mean of the image's pixels under it,
// weighted by the area it covers of each. from(x, y) points at a pixel's R, G, B; to(x, y, r, g, b)
// takes one.
template <class From, class To>
void scale(int sw, int sh, int dw, int dh, From from, To to) {
  if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
  const float rx = float(sw) / float(dw), ry = float(sh) / float(dh);
  for (int y = 0; y < dh; ++y) {
    const float y0 = float(y) * ry, y1 = float(y + 1) * ry;
    for (int x = 0; x < dw; ++x) {
      const float x0 = float(x) * rx, x1 = float(x + 1) * rx;
      float sum[3] = {0, 0, 0}, area = 0;
      for (int j = int(y0); j < sh && float(j) < y1; ++j) {
        const float wy = (y1 < float(j + 1) ? y1 : float(j + 1)) - (y0 > float(j) ? y0 : float(j));
        for (int i = int(x0); i < sw && float(i) < x1; ++i) {
          const float wx = (x1 < float(i + 1) ? x1 : float(i + 1)) - (x0 > float(i) ? x0 : float(i));
          const uint8_t* p = from(i, j);
          for (int k = 0; k < 3; ++k) sum[k] += wx * wy * float(p[k]);
          area += wx * wy;
        }
      }
      if (area <= 0) area = 1;
      to(x, y, uint8_t(sum[0] / area + 0.5f), uint8_t(sum[1] / area + 0.5f),
         uint8_t(sum[2] / area + 0.5f));
    }
  }
}

// The picture of the part x, y, w x h of a surface read with glReadPixels: RGBA, `stride` pixels a
// row, the bottom row first, and (x, y) the part's bottom left corner (blit.h Place).
inline void make(const uint8_t* rgba, int stride, int x, int y, int w, int h, Picture* out) {
  out->clear();
  if (rgba == nullptr || w <= 0 || h <= 0) return;
  const int dw = w < kMaxWidth ? w : kMaxWidth;
  const int dh = int(long(h) * dw / w);
  if (dh <= 0 || dh > kMaxSide) return;
  out->w = dw, out->h = dh;
  out->rgb.resize(size_t(dw) * size_t(dh) * 3);
  uint8_t* to = out->rgb.data();
  scale(w, h, dw, dh,
        [&](int i, int j) { return rgba + (size_t(y + h - 1 - j) * size_t(stride) + size_t(x + i)) * 4; },
        [&](int, int, uint8_t r, uint8_t g, uint8_t b) { *to++ = r, *to++ = g, *to++ = b; });
}

inline bool put(FILE* f, const Picture& p) {
  return !p.empty() && fprintf(f, "P6\n%d %d\n255\n", p.w, p.h) > 0 &&
         fwrite(p.rgb.data(), 1, p.rgb.size(), f) == p.rgb.size();
}

// On the disk when it returns true: the state's rename follows.
inline bool write(const char* path, const Picture& p) {
  if (p.empty()) return false;
  FILE* f = fopen(path, "wb");
  if (f == nullptr) return false;
  bool ok = put(f, p);
  ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
  return (fclose(f) == 0) && ok;
}

// Reads what write() wrote; false (and *p empty) for anything else.
inline bool read(const char* path, Picture* p) {
  p->clear();
  FILE* f = fopen(path, "rb");
  if (f == nullptr) return false;
  int w = 0, h = 0, max = 0;
  bool ok = fscanf(f, "P6 %d %d %d", &w, &h, &max) == 3 && max == 255 && w > 0 && h > 0 &&
            w <= kMaxSide && h <= kMaxSide && fgetc(f) == '\n';
  if (ok) {
    p->rgb.resize(size_t(w) * size_t(h) * 3);
    ok = fread(p->rgb.data(), 1, p->rgb.size(), f) == p->rgb.size();
    p->w = w, p->h = h;
  }
  fclose(f);
  if (!ok) p->clear();
  return ok;
}

}  // namespace state_picture

#endif  // APP_JNI_STATE_PICTURE_H
