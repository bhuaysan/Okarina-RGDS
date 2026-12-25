// Plain text on a panel (text.h). The font is this project's own: each glyph drawn on a 5x7 grid
// for this file (two rows below it for the descenders of g j p q y , ;), rows top to bottom, bit 4
// the leftmost column.
#include "text.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace text {

namespace {

// Printable ASCII 0x20..0x7e, one glyph each.
constexpr uint8_t kFont[95][kGlyphH] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // ' '
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00},  // !
    {0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // "
    {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A, 0x00, 0x00},  // #
    {0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04, 0x00, 0x00},  // $
    {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03, 0x00, 0x00},  // %
    {0x08, 0x14, 0x14, 0x08, 0x15, 0x12, 0x0D, 0x00, 0x00},  // &
    {0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // '
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02, 0x00, 0x00},  // (
    {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08, 0x00, 0x00},  // )
    {0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00, 0x00, 0x00},  // *
    {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00, 0x00, 0x00},  // +
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08},  // ,
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00},  // -
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00},  // .
    {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10, 0x00, 0x00},  // /
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E, 0x00, 0x00},  // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00, 0x00},  // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F, 0x00, 0x00},  // 2
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E, 0x00, 0x00},  // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02, 0x00, 0x00},  // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E, 0x00, 0x00},  // 5
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E, 0x00, 0x00},  // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08, 0x00, 0x00},  // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E, 0x00, 0x00},  // 8
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C, 0x00, 0x00},  // 9
    {0x00, 0x00, 0x04, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00},  // :
    {0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x04, 0x04, 0x08},  // ;
    {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02, 0x00, 0x00},  // <
    {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00},  // =
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08, 0x00, 0x00},  // >
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04, 0x00, 0x00},  // ?
    {0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E, 0x00, 0x00},  // @
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x00, 0x00},  // A
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E, 0x00, 0x00},  // B
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E, 0x00, 0x00},  // C
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E, 0x00, 0x00},  // D
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F, 0x00, 0x00},  // E
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10, 0x00, 0x00},  // F
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F, 0x00, 0x00},  // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x00, 0x00},  // H
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00, 0x00},  // I
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C, 0x00, 0x00},  // J
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11, 0x00, 0x00},  // K
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F, 0x00, 0x00},  // L
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11, 0x00, 0x00},  // M
    {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x00, 0x00},  // N
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00, 0x00},  // O
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10, 0x00, 0x00},  // P
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D, 0x00, 0x00},  // Q
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11, 0x00, 0x00},  // R
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E, 0x00, 0x00},  // S
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x00},  // T
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00, 0x00},  // U
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04, 0x00, 0x00},  // V
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A, 0x00, 0x00},  // W
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11, 0x00, 0x00},  // X
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x00, 0x00},  // Y
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F, 0x00, 0x00},  // Z
    {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E, 0x00, 0x00},  // [
    {0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01, 0x00, 0x00},  // backslash
    {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E, 0x00, 0x00},  // ]
    {0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // ^
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00},  // _
    {0x08, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},  // `
    {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F, 0x00, 0x00},  // a
    {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E, 0x00, 0x00},  // b
    {0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E, 0x00, 0x00},  // c
    {0x01, 0x01, 0x0D, 0x13, 0x11, 0x11, 0x0F, 0x00, 0x00},  // d
    {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E, 0x00, 0x00},  // e
    {0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08, 0x00, 0x00},  // f
    {0x00, 0x00, 0x0F, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x0E},  // g
    {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11, 0x00, 0x00},  // h
    {0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E, 0x00, 0x00},  // i
    {0x02, 0x00, 0x06, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},  // j
    {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12, 0x00, 0x00},  // k
    {0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00, 0x00},  // l
    {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11, 0x00, 0x00},  // m
    {0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11, 0x00, 0x00},  // n
    {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E, 0x00, 0x00},  // o
    {0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x1E, 0x10, 0x10},  // p
    {0x00, 0x00, 0x0F, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x01},  // q
    {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10, 0x00, 0x00},  // r
    {0x00, 0x00, 0x0E, 0x10, 0x0E, 0x01, 0x1E, 0x00, 0x00},  // s
    {0x08, 0x08, 0x1C, 0x08, 0x08, 0x09, 0x06, 0x00, 0x00},  // t
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D, 0x00, 0x00},  // u
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04, 0x00, 0x00},  // v
    {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A, 0x00, 0x00},  // w
    {0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x00, 0x00},  // x
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x0E},  // y
    {0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F, 0x00, 0x00},  // z
    {0x02, 0x04, 0x04, 0x08, 0x04, 0x04, 0x02, 0x00, 0x00},  // {
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x00},  // |
    {0x08, 0x04, 0x04, 0x02, 0x04, 0x04, 0x08, 0x00, 0x00},  // }
    {0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00, 0x00, 0x00},  // ~
};

