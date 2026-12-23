// The program list (spike S29): every fragment program the game's materials can
// make the renderer link, and the one vertex program, known from the RomFS before any play.
//
// The RomFS walk and the material decode are tools/material-sweep.py's, in C++ (its format facts
// from code.elf and its ASSUMPTION comments are repeated where the code rests on them, in
// shaderlist.cpp). A material's register words go through the renderer's own decoders and
// translation (combiner_config, fragment_config, texunit_glsl, combiner_glsl), so a list entry is
// exactly what pipeline::Pipeline::draw would hand fshader::Cache::get for a draw of that
// material: the Combiner, the VshConfig, the texture text, the alpha function and the count.
// Nothing here changes how a key or a GLSL text is made; the list is a caller of the same code.
//
// No GL, no exceptions, no RTTI: the app (app/build.sh) and the host tools (tools/shader-list.cpp)
// share it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "combiner.h"
#include "pica.h"
#include "vsh.h"

namespace shaderlist {

// The RomFS level-3 image (docs/rom-layout.md, "RomFS": its header, the four tables, the file
// data) at byte `base` of the open file `fd`, `size` bytes long; read with pread only.
struct RomFs {
  int fd;
  uint64_t base, size;
};

// One register write of a material: register id, the value written with mask 0xF.
struct Word {
  uint16_t reg;
  uint32_t value;
};
constexpr uint32_t kMaxWords = 44;  // 6 lighting + 6 stages x 5 + 6 fragment words = 42 at most

// One row of the walk, as tools/material-sweep.py writes it to materials.tsv, for one variant:
// `override` false is the material's own fragment state, true the renderer's override flag.
// `material` is the index, or -1 for a row that stands for a whole model or archive the decode
// could not read ("-" in the sweep's table). `why` is set (and `words` empty) for an UNDECODED row.
struct Row {
  const char* archive;  // the file's path in the RomFS, UTF-8
  const char* model;    // "<k>:<name>" in a ZAR, "mesh <e>.<s>" in a room, "-"
  int32_t material;
  bool override;
  const Word* words;
  uint32_t n;
  const char* why;
  // Raw CMB fields read by sub_003FAD68. Unavailable for code templates.
  int cull = -1, test = -1, write = -1, depth = -1;
  // Zero for CMB rows and records built at runtime without a static template.
  uint32_t template_va = 0;
#ifdef LIVE_CATALOG
  unsigned layouts = 0;  // bit 0 unpacked, bit 1 packed
  const uint8_t *config = nullptr, *writes = nullptr, *compares = nullptr, *blends = nullptr;
#endif
};
using Visit = void (*)(void* ctx, const Row& row);

// What a walk met: RomFS files, the files it decoded (.zar, .zsi, .cmb), models with at least one
// material (as the sweep counts them), rows (each material counted once, and each model or
// archive that cannot be read, as the sweep's "materials"), and the UNDECODED ones among them:
// rows with either variant undecoded (as the sweep's "undecoded"), and the variants alone.
struct Counts {
  uint32_t files, archives, models, rows, undecoded_rows, undecoded_variants;
};

// Walks the RomFS in the sweep's order (each directory's files, then its subdirectories) and
// calls `visit` for each variant of each row (two per row, the material's own state first).
// False, with a reason in `err`, when the RomFS's own tables cannot be read; an archive or model
// that cannot be decoded is a row with `why`, never dropped.
bool walk(const RomFs& fs, Visit visit, void* ctx, Counts* counts, char* err, size_t err_size);

// The vertex program: CmbVShader.shbin's one executable, loaded into a pica::Gpu the way the
// game's upload leaves it (shaderlist.cpp, ASSUMPTIONs there), its configuration as vsh_config()
// decodes it, and the 64-bit FNV-1a of vsh_glsl()'s text (vshader::Cache::source_hash).
struct Vertex {
  pica::VshConfig config;
  uint64_t glsl_hash;
  uint32_t inputs;
};
// From the bytes of a SHBIN (docs/reference/SHBIN - 3dbrew.html): false with a reason in `err`
// when it is not one vertex executable this decodes, or vsh_config()/vsh_glsl() stop. With
// `glsl`, the text itself too (malloc'd, the caller frees it; nullptr on false).
bool vertex_from_shbin(const uint8_t* d, size_t n, Vertex* out, char* err, size_t err_size,
                       char** glsl = nullptr);
// The RomFS file the game's models are drawn with (spike S29: every recorded draw).
constexpr const char kVertexShbin[] = "/CmbVShader.shbin";

// One fragment program: the inputs fshader::Cache::get takes besides the vertex shader object,
// with the VshConfig the list's Vertex::config. `textures` is nullptr or a text the List owns.
// `glsl_hash` is the 64-bit FNV-1a of combiner_glsl()'s text: the hash fshader.cpp's binary_key
// turns into the file name of the program's binary.
struct Program {
  pica::Combiner c;
  const char* textures;
  uint8_t alpha_func, count;
  uint64_t glsl_hash;
};

// Why a material variant makes no program (counted, never dropped silently).
enum Skip : uint8_t {
  kSkipWrite,      // a word's write stops the processor (none in the sweep's range of words)
  kSkipCombiner,   // combiner_config() stops
  kSkipFragment,   // fragment_config() stops
  kSkipNever,      // the alpha test's function is Never: the draw makes no program
  kSkipTexcoords,  // a unit the stages read has no coordinates in the VshConfig, or no text
  kSkipGlsl,       // combiner_glsl() stops
  kSkips
};

class List {
 public:
  List() = default;
  List(const List&) = delete;
  List& operator=(const List&) = delete;
  ~List();

