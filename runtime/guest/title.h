// The titles the guest runs (ROADMAP item 145, D52): one row per decoded image, keyed by its hash.
// Every game address the guest patches, and the HLE's per-title answers, come from the row; the
// facts and how they were found: docs/spikes/S38-regions.md (its fact table and "Proposed
// table", made with `tools/region-match.py <us.elf> <other.elf> --facts`).
#ifndef RUNTIME_GUEST_TITLE_H
#define RUNTIME_GUEST_TITLE_H
#include <stdint.h>

struct TitleLanguage {
  char code[3];      // the player's language as Android names it (ISO 639-1), e.g. "fr"
  uint8_t value;     // cfg block 0x000A0002's byte for it
};

struct Title {
  const char* name;          // in messages, e.g. "USA Rev 1"
  const char* option;        // --title's name for the row
  uint64_t image_hash;       // state_image_hash() of the decoded image before apply_patches
  // Documentation and the import's check only; the guest never sees them (code.elf has neither).
  uint64_t program_id;       // exheader +0x200 (NCCH +0x118)
  const char* product_code;  // NCCH +0x150
  // runtime/guest/main.cpp poll_patch: the movie thread's `bhi` back-edge and its target.
  uint32_t poll_site, poll_resume;
  // main.cpp divider_patch (--lever 4): the frame start's and the present's `add ..., #2`.
  uint32_t divider_frame, divider_present;
  // main.cpp panel_patch (--lever 8): the camera's three `vstr s0, [r5, #20]`.
  uint32_t panel_sites[3];
  // main.cpp interp_patch (--lever 512): the main loop's `bl` to the frame's draw, and the word the
  // game counts the top screen's VBlanks in. 0, 0: not looked up for this title, the lever is refused.
  uint32_t draw_call, vblank_count;
  // main.cpp boots_patch (--boots): the player's `bl` that asks for the pressed button's item, and the
  // save block (runtime/hle/boots.cpp). 0, 0: not looked up for this title, the boots are not offered.
  uint32_t item_call, save_block;
  // runtime/hle/ipc_cfg.cpp: SecureInfoGetRegion's byte, and the language block's byte for each
  // language the game offers; any other language gets `language_default`.
  uint8_t cfg_region;
  TitleLanguage languages[5];
  uint8_t language_count;
  uint8_t language_default;
};

// The row whose image_hash is `hash`, or nullptr: an image not in the table has no row; nothing
// guesses one.
const Title* title_by_hash(uint64_t hash);
// The row --title names ("usa", "eur", "jpn"), or nullptr.
const Title* title_by_option(const char* option);
// The language block's byte for Android's language `code` (nullptr: none given) in `title`: the
// row's value for a language the game offers, else language_default (English; JPN: 0).
uint8_t title_language(const Title& title, const char* code);
// Whether `code` looks like a language as Android's Locale.getLanguage() gives it: 2 to 8
// letters a-z (ISO 639; BCP 47's language subtag is at most 8).
bool title_language_ok(const char* code);

#endif  // RUNTIME_GUEST_TITLE_H