void put_glyph(const Canvas& c, int x0, int y0, unsigned char ch, int scale, uint32_t fg) {
  const uint8_t* g = glyph(ch);
  for (int r = 0; r < kGlyphH; ++r)
    for (int col = 0; col < kGlyphW; ++col) {
      if ((g[r] >> (kGlyphW - 1 - col) & 1) == 0) continue;
      for (int dy = 0; dy < scale; ++dy) {
        const int y = y0 + r * scale + dy;
        if (y < 0 || y >= c.height) continue;
        uint32_t* row = c.px + size_t(y) * size_t(c.stride);
        for (int dx = 0; dx < scale; ++dx) {
          const int x = x0 + col * scale + dx;
          if (x >= 0 && x < c.width) row[x] = fg;
        }
      }
    }
}

}  // namespace

const uint8_t* glyph(unsigned char c) {
  if (c < 0x20 || c > 0x7e) c = '?';
  return kFont[c - 0x20];
}

size_t normalise(const char* in, char* out, size_t out_size) {
  if (out_size == 0) return 0;
  size_t n = 0;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(in); *p != 0; ++p) {
    char ch;
    if (*p >= 0x80) {
      if ((*p & 0xC0) == 0x80) continue;  // a UTF-8 continuation byte: part of the '?' before
      ch = '?';
    } else if (*p == '\n') {
      ch = '\n';
    } else if (*p == '\t') {
      ch = ' ';
    } else if (*p < 0x20 || *p == 0x7f) {
      continue;
    } else {
      ch = char(*p);
    }
    if (n + 1 >= out_size) break;
    out[n++] = ch;
  }
  out[n] = '\0';
  return n;
}

int wrap(const char* t, int cols, char out[kMaxLines][kMaxCols + 1]) {
  if (cols < 1) cols = 1;
  if (cols > kMaxCols) cols = kMaxCols;
  int n = 0;
  const char* p = t;
  if (*p == '\0') return 0;
  while (n < kMaxLines) {
    // The paragraph [p, end).
    const char* end = strchr(p, '\n');
    if (end == nullptr) end = p + strlen(p);
    const char* q = p;
    do {
      size_t len = size_t(end - q);
      if (len > size_t(cols)) {
        // The last space within cols + 1 characters ends the line; none: the word is cut.
        size_t cut = size_t(cols);
        for (size_t k = size_t(cols); k > 0; --k)
          if (q[k] == ' ') {
            cut = k;
            break;
          }
        len = cut;
      }
      memcpy(out[n], q, len);
      out[n][len] = '\0';
      ++n;
      q += len;
      while (q < end && *q == ' ') ++q;
    } while (q < end && n < kMaxLines);
    if (*end == '\0') break;
    p = end + 1;
  }
  return n;
}

int draw(const Canvas& c, const char* t, int scale, int margin, uint32_t fg, uint32_t bg) {
  for (int y = 0; y < c.height; ++y) {
    uint32_t* row = c.px + size_t(y) * size_t(c.stride);
    for (int x = 0; x < c.width; ++x) row[x] = bg;
  }
  if (scale < 1) scale = 1;
  char norm[kMaxLines * (kMaxCols + 1)];
  char lines[kMaxLines][kMaxCols + 1];
  normalise(t, norm, sizeof norm);
  const int cols = (c.width - 2 * margin) / (kCellW * scale);
  const int rows = (c.height - 2 * margin + (kCellH - kGlyphH) * scale) / (kCellH * scale);
  if (cols < 1 || rows < 1) return 0;
  int n = wrap(norm, cols, lines);
  if (n > rows) {
    // The last line that fits says that more follows.
    n = rows;
    char* last = lines[n - 1];
    size_t len = strlen(last);
    if (len + 3 > size_t(cols)) len = cols >= 3 ? size_t(cols) - 3 : 0;
    memcpy(last + len, "...", 3);
    last[len + 3 > size_t(cols) ? size_t(cols) : len + 3] = '\0';
  }
  for (int i = 0; i < n; ++i)
    for (int k = 0; lines[i][k] != '\0'; ++k)
      put_glyph(c, margin + k * kCellW * scale, margin + i * kCellH * scale,
                static_cast<unsigned char>(lines[i][k]), scale, fg);
  return n;
}