  // Builds the list from the RomFS: the vertex program from kVertexShbin, then every decoded
  // material variant (walk()) through the renderer's decoders, with the fog off and on, and for
  // a variant whose draw the renderer decides by an occlusion count narrowed by zero_factor()
  // (the material sweep's MAYBE verdict), its kCountFactorNonZero program too. Programs are
  // distinct by glsl_hash, in the order first met. False, with a reason in `err`, when the RomFS
  // or the SHBIN cannot be read; a material that cannot be decoded only counts.
  bool make(const RomFs& fs, char* err, size_t err_size);

  // The code's materials (spike S29's misses): the combiners the game
  // builds in code, not in a CMB, read from the bytes of code.elf (`elf`, `size`: the ELF32 the
  // import or the builder writes, its loaded segments) at the addresses its own call sites name
  // (shaderlist.cpp), and listed like a material variant (fog off and on, its count program).
  // Call it after make(). False, with a reason in `err`, when the bytes are not such an ELF; a
  // code material whose table entry does not decode or makes no program counts in
  // code_counts().undecoded (the list is then not whole: shaders.cpp does not stamp it).
  bool add_code(const uint8_t* elf, size_t size, char* err, size_t err_size);
  struct CodeCounts {
    uint32_t materials;  // code materials read, each a set of stages
    uint32_t filled;     // templates whose stages code fills at start (listed by their records)
    uint32_t undecoded;  // code materials that do not decode or make no program
  };
  const CodeCounts& code_counts() const { return code_; }
  // Of size(): the programs add_code() added (new texts only; a code material's program that a
  // CMB material makes too is listed once, by the material).
  uint32_t code_programs() const { return code_programs_; }

  const Vertex& vertex() const { return vertex_; }
  // Item 141 slice 2 (the links before play): the vertex program's GLSL (vsh_glsl()'s text, the
  // one vertex().glsl_hash is of), and program i's (combiner_glsl() on its inputs with
  // vertex().config: the text its glsl_hash is of) in `*source`, malloc'd for the caller to free;
  // false when combiner_glsl() stops (it did not when the list was made). Both safe to call from
  // several threads at once.
  const char* vertex_glsl() const { return vertex_glsl_; }
  bool glsl(uint32_t i, char** source) const;
  uint32_t size() const { return n_; }
  const Program& operator[](uint32_t i) const { return programs_[i]; }
  // Of size(): the programs with count kCountFactorNonZero.
  uint32_t count_programs() const { return counts_n_; }
  const Counts& counts() const { return counts_; }
  // Material variants decoded, and per Skip those that made no program.
  uint32_t variants() const { return variants_; }
  uint32_t skipped(Skip s) const { return skips_[s]; }
  // Distinct texture texts.
  uint32_t texts() const { return ntext_; }

  // Internal: one decoded variant (walk()'s visitor).
  void add(const Row& row);

  // Optional inspection before deduplication. Row storage is borrowed.
  void (*observe)(const Row&, uint64_t hash, bool unknown_alpha, bool fog) = nullptr;

 private:
  const Row* origin_ = nullptr;
  // One variant's words through the decoders (add()'s body); a variant that makes no program
  // counts in `skips`, and the function returns false.
  bool add_variant(const Word* words, uint32_t n, uint32_t* skips);
  bool add_program(const pica::Combiner& c, const char* text, uint8_t alpha_func, uint8_t count);
  const char* intern(const char* text);
  // Whether `hash` was listed before; adds it.
  bool seen(uint64_t hash);

  Vertex vertex_ = {};
  char* vertex_glsl_ = nullptr;
  Program* programs_ = nullptr;
  uint32_t n_ = 0, cap_ = 0, counts_n_ = 0;
  char** texts_ = nullptr;
  uint32_t ntext_ = 0, captext_ = 0;
  // The GLSL hashes listed: open addressing, the slot 0 meaning empty (a hash 0 by its flag).
  uint64_t* hashes_ = nullptr;
  uint32_t nhashes_ = 0, caphashes_ = 0;
  bool zero_hash_ = false;
  Counts counts_ = {};
  uint32_t variants_ = 0, skips_[kSkips] = {};
  CodeCounts code_ = {};
  uint32_t code_programs_ = 0;
  bool failed_ = false;  // an allocation failed
};

}  // namespace shaderlist
