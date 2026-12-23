// The PICA200 command processor: command-list parser, register file, handler table (pica.h).
#include "pica.h"

#include <stdio.h>
#include <string.h>

#include <type_traits>

#include "vsh.h"

namespace pica {
namespace {

// A handler runs after a write has been stored. It returns false when the write asks for
// something with no implementation: processing then stops, naming the id (D16).
using Handler = bool (*)(Gpu& gpu, uint32_t id, uint32_t param, uint32_t mask);

// Configuration and data-transfer registers, the 11 ids without a name on the page among them
// (D16, spike S12): stored, no effect. A data-transfer register (a FIFO such as
// GPUREG_VSH_FLOATUNIFORM_DATAi, the fog table's GPUREG_FOG_LUT_DATAi) keeps only its last value
// here until the card that implements the feature that reads it adds its handler (cards 066,
// 076 did).
bool store(Gpu&, uint32_t, uint32_t, uint32_t) { return true; }

// A register whose write starts an action, none of which has an implementation yet. It stops
// whatever the value and the mask: the pages give an idle value for most ("0 = idle") but not
// for all (GPUREG_RESTART_PRIMITIVE and GPUREG_CMDBUF_JUMPi act on any value, gbatek), and
// whether a mask-0 write still acts is on no page (ledger A88). The card that implements one
// settles both for it.
bool trigger(Gpu&, uint32_t, uint32_t, uint32_t) { return false; }

// GPUREG_VTX_FUNC (0x231): "Trigger (0 = idle, non-zero = clear post-vertex cache)" (3dbrew);
// "drawing seems to work without doing so" (gbatek). runtime/pica keeps no post-vertex cache: a
// draw fetches every vertex it uses, so a clear needs nothing done. Every write of the game in
// frames 0-1000 is 1 with mask 0xF, right after its DRAWELEMENTS; any other stops (A88, A129).
bool vtx_func(Gpu&, uint32_t, uint32_t param, uint32_t mask) { return mask == 0xF && param == 1; }

// GPUREG_GAS_ACCMAX_FEEDBACK (0x125): "Writing bits 0-15 while gas mode is selected in
// GPUREG_COLOR_OPERATION resets the maximum ... Writes made while another fragment operation
// mode is selected do not reset the maximum" (3dbrew). Gas mode is fragment operation mode 1,
// bits 0-1 of 0x100 (3dbrew, GPUREG_COLOR_OPERATION). In gas mode it stops, whatever the value
// and mask (A88); the mode is read as stored at the time of the write (ledger A105).
bool gas_accmax_feedback(Gpu& gpu, uint32_t, uint32_t, uint32_t) {
  return (gpu.reg(0x100) & 3) != 1;
}

// GPUREG_FINALIZE (0x010): "Trigger P3D Interrupt (0 = idle, non-zero = trigger) ... Writing to
// this register seems to signal the GPU to stop processing GPU commands from the current buffer;
// any command following a write to this register will be ignored. The value written to this
// register does not appear to matter, although 0x12345678 is the value typically written"
// (GPU_Internal Registers - 3dbrew.html). gbatek ("Finalize Interrupt registers") makes it the
// first of the GPUREG_IRQ_REQ bytes, which raise the interrupt when a byte equals its compare
// byte, and stop the list only with GPUREG_IRQ_AUTOSTOP set: the pages disagree on what a value
// of 0, a partial mask, or a command after it does. Every list of the game up to frame 1000 ends
// with one full-mask write of 0x12345678 and nothing after it (ledger A106). So a non-zero
// full-mask write ends the list (Gpu::submit), and any other write stops (A99).
bool finalize(Gpu&, uint32_t, uint32_t param, uint32_t mask) { return mask == 0xF && param != 0; }

// Modes of the shader stages that runtime/pica does not run: the geometry shader. Each stops
// when the write writes the byte that selects it ("Parameter masking"); the game never does
// (ledger A120). GPUREG_GEOSTAGE_CONFIG (0x229) bits 0-1 "Geometry shader in use (0 = not in
// use, 2 = in use)"; GPUREG_VSH_COM_MODE (0x244) bit 0 "Geometry shader configuration enabled";
// GPUREG_VSH_INPUTBUFFER_CONFIG (0x2B9) bits 8-15 "Use reserved geometry shader subdivision ...
// (always 0 for vertex shaders)" and bits 24-31 "Use geometry shader (0x8 = use, 0xA0 = don't
// use) (always 0xA0 for vertex shaders)" (all GPU_Internal Registers - 3dbrew.html).
bool geostage_config(Gpu&, uint32_t, uint32_t param, uint32_t mask) {
  return !(mask & 1) || (param & 3) == 0;
}
bool vsh_com_mode(Gpu&, uint32_t, uint32_t param, uint32_t mask) {
  return !(mask & 1) || (param & 1) == 0;
}
bool vsh_inputbuffer_config(Gpu&, uint32_t, uint32_t param, uint32_t mask) {
  return (!(mask & 2) || (param & 0xFF00) == 0) && (!(mask & 8) || (param >> 24) == 0xA0);
}

// GPUREG_FLAT_SHADING (0x058): bit 0 "Flat shading (0 = disabled, 1 = enabled)"; "when flat shading
// is enabled, the vertex color (including alpha) of the last vertex of each triangle is used for
// the whole triangle"; "bit 8 has no known effect" (GPU_Internal Registers - 3dbrew.html). The
// draws interpolate every output, so a write that leaves bit 0 set stops by name (D16).
// The register as stored is read, so a masked write that keeps an earlier bit stops too.
bool flat_shading(Gpu& gpu, uint32_t id, uint32_t, uint32_t) { return (gpu.reg(id) & 1) == 0; }

// GPUREG_RASTER_PIXEL_MASK (0x060): bits 8-9 "Raster pixel mask mode ... 0 All pixels", the other
// values restrict rasterization to some pixels of each 2x2 block; bit 0 "Unknown" (same page). The
// draws rasterize every pixel, so a write that leaves a mode other than 0 stops by name (D16).
// Bit 0 alone does not restrict rasterization.
bool raster_pixel_mask(Gpu& gpu, uint32_t id, uint32_t, uint32_t) {
  return (gpu.reg(id) >> 8 & 3) == 0;
}

// The registers whose write starts an action, with the saved page that says so:
//   0x010        GPUREG_FINALIZE (above);
//   0x011-0x01F  GPUREG_IRQ_REQ, whose bytes trigger the P3D interrupt; 0x010 is the first
//                (3DS GPU - gbatek.html, "Finalize Interrupt registers");
//   0x063        GPUREG_EARLYDEPTH_CLEAR, "Trigger (0 = idle, 1 = clear)" (3dbrew);
//   0x22E        GPUREG_DRAWARRAYS, "Trigger" (3dbrew);
//   0x23C, 0x23D GPUREG_CMDBUF_JUMP0/1, "Trigger (... execute command buffer)" (3dbrew);
//   0x070-0x07F, 0x0FE-0x0FF, 0x127-0x12F, 0x1E0-0x1FF, 0x240-0x241, 0x246-0x249, 0x24B-0x24F,
//                0x258-0x25D, 0x260-0x27F, the ids gbatek lists as mirrors of
//                GPUREG_RESTART_PRIMITIVE ("Unused Registers that Mirror to
//                GPUREG_RESTART_PRIMITIVE"), which the game never writes;
//   0x28F        GPUREG_GSH_CODETRANSFER_END, "Signal transfer end" (3dbrew), and 0x2EF,
//                GPUREG_VSH2_CODETRANSFER_END (gbatek).
// Plus the fog table's transfer registers 0x0E6 and 0x0E8-0x0EF (card 076, below), 0x110 and
// 0x111 without a renderer (below), 0x125 in gas mode, 0x233-0x235 in immediate mode, the geometry-shader modes and the
// vertex shader's transfer registers (above, below), and what the draw's handlers stop at (card
// 068-b, below): GPUREG_DRAWELEMENTS (0x22F), GPUREG_VTX_FUNC (0x231, above),
// GPUREG_FIXEDATTRIB_INDEX and _DATAi (0x232-0x235), GPUREG_RESTART_PRIMITIVE (0x25F), each with
// any value or mask the game does not send. GPUREG_VSH_CODETRANSFER_END (0x2BF) is
// store(): runtime/pica runs the code memory as it stands at a draw, so the end of a transfer
// needs nothing done (ledger A117). Every other id is store(),
// GPUREG_TEXUNIT_CONFIG (0x080) among them: its bit 16 is "Clear texture cache (0 = don't clear,
// 1 = clear)" (3dbrew), "(0=No change, 1=Clear) (W)" (gbatek), and a write that sets it needs
// nothing done here: a draw reads its textures from the memory as it is at that draw (A111),
// which is what the hardware reads after a clear. The replay's cache of decoded textures (card
// 074-b) needs no clear either: every write to the memory a texture was decoded from drops it
// (A153). A write whose mask lacks bit 2 does not write bit 16 at all ("Parameter masking"), so
// it clears nothing; here the outcome is the same (ledger A110).
constexpr uint32_t kFinalize = 0x010;
struct Range {
  uint16_t first, last;
};
constexpr Range kTriggers[] = {
    {0x011, 0x01F}, {0x063, 0x063}, {0x070, 0x07F}, {0x0FE, 0x0FF}, {0x127, 0x12F},
    {0x1E0, 0x1FF}, {0x22E, 0x22E}, {0x23C, 0x23D}, {0x240, 0x241}, {0x246, 0x249},
    {0x24B, 0x24F}, {0x258, 0x25D}, {0x260, 0x27F}, {0x28F, 0x28F}, {0x2EF, 0x2EF},
};

struct Table {
  Handler h[kNumRegs];
};
constexpr Table make_table() {
  Table t{};
  for (uint32_t id = 0; id < kNumRegs; ++id) t.h[id] = store;
  for (const Range& r : kTriggers)
    for (uint32_t id = r.first; id <= r.last; ++id) t.h[id] = trigger;
  t.h[kFinalize] = finalize;
  t.h[0x058] = flat_shading;
  t.h[0x060] = raster_pixel_mask;
  t.h[0x125] = gas_accmax_feedback;
  t.h[0x110] = t.h[0x111] = framebuffer_cache;
  t.h[0x22F] = draw_elements;
  t.h[0x231] = vtx_func;
  t.h[0x232] = fixedattrib_index;
  for (uint32_t id = 0x233; id <= 0x235; ++id) t.h[id] = fixedattrib_data;
  t.h[0x25F] = restart_primitive;
  t.h[0x0E6] = fog_lut;
  for (uint32_t id = 0x0E8; id <= 0x0EF; ++id) t.h[id] = fog_lut;
  t.h[0x1C5] = lighting_lut;
  for (uint32_t id = 0x1C8; id <= 0x1CF; ++id) t.h[id] = lighting_lut;
  t.h[0x229] = geostage_config;
  t.h[0x244] = vsh_com_mode;
  t.h[0x2B9] = vsh_inputbuffer_config;
  for (uint32_t id = 0x2C0; id <= 0x2DD; ++id)
    if (id != 0x2C9 && id != 0x2CA && id != 0x2D4) t.h[id] = vsh_transfer;
  return t;
}
constexpr Table kHandlers = make_table();

// For each id, how many ids in a row from it on are only stored (store() above): 0 for an id with
// a handler of its own.
struct Runs {
  uint16_t n[kNumRegs + 1];
};
constexpr Runs make_runs() {
  Runs r{};
  for (uint32_t id = kNumRegs; id-- > 0;)
    r.n[id] = kHandlers.h[id] == store ? uint16_t(r.n[id + 1] + 1) : uint16_t(0);
  return r;
}
constexpr Runs kStored = make_runs();

// Register names, GPUREG_ prefix dropped, nullptr where the page lists none. Generated from
// docs/reference/GPU_Internal Registers - 3dbrew.html by tools/gen-pica-names.py.
constexpr const char* kNames[kNumRegs] = {
#include "pica_names.inc"
};

// "Parameter masking": header bit 16 + i set means byte i of the parameter is written.
constexpr uint32_t byte_mask(uint32_t mask) {
  return ((mask & 1) ? 0x000000FFu : 0) | ((mask & 2) ? 0x0000FF00u : 0) |
         ((mask & 4) ? 0x00FF0000u : 0) | ((mask & 8) ? 0xFF000000u : 0);
}

}  // namespace

// The vertex shader's transfer registers (GPU_Internal Registers - 3dbrew.html, "Shader
// registers"; gbatek "Shader 1 (Vertex Shader)"). Each INDEX register sets where its DATA
// registers write next; each DATA id of a group (DATA0-7) is the same FIFO (gbatek "Aliases"):
//   0x2C0 FLOATUNIFORM_INDEX: bits 0-7 the uniform (0-95 = c0-c95), bit 31 the mode (0 =
//         float1.7.16, 1 = float1.8.23). 0x2C1-0x2C8 DATA: "after each time a 4-component
//         uniform register is successfully set, the target register index is incremented";
//         float32 is four words, "each the float32 value of the uniform register's 4
//         components, in the reverse order": W, Z, Y, X. float24 is three words laid out as
//         GPUREG_FIXEDATTRIB_DATAi's: the first W in bits 8-31 and Z's bits 16-23 in 0-7, the
//         second Z's bits 0-15 in 16-31 and Y's bits 8-23 in 0-15, the third Y's bits 0-7 in
//         24-31 and X in 0-23. 3dbrew's "ZZWWWWWW", "YYYYZZZZ", "XXXXXXYY" is that word's bytes
//         in memory order; gbatek: "uh, reverse of GPUREG_FIXEDATTRIB_DATA ??". The game's own
//         values decide both orders (ledger A131, which settles A118's order and A128's uniform
//         layout).
//   0x2CB CODETRANSFER_INDEX, 0x2D5 OPDESCS_INDEX: bits 0-11 the offset. 0x2CC-0x2D3, 0x2D6-0x2DD
//         DATA: "writes the provided value ... at the offset ... The offset in question is
//         incremented after each write".
// What no page settles stops, naming the id (ledger A119): a mask other than 0xF, set bits
// outside an INDEX register's fields, a DATA write before its INDEX register was ever written,
// a write past the end of its memory (A118), and a new uniform index while a uniform is only
// partly written. The game does none of these in frames 0-1000.
bool vsh_transfer(Gpu& g, uint32_t id, uint32_t param, uint32_t mask) {
  if (mask != 0xF) return false;
  ShaderMemory& m = g.vsh_;
  if (id == 0x2C0) {
    if ((param & 0x7FFFFF00) != 0 || g.pending_n_ != 0) return false;
    g.float_at_ = param & 0xFF;
    g.float32_ = (param >> 31) != 0;
    return true;
  }
  if (id <= 0x2C8) {
    if (g.written(0x2C0) == 0 || g.float_at_ >= kFloatUniforms) return false;
    g.pending_[g.pending_n_++] = param;
    if (g.pending_n_ < (g.float32_ ? 4u : 3u)) return true;
    const uint32_t* p = g.pending_;
    float* decoded = g.vsh_floats_[g.float_at_];
    FloatUniform& f = m.f[g.float_at_++];
    if (g.float32_) {
      f = {p[3], p[2], p[1], p[0], true};
    } else {
      f = {p[2] & 0xFFFFFF, (p[1] & 0xFFFF) << 8 | p[2] >> 24, (p[0] & 0xFF) << 16 | p[1] >> 16,
           p[0] >> 8, false};
    }
    // Decoded here, once per write (Gpu::vsh_floats()), not on every draw: on the
    // host replay of the sword route's heavy stretch (frames 13900-14299) decoding all 384
    // components per draw in vsh_config() was an eighth of the draws' CPU (perf), and the game
    // writes a few uniforms between draws.
    const uint32_t w[4] = {f.x, f.y, f.z, f.w};
    for (uint32_t c = 0; c < 4; ++c) {
      if (f.f32)
        memcpy(&decoded[c], &w[c], 4);
      else
        decoded[c] = f24(w[c]);
    }
    g.pending_n_ = 0;
    return true;
  }
  if (id == 0x2CB || id == 0x2D5) {
    if ((param & ~0xFFFu) != 0) return false;
    (id == 0x2CB ? g.code_at_ : g.opdesc_at_) = param;
    return true;
  }
  if (id <= 0x2D3) {
    if (g.written(0x2CB) == 0 || g.code_at_ >= kShaderCodeWords) return false;
    m.code[g.code_at_++] = param;
    g.vsh_hashed_ = false;
    return true;
  }
  if (g.written(0x2D5) == 0 || g.opdesc_at_ >= kShaderOpdescs) return false;
  m.opdesc[g.opdesc_at_++] = param;
  g.vsh_hashed_ = false;
  return true;
}

// GPUREG_FRAMEBUFFER_INVALIDATE (0x110) and GPUREG_FRAMEBUFFER_FLUSH (0x111): bit 0 "Trigger (0 =
// idle, 1 = invalidate)", "(0 = idle, 1 = flush)", bits 1-31 "0x0". "Writing 1 to this register
// flushes the framebuffer cache to memory"; the invalidate "does not flush the cache" (GPU_Internal
// Registers - 3dbrew.html). The renderer holds the buffers and does both. Every write of the game
// in frames 0-1000 is 1 with mask 0xF (ledger A123); any other value or mask stops (A88), and so
// does any write without a renderer.
bool framebuffer_cache(Gpu& g, uint32_t id, uint32_t param, uint32_t mask) {
  if (mask != 0xF || param != 1 || g.renderer_ == nullptr) return false;
  uint32_t stop = id;
  if (id == 0x111 ? g.renderer_->flush(g, &stop) : g.renderer_->invalidate(g, &stop)) return true;
  g.stop_at(stop);
  return false;
}

// GPUREG_FOG_LUT_INDEX (0x0E6) and GPUREG_FOG_LUT_DATA0-7 (0x0E8-0x0EF), card 076: the index
// "is used to set what index to write to with GPUREG_FOG_LUT_DATAi", bits 0-15 (3dbrew), 0-6
// "(0..7Fh)" (gbatek); the DATA registers "behave as a FIFO queue. Each write to these registers
// writes the provided value to the fog look-up table, starting at the index selected" (3dbrew),
// and "the index is incremented on FOG_LUT_DATA writes" (gbatek); an entry is bits 0-23 of "128
// elements" (both pages). What no page settles stops, naming the id (ledger A160): a mask other
// than 0xF, an index past 127, a DATA write before any INDEX write or past the table's end
// (whether the index wraps is on no page), a DATA value with bits 24-31 set. The game writes
// INDEX 0, then 128 DATA0 words, mask 0xF, every time (frames 0-1000: 20,762 times).
bool fog_lut(Gpu& g, uint32_t id, uint32_t param, uint32_t mask) {
  if (mask != 0xF) return false;
  if (id == 0x0E6) {
    if (param >= kFogEntries) return false;
    g.fog_at_ = param;
    return true;
  }
  if (g.fog_at_ >= kFogEntries || (param >> 24) != 0) return false;
  if (!g.fog_set_[g.fog_at_]) {
    g.fog_set_[g.fog_at_] = true;
    ++g.fog_written_;
  }
  g.fog_lut_[g.fog_at_++] = param;
  return true;
}

// GPUREG_LIGHTING_LUT_INDEX (0x1C5): bits 0-7 "Starting index", 8-12 "Look-up table" (3dbrew;
// gbatek the same, "for reading/writing via GPUREG_LIGHTING_LUT_DATA(i)"); it "controls which LUT
// and what offset into it the GPUREG_LIGHTING_LUT_DATAi register writes to" (3dbrew). The table
// numbers the page lists are 0-1, 3-6, 8-23; the game also writes table 2 (frame 0), so every
// table 0-23 is stored, listed or not; what a table means is its reader's (lighting.h). GPUREG_LIGHTING_LUT_DATA0-7 (0x1C8-0x1CF):
// "Lighting LUT data is written here", bits 0-23 an entry; "The index in bit0-7 is auto-incremented
// when writing (or reading) LUT_DATA registers; there is no carry-out to table number in bit8-12"
// (gbatek): entry 255 is followed by entry 0 of the same table. The eight DATA ids are one port
// ("GPUREG_LIGHTING_LUT_DATA(0..7)"), as the fog table's are. What no page settles stops, naming
// the id: a mask other than 0xF, an INDEX bit outside 0-12 or a table past 23, a DATA write before
// any INDEX write, a DATA value with bits 24-31 set. The game writes INDEX (mask 0xF), then 256
// DATA words (mask 0xF), every time: 7 tables at frame 0 of the 100 % save's file list run and
// table 0 again 1274 times in frames 905-1267.
bool lighting_lut(Gpu& g, uint32_t id, uint32_t param, uint32_t mask) {
  if (mask != 0xF) return false;
  if (id == 0x1C5) {
    if ((param & ~0x1FFFu) != 0 || (param >> 8) >= kLightTables) return false;
    g.light_at_ = param;  // (param >> 8) * kLightEntries + (param & 0xFF)
    return true;
  }
  if (g.light_at_ >= kLightTables * kLightEntries || (param >> 24) != 0) return false;
  const uint32_t table = g.light_at_ / kLightEntries, entry = g.light_at_ % kLightEntries;
  g.light_lut_[table][entry] = param;
  g.light_at_ = table * kLightEntries + (entry + 1) % kLightEntries;
  return true;
}

// GPUREG_FIXEDATTRIB_INDEX (0x232) bits 0-3 "Fixed attribute index (0-11, 0xF = immediate-mode
// submission)" and GPUREG_FIXEDATTRIB_DATAi (0x233-0x235): three words, "Stored in the fixed
// attribute currently specified"; DATA0 holds W in bits 8-31 and Z's bits 16-23 in 0-7, DATA1
// Z's bits 0-15 in 16-31 and Y's bits 8-23 in 0-15, DATA2 Y's bits 0-7 in 24-31 and X in 0-23
// (3dbrew; gbatek the same as one 96-bit value written "HIGH,MID,LOW", the three ids "mirrors of
// each other"). A DATA write while the index is 0xF is immediate-mode vertex input (3dbrew,
// "If immediate-mode vertex submission is enabled ... then vertex data is input here directly";
// gbatek "does directly send vertex attribute(s) to the shader unit"), which stops whatever its
// value and mask. What no page settles stops too (ledger A128): a DATA write with a mask other
// than 0xF, one before any INDEX write or after the third word (whether the index moves on is on
// no page), an index of 12-14, and an INDEX write with a value partly written. The game writes
// INDEX, then three DATA words, every time.
bool fixedattrib_index(Gpu& g, uint32_t, uint32_t, uint32_t) {
  if (g.fixed_n_ == 1 || g.fixed_n_ == 2) return false;
  g.fixed_n_ = 0;
  return true;
}
bool fixedattrib_data(Gpu& g, uint32_t, uint32_t param, uint32_t mask) {
  const uint32_t i = g.reg(0x232) & 0xF;
  if (i == 0xF || i >= 12 || mask != 0xF || g.fixed_n_ >= 3) return false;
  g.fixed_words_[g.fixed_n_++] = param;
  if (g.fixed_n_ < 3) return true;
  const uint32_t* p = g.fixed_words_;
  g.fixed_[i][0] = p[2] & 0xFFFFFF;
  g.fixed_[i][1] = (p[1] & 0xFFFF) << 8 | p[2] >> 24;
  g.fixed_[i][2] = (p[0] & 0xFF) << 16 | p[1] >> 16;
  g.fixed_[i][3] = p[0] >> 8;
  g.fixed_set_ |= 1u << i;
  return true;
}

bool Gpu::fixed_attribute(uint32_t i, uint32_t xyzw[4]) const {
  if (i >= 12 || !(fixed_set_ >> i & 1)) return false;
  for (int c = 0; c < 4; ++c) xyzw[c] = fixed_[i][c];
  return true;
}

// The object's bytes are its state: every member is a value (the renderer pointer aside), so a
// copy of them is the processor as it stood (pica.h, save_state).
static_assert(std::is_trivially_copyable_v<Gpu>);
size_t Gpu::state_bytes() { return sizeof(Gpu); }

void Gpu::save_state(uint8_t* out) const {
  Gpu copy = *this;
  copy.renderer_ = nullptr;
  memcpy(out, &copy, sizeof copy);
}

bool Gpu::load_state(const uint8_t* in, size_t size) {
  if (size != sizeof(Gpu)) return false;
  Gpu g;
  memcpy(&g, in, sizeof g);
  // Partial words: a uniform holds at most 3 words before it completes (4 in float32 mode), a
  // fixed attribute 2 (3: complete); pica.cpp indexes pending_ and fixed_words_ with them.
  bool ok = g.status_.stop == Stop::kNone && g.pending_n_ < 4 && g.fixed_n_ <= 3 &&
            g.fixed_set_ < (1u << 12) && g.fog_written_ <= kFogEntries &&
            g.light_at_ <= kLightTables * kLightEntries;
  uint32_t fog = 0;
  for (uint32_t i = 0; i < kFogEntries; ++i) fog += g.fog_set_[i] ? 1 : 0;
  ok = ok && fog == g.fog_written_;
  for (uint32_t i = 0; ok && i < kNumRegs; ++i) ok = g.written_[i] <= 0xF;
  if (!ok) return false;
  Renderer* r = renderer_;
  *this = g;
  renderer_ = r;
  return true;
}

// GPUREG_RESTART_PRIMITIVE (0x25F): "Trigger (0 = idle, 1 = reset primitive)" (3dbrew); "Used to
// terminate a triangle strip/fan ... the restart must be issued at BEGIN of each strip/fan"
// (gbatek). The game writes 1 with mask 0xF before every one of its draws (ledger A129); any
// other write stops (A88). A draw is one primitive to the renderer, so a restart only records
// that the next draw starts a new strip; a strip drawn without one stops at the draw, naming
// this register (it would go on with the strip before).
bool restart_primitive(Gpu& g, uint32_t, uint32_t param, uint32_t mask) {
  if (mask != 0xF || param != 1) return false;
  g.restarted_ = true;
  return true;
}

// GPUREG_DRAWELEMENTS (0x22F): "Trigger (0 = idle, non-zero = draw elements)" (3dbrew); "writing
// any value starts drawing" (gbatek). Every write of the game in frames 0-1000 is 1 with mask
// 0xF (A129); any other stops (A88), and so does a draw without a renderer. The registers are
// decoded (draw_config) and the renderer draws; either may name the register to stop at.
bool draw_elements(Gpu& g, uint32_t id, uint32_t param, uint32_t mask) {
  if (mask != 0xF || param != 1 || g.renderer_ == nullptr) return false;
  Draw d;
  uint32_t stop = draw_config(g, &d);
  if (stop == kNumRegs && d.primitive == Primitive::kTriangleStrip && !g.restarted_) stop = 0x25F;
  g.restarted_ = false;
  if (stop == kNumRegs && g.renderer_->draw(g, d, &stop)) return true;
  if (stop == kNumRegs) stop = id;
  // In player mode (D59) the renderer may leave the draw out (pica.h,
  // Renderer::left_out). The register file keeps what was written, as for a draw that is drawn:
  // the next draw is decoded from it again, so one with the same state is left out too.
  if (g.renderer_->left_out(g, stop)) return true;
  g.stop_at(stop);
  return false;
}

// The framebuffer registers (GPU_Internal Registers - 3dbrew.html; 3DS GPU - gbatek.html):
//   0x117 COLORBUFFER_FORMAT bits 0-1 pixel size (2 = 32-bit), 16-18 format (0 = RGBA8);
//   0x116 DEPTHBUFFER_FORMAT bits 0-1 (3 = "24-bit depth + 8-bit stencil");
//   0x11B FRAMEBUFFER_BLOCK32 bit 0 (0 = "8x8 blocks");
//   0x11E FRAMEBUFFER_DIM bits 0-10 and 12-21 (the sizes, A121), 24 "Vertical flip? (0 =
//         enable, 1 = disable)"; 0x06E RENDERBUF_DIM the same fields, "should be usually set
//         to the same value" (gbatek);
//   0x11D COLORBUFFER_LOC, 0x11C DEPTHBUFFER_LOC bits 0-27 "physical address >> 3" (3dbrew);
//         gbatek has bits 3-27 "in 64-byte units" and 0-2 "UNKNOWN": the two agree when bits 0-2
//         are 0;
//   0x112, 0x113 COLORBUFFER_READ, _WRITE bits 0-3 (0 = disable, 0xF = enable); 0x114, 0x115
//         DEPTHBUFFER_READ, _WRITE bit 0 stencil, bit 1 depth.
// The game's values in frames 0-1000 are each accepted (ledger A122); anything else stops.
uint32_t framebuffer(const Gpu& g, Framebuffer* fb) {
  const uint32_t dim = g.reg(0x11E);
  fb->width = dim & 0x7FF;
  fb->height = (dim >> 12 & 0x3FF) + 1;
  fb->colour_addr = g.reg(0x11D) << 3;
  fb->depth_addr = g.reg(0x11C) << 3;
  fb->colour_write = g.reg(0x113) == 0xF;
  fb->depth_write = (g.reg(0x115) & 2) != 0;
  fb->stencil_write = (g.reg(0x115) & 1) != 0;
  const uint64_t bytes = uint64_t(fb->width) * fb->height * 4;
  auto in_vram = [bytes](uint32_t loc) {
    const uint64_t a = uint64_t(loc) << 3;
    return (loc & ~0x0FFFFFF8u) == 0 && a >= kVramPhysical &&
           a + bytes <= uint64_t(kVramPhysical) + kVramBytes;
  };
  if (g.reg(0x117) != 0x2) return 0x117;
  if (g.reg(0x116) != 0x3) return 0x116;
  if (g.reg(0x11B) != 0) return 0x11B;
  if ((dim & ~0x013FF7FFu) != 0 || (dim >> 24 & 1) == 0 || fb->width == 0 || fb->width % 8 != 0 ||
      fb->height % 8 != 0)
    return 0x11E;
  if (g.reg(0x06E) != dim) return 0x06E;
  if (!in_vram(g.reg(0x11D))) return 0x11D;
  if (!in_vram(g.reg(0x11C))) return 0x11C;
  for (uint32_t id = 0x112; id <= 0x113; ++id)
    if (g.reg(id) != 0 && g.reg(id) != 0xF) return id;
  for (uint32_t id = 0x114; id <= 0x115; ++id)
    if (g.reg(id) > 3) return id;
  return kNumRegs;
}

uint64_t Gpu::vsh_program_hash() const {
  // Kept until a code word or a descriptor is written (vsh_transfer clears it). On the
  // RG DS every draw asked for it (vshader::Cache::get), 2560 bytes hashed each time.
  if (vsh_hashed_) return vsh_hash_;
  uint64_t h = 0xCBF29CE484222325u;
  auto add = [&h](const uint32_t* w, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i)
      for (uint32_t b = 0; b < 4; ++b) h = (h ^ ((w[i] >> (8 * b)) & 0xFF)) * 0x100000001B3u;
  };
  add(vsh_.code, kShaderCodeWords);
  add(vsh_.opdesc, kShaderOpdescs);
  vsh_hash_ = h;
  vsh_hashed_ = true;
  return h;
}

