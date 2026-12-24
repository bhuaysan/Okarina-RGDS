// The table of runtime/guest/title.h. Each address is S38's (docs/spikes/S38-regions.md, "Question
// 1" and "Proposed table"; `tools/region-match.py <us.elf> <other.elf> --facts` prints them again):
// the three builds are one program whose code moved in bands, and every patch site holds the
// same word in all three, so main.cpp's expected words are not per title and stay a second check.
// Not in the table, because S38 found them the same in all three: the expected words, the
// addresses runtime/pica/replay/shaderlist.cpp reads (the same bytes at the same addresses), the
// data addresses and offsets the tools read.
// The draw call and VBlank counter also match in all three images. See
// docs/architecture/04-native-execution.md, "Picture-in-between lever".
// The image hashes are state_image_hash() of each decoded code.elf before apply_patches, printed by
// the guest's refusal of an image without a row ("... is not a known title").
// Languages (docs/reference/Config Savegame - 3dbrew.html, Languages): 0 JP, 1 EN, 2 FR, 3 DE,
// 4 IT, 5 ES. Regions (docs/reference/Nandrw_sys_SecureInfo_A - 3dbrew.html): 0 JPN, 1 USA,
// 2 EUR. Which languages each game turns into its own (S38, "Question 3", the caller
// sub_00419E18 of both requests): USA region 1 with EN, FR, ES; EUR region 2 with EN, FR, DE,
// IT, ES; JPN uses neither value, and is answered as a Japanese console would.
#include "title.h"

#include <string.h>

namespace {

constexpr Title kTitles[] = {
    {"USA Rev 1", "usa", 0xACF9F40C34ADA3EDull, 0x0004000000033500ull, "CTR-P-AQEE",
     0x00494BE4u, 0x004946D8u,
     0x0041AF74u, 0x003FD3C4u,
     {0x00478F30u, 0x00478FD8u, 0x0047905Cu},
     0x00416398u, 0x0054CC3Cu,
     0x0034D1F4u, 0x00587958u,
     1, {{"en", 1}, {"fr", 2}, {"es", 5}}, 3, 1},
    {"EUR", "eur", 0xECADE98A471CAFB9ull, 0x0004000000033600ull, "CTR-P-AQEP",
     0x00494C04u, 0x004946F8u,                       // +32
     0x0041AF98u, 0x003FD3C4u,                       // +36, the same
     {0x00478F50u, 0x00478FF8u, 0x0047907Cu},        // +32 each
     0x00416398u, 0x0054CC3Cu,
     0, 0,
     2, {{"en", 1}, {"fr", 2}, {"de", 3}, {"it", 4}, {"es", 5}}, 5, 1},
    {"JPN", "jpn", 0x7FC891F118D7AD33ull, 0x0004000000033400ull, "CTR-P-AQEJ",
     0x00494BBCu, 0x004946B0u,                       // -40
     0x0041AF4Cu, 0x003FD3C4u,                       // -40, the same
     {0x00478F08u, 0x00478FB0u, 0x00479034u},        // -40 each
     0x00416398u, 0x0054CC3Cu,
     0, 0,
     0, {}, 0, 0},
};

}  // namespace

const Title* title_by_hash(uint64_t hash) {
  for (const Title& t : kTitles)
    if (t.image_hash == hash) return &t;
  return nullptr;
}

const Title* title_by_option(const char* option) {
  for (const Title& t : kTitles)
    if (strcmp(t.option, option) == 0) return &t;
  return nullptr;
}

uint8_t title_language(const Title& title, const char* code) {
  for (unsigned i = 0; code != nullptr && i < title.language_count; ++i)
    if (strcmp(title.languages[i].code, code) == 0) return title.languages[i].value;
  return title.language_default;
}

bool title_language_ok(const char* code) {
  size_t n = 0;
  for (; code[n] != '\0'; ++n)
    if (code[n] < 'a' || code[n] > 'z' || n == 8) return false;
  return n >= 2;
}
