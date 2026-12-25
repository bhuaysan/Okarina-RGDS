// okarina-linux's text on a panel on the host (app/linux/text.cpp): the font (every printable
// ASCII glyph its own, not empty but the space, anything else '?'), the normalising of a player's
// text (UTF-8 as one '?', controls dropped), the wrap (at spaces, a long word cut, '\n' kept) and
// the drawing (cleared, the glyphs' pixels at their scale and margin, an overflow ending "...").
// Usage: t_linux_text; prints "PASS linux_text" last.
#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "text.h"

namespace {
int g_fail = 0;
void check(bool ok, const char* what) {
  if (!ok) {
    printf("FAIL %s\n", what);
    ++g_fail;
  }
}
constexpr uint32_t kFg = 0x00F0F0F0, kBg = 0x00101018;
}  // namespace

int main() {
  // The font.
  int same = 0, empty = 0;
  for (int a = 0x20; a <= 0x7e; ++a) {
    const uint8_t* ga = text::glyph(static_cast<unsigned char>(a));
    bool any = false;
    for (int r = 0; r < text::kGlyphH; ++r) {
      any = any || ga[r] != 0;
      if ((ga[r] & ~0x1Fu) != 0) ++same;  // a pixel outside the 5 columns
    }
    if (!any && a != ' ') ++empty;
    for (int b = a + 1; b <= 0x7e; ++b)
      if (memcmp(ga, text::glyph(static_cast<unsigned char>(b)), text::kGlyphH) == 0) ++same;
  }
  check(same == 0, "every printable glyph differs from every other and stays in 5 columns");
  check(empty == 0, "every printable glyph but the space has pixels");
  check(text::glyph(0x80) == text::glyph('?') && text::glyph(0x07) == text::glyph('?') &&
            text::glyph(0xff) == text::glyph('?'),
        "a byte outside printable ASCII draws as '?'");
  const uint8_t a_rows[9] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0, 0};
  check(memcmp(text::glyph('A'), a_rows, 9) == 0, "A's rows");
  check(text::glyph('g')[8] != 0 && text::glyph('y')[7] != 0 && text::glyph('a')[7] == 0 &&
            text::glyph('9')[7] == 0,
        "g and y descend below the line, a and 9 do not");

  // normalise.
  char n[64];
  text::normalise("Zelda \xc3\xa9t\xc3\xa9\tx\x01y\nz\x7f", n, sizeof n);
  check(strcmp(n, "Zelda ?t? xy\nz") == 0, "UTF-8 as one '?', a tab a space, controls dropped");
  text::normalise("abcdef", n, 4);
  check(strcmp(n, "abc") == 0, "normalise stops at the buffer");

  // wrap.
  static char l[text::kMaxLines][text::kMaxCols + 1];
  int k = text::wrap("hello world foo", 11, l);
  check(k == 2 && strcmp(l[0], "hello world") == 0 && strcmp(l[1], "foo") == 0, "wrap at a space");
  k = text::wrap("hello world foo", 10, l);
  check(k == 2 && strcmp(l[0], "hello") == 0 && strcmp(l[1], "world foo") == 0,
        "wrap at the last space that fits");
  k = text::wrap("/data/roms/3ds/a-very-long-name.cci", 10, l);
  check(k == 4 && strcmp(l[0], "/data/roms") == 0 && strcmp(l[3], "e.cci") == 0,
        "a word longer than a line is cut");
  k = text::wrap("a\n\nb c", 3, l);
  check(k == 3 && strcmp(l[0], "a") == 0 && strcmp(l[1], "") == 0 && strcmp(l[2], "b c") == 0,
        "'\\n' ends a line, an empty one kept");
  check(text::wrap("", 10, l) == 0, "an empty text has no line");
  static char many[2000];
  for (int i = 0; i < 100; ++i) memcpy(many + 2 * i, "x\n", 2);
  many[200] = '\0';
  check(text::wrap(many, 10, l) == text::kMaxLines, "at most kMaxLines lines");

  // draw: 'A' at scale 2, margin 3 on a 40 x 40 canvas.
  static uint32_t px[40 * 40];
  for (uint32_t& p : px) p = 0x12345678;
  text::Canvas c{px, 40, 40, 40};
  k = text::draw(c, "A", 2, 3, kFg, kBg);
  // A's row 0 is .###.: columns 1-3 lit, each 2 x 2 pixels from (3, 3).
  check(k == 1 && px[3 * 40 + 3] == kBg && px[3 * 40 + 5] == kFg && px[4 * 40 + 6] == kFg &&
            px[3 * 40 + 11] == kBg && px[3 * 40 + 9] == kFg && px[0] == kBg && px[39 * 40 + 39] == kBg,
        "a glyph's pixels at its scale and margin, the rest cleared");
  // Row 3 (y 3 + 6) is ##### : x 3..12 lit.
  check(px[9 * 40 + 3] == kFg && px[9 * 40 + 12] == kFg && px[9 * 40 + 13] == kBg, "A's bar");
  // An overflow: a 40 x 40 canvas at scale 1, margin 1 has 6 columns and 3 rows.
  k = text::draw(c, "aaa bbb ccc ddd", 1, 1, kFg, kBg);
  check(k == 3, "lines past the bottom are left out");
  // The third line ends in "..." : its last cell (column 5) holds '.', whose pixel is row 6, col 2.
  const int y = 1 + 2 * text::kCellH + 6, x = 1 + 5 * text::kCellW + 2;
  check(px[y * 40 + x] == kFg && px[(y - 6) * 40 + x] == kBg, "the last line drawn ends in ...");
  // A canvas too small for one glyph draws nothing (and clears).
  text::Canvas tiny{px, 4, 4, 40};
  check(text::draw(tiny, "A", 1, 0, kFg, kBg) == 0 && px[0] == kBg, "too small: nothing drawn");

  check(!strcmp(text::model(1024, 768, 1024, 768), "RG DS Plus"), "Plus panels");
  check(!strcmp(text::model(640, 480, 640, 480), "RG DS"), "RG DS panels");
  check(!*text::model(640, 480, 1024, 768) && !*text::model(800, 600, 800, 600),
        "unknown or mixed modes do not invent a model");
  static uint32_t first[1201 * 768], second[1201 * 768];
  for (int w : {640, 960, 1024}) {
    const int h = w * 3 / 4, pitch = w + 1;
    const char* name = w == 960 ? "RG DDS" : text::model(w, h, w, h);
    memset(first, 0, sizeof first);
    memset(second, 0, sizeof second);
    text::splash({first, w, h, pitch}, name, 0);
    text::splash({second, w, h, pitch}, name, 1700);
    const int footer = h * 4 / 5 * pitch;
    check(memcmp(first, second, footer * sizeof(*first)) != 0, "the emblem moves");
    check(!memcmp(first + footer, second + footer, (h * pitch - footer) * sizeof(*first)),
          "title and model stay still");
    text::splash({second, w, h, pitch}, "", 0);
    check(memcmp(first + footer, second + footer, (h * pitch - footer) * sizeof(*first)) != 0,
          "model is visible below the title");
    for (int row = 0; row < h; ++row)
      check(first[row * pitch + w] == 0, "splash leaves row padding alone");
  }

  for (int w : {640, 1024, 1200}) {
    const int h = w == 1200 ? 720 : w * 3 / 4, pitch = w + 1;
    const text::Canvas a{first, w, h, pitch}, b{second, w, h, pitch};
    memset(first, 0, sizeof first);
    memset(second, 0, sizeof second);
    const size_t bytes = size_t(h) * pitch * sizeof(*first);
    text::sword(a, {}, 0);
    text::sword(b, {}, 900);
    check(memcmp(first, second, bytes), "particles move without a total");
    const text::Progress half{text::Stage::Pipelines, 50, 100};
    const text::Progress full{text::Stage::Pipelines, 100, 100};
    text::sword(a, half, 900);
    text::sword(b, half, 900, 0);
    check(!memcmp(first, second, bytes), "no flash on an unfinished blade");
    auto steel = [&](int x) {
      for (int y = h / 2 - 4; y <= h / 2 + 10; ++y)
        for (int col = x; col < x + 20; ++col)
          if (first[y * pitch + col] == 0x74b4e1) return true;
      return false;
    };
    check(steel(w * 2 / 5) && !steel(w * 4 / 5), "steel blue fills from the grip");
    text::sword(a, full, 900, 0);
    text::sword(b, full, 900);
    check(steel(w * 4 / 5), "filled blade reaches the far end");
    const int tip = (389 * h / 768) * pitch + 968 * w / 1024;
    check(first[tip - 10] != second[tip - 10], "completion lights the tip");
    for (int row = 0; row < h; ++row)
      check(first[row * pitch + w] == 0, "sword leaves row padding alone");
    text::sword(a, full, 900, text::kFlashMs);
    check(!memcmp(first, second, bytes), "flash fades completely");
  }

  if (g_fail != 0) {
    printf("FAIL linux_text (%d)\n", g_fail);
    return 1;
  }
  printf("PASS linux_text\n");
  return 0;
}