const char* format_stop(const Status& s, char* buf, size_t size) {
  if (size == 0) return buf;
  switch (s.stop) {
    case Stop::kRegister:
      if (s.id < kNumRegs && kNames[s.id])
        snprintf(buf, size, "pica: STOP %s (0x%03X) frame %u", kNames[s.id], s.id, s.frame);
      else
        snprintf(buf, size, "pica: STOP 0x%03X frame %u", s.id, s.frame);
      break;
    case Stop::kTruncated:
      snprintf(buf, size, "pica: STOP truncated command at word %zu frame %u", s.word, s.frame);
      break;
    case Stop::kUnfinalized:
      snprintf(buf, size, "pica: STOP list without FINALIZE frame %u", s.frame);
      break;
    case Stop::kVertexShader: {
      const uint32_t word = s.id >> 6 & 0x3FF, op = s.id & 0x3F;
      if (word >= kShaderCodeWords)
        snprintf(buf, size, "pica: STOP vertex shader without END frame %u", s.frame);
      else if (vsh_opcode_name(op))
        snprintf(buf, size, "pica: STOP vertex shader %s (0x%02X) at word %u frame %u",
                 vsh_opcode_name(op), op, word, s.frame);
      else
        snprintf(buf, size, "pica: STOP vertex shader 0x%02X at word %u frame %u", op, word,
                 s.frame);
      break;
    }
    case Stop::kNone:
      buf[0] = '\0';
      break;
  }
  return buf;
}