const char* model(int width, int height, int other_width, int other_height) {
  // ASSUMPTION: the selected KMS modes are native. Revisit if a device scales
  // both displays to the other model's resolution.
  if (width != other_width || height != other_height) return "";
  if (width == 1024 && height == 768) return "RG DS Plus";
  if (width == 640 && height == 480) return "RG DS";
  return "";
}

void splash(const Canvas& c, const char* device, int64_t elapsed_ms) {
  constexpr uint32_t gold[] = {0xa16829, 0xc78529, 0xe6a739, 0xf8bf40,
                               0xf8d050, 0xffe580, 0xfff4ba, 0xfffde3};
  for (int y = 0; y < c.height; ++y)
    std::fill_n(c.px + size_t(y) * c.stride, c.width, 0x182030);

  // The small panel keeps whole glyphs by using fewer rows per triangle.
  const int unit = std::min(c.width / 4, c.height / 3);
  const int rows = std::max(1, unit / 13);
  const int cx = c.width / 2, cy = c.height / 2 - unit / 8;
  const double seconds = elapsed_ms / 1000.0;
  const double wave = sin(seconds * 1.04719755);
  const int bob = int(unit * wave / 48);
  const double sweep = (elapsed_ms % 6000) / 6000.0 * 6 - 2;
  for (int i = 0; i < 80; ++i) {
    const double u = fmod(i * 0.618034 + seconds / 15, 1.0);
    const int x = cx + int(unit * (1.4 * sin(i * 43.2) + .04 * sin(seconds + i)));
    const int y = cy + int(unit * (1.1 - 2.3 * u));
    const double glow = sin(u * 3.141593) * (.6 + .4 * sin(seconds * 2 + i));
    if (glow > .2) put_glyph(c, x, y, i % 7 ? '.' : '+', 1, gold[int(glow * 5)]);
  }
  for (int part = -1; part <= 1; ++part) {
    const int center = cx + part * rows * 7;
    const int top = cy - (part == 0 ? rows * 12 : 0) + bob;
    for (int r = 0; r < rows; ++r) {
      for (int j = -r; j <= r; ++j) {
        const int x = center + j * 7, y = top + r * 12;
        const double d = (x - cx + .53 * (y - cy)) / (13 * rows) - sweep;
        const int edge = r - abs(j);
        double tone = 4.8 - 2.5 * r / rows + .6 * sin(.045 * x + .021 * y + seconds);
        if (edge < 3) tone = j < 0 ? 6 : 1.8;
        if (r == rows - 2) tone = 1;
        if (!edge || r == rows - 1) tone = 5;
        const int k = std::clamp(int(tone + 5 * exp(-17 * d * d)), 0, 7);
        unsigned char ch = ":+*xX#%@"[k];
        if (r == rows - 1) ch = '=';
        if (!edge) ch = !r ? 'A' : j < 0 ? '/' : '\\';
        put_glyph(c, x - 2, y - 3, ch, 1, gold[k]);
      }
    }
  }

  auto label = [&](const char* word, int y, int scale, int pitch, uint32_t color) {
    const int n = int(strlen(word));
    for (int i = 0; i < n; ++i)
      put_glyph(c, cx + (2 * i - n + 1) * pitch / 2 - 5 * scale / 2,
                y - 7 * scale / 2, word[i], scale, color);
  };
  const int title_y = cy + unit * 9 / 8;
  const int scale = std::max(1, unit / 50);
  label("OKARINA", title_y, scale, 8 * scale, 0xf0f0e8);
  for (int side : {-1, 1}) {
    for (int i = 0; i < 9; ++i)
      put_glyph(c, cx + side * (33 + 2 * i) * scale - 2, title_y - 3,
                i ? '-' : '+', 1, gold[(8 - i) / 2]);
  }
  const int small = std::max(1, unit / 80);
  label(device, title_y + unit / 5, small, 7 * small, gold[4]);
}

namespace {
constexpr uint32_t kSteel = 0x74b4e1, kIce = 0xddf5ff;

void blade_cell(const Canvas& c, int x, int y, int col, int row, double end) {
  const int a = abs(row);
  char ch = 0;
  uint32_t color = 0;
  if (col < -21 && a <= (col < -26 ? 0 : 1)) {
    ch = col == -28 ? '<' : col == -22 ? '|' : '#';
    color = row < 0 ? 0xc2afef : 0x8471c7;
  } else if (col >= -21 && col < -4 && a <= 1) {
    ch = col % 2 == 0 ? '\\' : row < 0 ? '=' : row ? '_' : 'X';
    color = col % 2 == 0 ? 0xb29de5 : 0x6551bd;
  } else if (col >= -4 && col <= 0 && a <= 2) {
    ch = col == -4 ? '(' : '@';
    color = row < 0 ? 0xa897dc : 0x7965ba;
  } else if (col > 0) {
    const int h = col < 17 ? 2 : col < 21 ? 3 : col < 89 ? 4 :
                  col < 97 ? 3 : col < 102 ? 2 : col < 107 ? 1 : 0;
    if (a <= h) {
      ch = a == h ? '=' : a == h - 1 ? '%' : row == 0 ? '#' : 'x';
      if (a == h && col >= 17 && col < 22) ch = row < 0 ? '/' : '\\';
      if (a == h && col >= 89) ch = row < 0 ? '\\' : '/';
      if (col == 108) ch = '>';
      if (col <= end)
        color = end - col < 2 ? kIce : a == h ? 0xbce3ff :
                row < 0 ? 0x86c5ed : row == 0 ? kSteel : 0x4682b4;
      else
        color = a == h ? 0xc7d1e4 : a == h - 1 ? 0x919fb5 : 0x65738b;
    }
  }
  // The guard curls towards the point on both sides of the grip.
  constexpr int left[] = {0, 0, -3, -3, -4, -4, -4, -3, -2, 0, 2, 5, 8};
  constexpr int right[] = {0, 0, 5, 5, 4, 3, 7, 8, 8, 8, 8, 8, 8};
  if (a >= 2 && col >= left[a] && col <= right[a]) {
    const int d = col - left[a];
    ch = d == 0 || d == 3 ? (a < 7 ? '|' : row < 0 ? '/' : '\\') : '#';
    color = !d ? 0xa69bfb : d == 3 ? 0x9387e6 : col == right[a] ? 0x7662c4 : 0x5946a0;
  }
  if (col >= -2 && col <= 5 - 2 * a && a <= 2) {
    ch = col == 5 - 2 * a ? (row < 0 ? '\\' : '/') : '#';
    color = row < 0 ? 0xfff4ac : row ? 0xb6781a : 0xffc845;
  }
  if (ch) put_glyph(c, x - 2, y - 3, ch, 1, color);
}
}  // namespace