bool word_by_word = false;
#ifdef BOSS_GAME
bool quick_store = false;
#endif

// Of the 61000 parameters a picture of the Ganondorf fight's lightning writes (the recording's
// frames 16800-16999), 30 % are float uniforms, 16 % the fog table, 7 % fixed attributes, and most of
// the rest runs of registers that are only stored. One by one, each with its handler's call, they
// were 17 % of the render thread on the RG DS Plus (docs/architecture/09-performance.md, "The
// command lists in blocks"). Every condition here is one of the handlers' own: what does not meet
// it is left to write(), which stops where it always did.
uint32_t Gpu::block(const uint32_t* words, uint32_t k, uint32_t left, uint32_t reg, uint32_t mask,
                    bool consecutive) {
  if (reg >= kNumRegs) return 0;
  // Parameter 0 stands before the header, the others after it in a row.
  const uint32_t* const rest = words + 1;  // parameter j > 0 is rest[j]
  const auto param = [&](uint32_t j) { return j == 0 ? words[0] : rest[j]; };
  if (const uint32_t stored = kStored.n[reg]; stored != 0) {
    const uint32_t n = consecutive ? (left < stored ? left : stored) : 1;
    if (mask == 0xF) {
      uint32_t j = 0;
      if (k == 0) regs_[reg] = words[0], j = 1;
      if (n > j) memcpy(&regs_[reg + j], &rest[k + j], (n - j) * sizeof(uint32_t));
      memset(&written_[reg], 0xF, n);
    } else {
      const uint32_t bytes = byte_mask(mask);
      for (uint32_t j = 0; j < n; ++j) {
        regs_[reg + j] = (regs_[reg + j] & ~bytes) | (param(k + j) & bytes);
        written_[reg + j] |= uint8_t(mask);
      }
    }
    return n;
  }
  if (mask != 0xF) return 0;
  if (reg >= 0x2C1 && reg <= 0x2C8 && !consecutive) {  // float32 uniforms (vsh_transfer)
    if (!float32_ || pending_n_ != 0 || written(0x2C0) == 0 || float_at_ >= kFloatUniforms) return 0;
    uint32_t n = left / 4;
    if (n > kFloatUniforms - float_at_) n = kFloatUniforms - float_at_;
    if (n == 0) return 0;
    uint32_t first[4];
    const uint32_t* p = nullptr;
    for (uint32_t v = 0; v < n; ++v) {
      const uint32_t at = k + 4 * v;
      if (at == 0) {
        first[0] = words[0], first[1] = rest[1], first[2] = rest[2], first[3] = rest[3];
        p = first;
      } else {
        p = &rest[at];
      }
      const uint32_t xyzw[4] = {p[3], p[2], p[1], p[0]};
      vsh_.f[float_at_] = {p[3], p[2], p[1], p[0], true};
      memcpy(vsh_floats_[float_at_], xyzw, sizeof xyzw);
      ++float_at_;
    }
    memcpy(pending_, p, sizeof pending_);  // as write() leaves it: save_state() copies it
    regs_[reg] = p[3];
    written_[reg] = 0xF;
    return 4 * n;
  }
  if (reg >= 0x0E8 && reg <= 0x0EF && !consecutive) {  // the fog table, once complete (fog_lut)
    if (fog_written_ != kFogEntries || fog_at_ >= kFogEntries || left > kFogEntries - fog_at_)
      return 0;
    uint32_t any = 0;
    for (uint32_t j = k; j < k + left; ++j) any |= param(j);
    if ((any >> 24) != 0) return 0;
    uint32_t j = 0;
    if (k == 0) fog_lut_[fog_at_] = words[0], j = 1;
    memcpy(&fog_lut_[fog_at_ + j], &rest[k + j], (left - j) * sizeof(uint32_t));
    fog_at_ += left;
    regs_[reg] = param(k + left - 1);
    written_[reg] = 0xF;
    return left;
  }
  if (reg == 0x232 && consecutive && left == 4) {  // a fixed attribute (fixedattrib_index, _data)
    const uint32_t index = param(k), i = index & 0xF;
    if (fixed_n_ == 1 || fixed_n_ == 2 || i >= 12) return 0;
    const uint32_t* p = &rest[k + 1];
    regs_[0x232] = index;
    memcpy(&regs_[0x233], p, sizeof fixed_words_);
    memset(&written_[0x232], 0xF, 4);
    memcpy(fixed_words_, p, sizeof fixed_words_);
    fixed_n_ = 3;
    fixed_[i][0] = p[2] & 0xFFFFFF;
    fixed_[i][1] = (p[1] & 0xFFFF) << 8 | p[2] >> 24;
    fixed_[i][2] = (p[0] & 0xFF) << 16 | p[1] >> 16;
    fixed_[i][3] = p[0] >> 8;
    fixed_set_ |= 1u << i;
    return 4;
  }
  return 0;
}

bool Gpu::write(uint32_t id, uint32_t param, uint32_t mask) {
  if (id < kNumRegs) {
    const uint32_t bytes = byte_mask(mask);
    regs_[id] = (regs_[id] & ~bytes) | (param & bytes);
    written_[id] |= uint8_t(mask);
    if (kHandlers.h[id](*this, id, param, mask)) return true;
  }
  if (status_.stop == Stop::kNone) stop_at(id);  // a handler may have named another register
  return false;
}

void Gpu::stop_at(uint32_t id) {
  status_.stop = id >= kVertexShader ? Stop::kVertexShader : Stop::kRegister;
  status_.id = id;
  status_.frame = frame_;
}

// "Command Header": bits 0-15 the register id, 16-19 the parameter mask, 20-27 the number of
// extra parameters, 31 consecutive writing mode. A command is the first parameter, the header,
// the extra parameters, and a padding word when that is an odd number of words: "Each command
// is at least 8 bytes wide ... (potentially including a padding word to align commands to
// multiples of 8 bytes)". In consecutive mode the id increments after each parameter; otherwise
// every parameter goes to the same id ("Overview"). After a FINALIZE write, anything left in the
// list, a parameter of the same command or a later command, stops naming FINALIZE (A106).
Status Gpu::submit(const uint32_t* words, size_t count) {
  size_t i = 0;
  finalized_ = false;
  while (status_.stop == Stop::kNone && i < count) {
    if (finalized_) {
      stop_at(kFinalize);
      break;
    }
    const uint32_t header = count - i >= 2 ? words[i + 1] : 0;
    const uint32_t extra = (header >> 20) & 0xFF;
    const size_t size = 2 + extra + (extra & 1);
    if (count - i < size) {
      status_.stop = Stop::kTruncated;
      status_.word = i;
      status_.frame = frame_;
      break;
    }
    const uint32_t id = header & 0xFFFF, mask = (header >> 16) & 0xF;
    const bool consecutive = (header >> 31) != 0;
#ifdef BOSS_GAME
    // A pure store never triggers a handler. The common single-register case
    // needs neither the parameter loop nor a variable-size copy. A repeated
    // write to the same register leaves only the last masked value visible.
    if (quick_store && !word_by_word && id < kNumRegs && kStored.n[id]) {
      if (!extra || !consecutive) {
        const uint32_t value = words[i + (extra ? extra + 1 : 0)];
        if (mask == 0xF) {
          regs_[id] = value;
          written_[id] = 0xF;
        } else {
          const uint32_t bytes = byte_mask(mask);
          regs_[id] = (regs_[id] & ~bytes) | (value & bytes);
          written_[id] |= uint8_t(mask);
        }
        i += size;
        continue;
      }
      if (mask == 0xF && extra < kStored.n[id]) {
        regs_[id] = words[i];
        memcpy(regs_ + id + 1, words + i + 2, extra * sizeof(uint32_t));
        memset(written_ + id, 0xF, extra + 1);
        i += size;
        continue;
      }
    }
#endif
    for (uint32_t k = 0; k <= extra; ++k) {
      const uint32_t reg = consecutive ? id + k : id;
      if (finalized_) {
        stop_at(kFinalize);
        break;
      }
      if (!word_by_word) {
        const uint32_t took = block(words + i, k, extra + 1 - k, reg, mask, consecutive);
        if (took != 0) {
          k += took - 1;
          continue;
        }
      }
      if (!write(reg, k == 0 ? words[i] : words[i + 1 + k], mask)) break;
      if (reg == kFinalize) finalized_ = true;
    }
    i += size;
  }
  return status_;
}

Status Gpu::submit_list(const uint32_t* words, size_t count) {
  submit(words, count);
  if (status_.stop == Stop::kNone && !finalized_) {
    status_.stop = Stop::kUnfinalized;
    status_.frame = frame_;
  }
  return status_;
}

}  // namespace pica