void sword(const Canvas& c, Progress progress, int64_t elapsed_ms, int finish_ms) {
  for (int y = 0; y < c.height; ++y)
    std::fill_n(c.px + size_t(y) * c.stride, c.width, 0x182030);
  const int w = c.width, h = c.height;
  const auto [stage, done, total] = progress;
  const double end = total ? 108.0 * std::min(done, total) / total : 0;
  const bool complete = total && done == total && finish_ms >= 0;
  const double time = elapsed_ms / 1000.0;
  auto label = [&](const char* s, int y, int size, uint32_t color) {
    const int scale = std::max(1, (size * h + 384) / 768);
    int x = (w - (int(strlen(s)) * kCellW - 1) * scale) / 2;
    for (; *s; ++s, x += kCellW * scale)
      put_glyph(c, x, y * h / 768 - 7 * scale / 2, *s, scale, color);
  };
  label("Preparing graphics", 146, 5, 0xf0f0e8);
  const char* phase = "Reading game materials";
  const char* unit = "";
  switch (stage) {
    case Stage::Materials: break;
    case Stage::Shaders: phase = "Compiling shaders"; unit = "entries"; break;
    case Stage::Pipelines: phase = "Building pipelines"; unit = "pipelines"; break;
    case Stage::Links: phase = "Linking shaders"; unit = "programs"; break;
    case Stage::Vertices: phase = "Loading vertex programs"; unit = "programs"; break;
  }
  label(phase, 207, 3, 0xb4c6de);
  char line[80];
  if (total) {
    snprintf(line, sizeof line, "%u%%", unsigned(uint64_t(done) * 100 / total));
    label(line, 569, 6, kSteel);
    snprintf(line, sizeof line, "%u / %u %s", done, total, unit);
    label(line, 626, 3, 0xf0f0e8);
  } else {
    label("Please wait", 595, 3, kSteel);
  }

  // Coordinates use the 1024x768 design grid. Sample fewer glyphs on the
  // smaller panel so adjacent characters never overwrite one another.
  auto px = [w](double x) { return int(x * w / 1024); };
  auto py = [h](double y) { return int(y * h / 768); };
  const int cols = std::clamp(px(911) / 6, 1, 136);
  const int rows = std::clamp(py(120) / 8, 1, 12);
  for (int i = 0; i <= cols; ++i)
    for (int j = -rows; j <= rows; ++j)
      blade_cell(c, px(56 + 912.0 * i / cols), py(389 + 120.0 * j / rows),
                 (136 * i + cols / 2) / cols - 28, int(round(12.0 * j / rows)), end);

  auto spark = [&](double x, double y, char ch, double strength) {
    constexpr uint32_t colors[] = {0x35546a, 0x497493, 0x639ed5, 0xbceaff, kIce};
    if (strength > .08)
      put_glyph(c, px(x) - 2, py(y) - 3, ch, 1, colors[std::min(4, int(strength * 5))]);
  };
  for (int i = 0; i < 94; ++i) {
    const double u = fmod(i * .618034 + time / (3.4 + 1.6 * sin(i * 17)), 1.0);
    const double x = 74 + 872 * fmod(i * .75487766, 1.0) + 12 * sin(i + u * 5);
    const int gap = x > 183 && x < 316 ? 122 : x < 184 ? 23 : 48;
    const double y = i % 2 ? 528 - (139 - gap) * u : 389 - gap - (139 - gap) * u;
    spark(x, y, i % 11 == 0 ? '*' : i % 4 ? '.' : '+',
          sin(3.141593 * u) * (.55 + .3 * sin(4 * time + i * 23)));
  }
  if (end > 0 && end < 108) {
    for (int i = 0; i < 28; ++i) {
      const double u = fmod(i * .381966 + time / (1.3 + .4 * cos(i)), 1.0);
      spark(244 + 6.7 * end - 61 * u + 13 * sin(i * 37 + u * 4),
            389 + (i % 2 ? 1 : -1) * (45 + u * (56 + 25 * sin(i * 7))),
            i % 5 ? '.' : '+', sin(3.141593 * u));
    }
  }
  if (!complete || finish_ms >= kFlashMs) return;
  const double t = double(finish_ms) / kFlashMs;
  // Add light to the existing pixels, preserving the lettering under the glow.
  const int radius = px(54);
  for (int dy = -radius; dy <= radius; ++dy) {
    const int y = py(389) + dy;
    if (y < 0 || y >= h) continue;
    for (int dx = -radius; dx <= radius; ++dx) {
      const int x = px(968) + dx;
      if (x < 0 || x >= w || !radius) continue;
      const double falloff = 1 - sqrt(dx * dx + dy * dy) / radius;
      if (falloff <= 0) continue;
      const double light = falloff * falloff * (1 - t) * (1 - t);
      uint32_t& pixel = c.px[size_t(y) * c.stride + x];
      auto add = [&](int shift, int amount) {
        return std::min(255u, ((pixel >> shift) & 255) + unsigned(amount * light)) << shift;
      };
      pixel = add(16, 170) | add(8, 234) | add(0, 255);
    }
  }
  for (int i = 0; i < 34; ++i) {
    const double angle = i * 2.39996, dx = cos(angle);
    const double r = t * (2 - t) * (46 + 80 * fmod(i * .75488, 1.0));
    spark(968 + r * dx * (dx > 0 ? .36 : 1), 389 + r * sin(angle) + 15 * t * t,
          i % 5 ? '.' : '*', 1 - t * t);
  }
  for (int i = -6; i <= 6; ++i) {
    const double glow = (1 - t) * (1 - t) * (1.5 - .16 * abs(i));
    spark(968 + i * 7, 389, i ? '-' : '*', glow);
    if (i) spark(968, 389 + i * 10, '|', glow);
  }
}

}  // namespace text
