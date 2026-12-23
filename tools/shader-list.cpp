// shader-list: the program list (runtime/pica/replay/shaderlist.h) on the host.
//
//   shader-list <rom>:<offset>:<size> [--code <code.elf>]
//       builds the list from the RomFS level-3 image at <offset> of <rom> (`romtool romfs-range`
//       prints the triple; numbers in C notation, 0x for hex), with --code also the code's
//       materials from code.elf (List::add_code), and prints
//         shader-list: <N> programs (<k> count programs) from <m> materials in <t> ms
//         vertex <glsl-fnv> inputs <hex> outputs <n> semantics <hex>
//         skipped <variants> of <all>: write <a> combiner <b> fragment <c> never <d> texcoords <e> glsl <f>
//         walk: files <f> archives <a> models <m> materials <r> undecoded <u> (variants <v>)
//         code: <c> programs from <n> code materials, <f> templates filled at start, undecoded <u>
//           (only with --code)
//       then one line per program, in the list's order:
//         P <glsl-fnv> fog<0|1> af<alpha_func> count<0|2> lit<0|1> st=<stages> src=<sources> bi=<buffer inputs> tx=<texture text fnv>
//   shader-list <rom>:<offset>:<size> --words
//       every row of the walk, one line per variant, as tools/material-sweep.py `words` prints
//       them: <archive> TAB <model> TAB <material or -> TAB <n|o> TAB <id>:<value> ... (or
//       UNDECODED <why>), then the walk's line above. ROM-derived: write it under build/ only.
//   shader-list <rom>:<offset>:<size> [--code <code.elf>] --capture <dir>
//       the list held against a --capture recording (docs/pica-capture.md): its command lists fed
//       to runtime/pica, and at every draw the output map and the vertex program's GLSL compared
//       with the list's, and the fragment program the draw's registers give in
//       pipeline::Pipeline::draw's order of checks (the texture units' and the buffers' own checks
//       left out: they need memory) looked up in the list:
//         capture: frames <f> draws <d>; vertex config same <a> other <b>; vertex glsl same <c>
//         other <e>; fragment programs met <m> listed <l>
//       ("other" names draws whose vertex shader stops too), and above it one line per program
//       met that the list does not hold, with the registers it came from:
//         miss <glsl-fnv> frame <f> draw <d> fog<0|1> count<0|2> lit <0x08F>/<0x1C6> units <0x080>
//         buf <0x0E0> alpha <0x104> stages <SOURCE>.<OPERAND>.<COMBINER>.<SCALE> x6
//       No GL, no memory: only registers.
//
// Exit 0, 1 when --capture meets a draw whose output map or vertex GLSL is not the list's, 2 on a
// usage error or a RomFS or recording that cannot be read.
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "combiner.h"
#include "fog.h"
#include "pica.h"
#include "shaderlist.h"
#include "texunit.h"
#include "vsh.h"

namespace {

uint64_t fnv(const void* p, size_t bytes) {
  uint64_t h = 0xCBF29CE484222325u;
  for (size_t b = 0; b < bytes; ++b) h = (h ^ static_cast<const uint8_t*>(p)[b]) * 0x100000001B3u;
  return h;
}

int usage() {
  fprintf(stderr,
          "usage: shader-list <rom>:<offset>:<size> [--words | [--code <code.elf> [--materials]] "
          "[--capture <dir>]]\n");
  return 2;
}

bool open_romfs(const char* spec, shaderlist::RomFs* fs) {
  char path[4096];
  snprintf(path, sizeof path, "%s", spec);
  char* b = strrchr(path, ':');
  if (b == nullptr) return false;
  *b = 0;
  char* a = strrchr(path, ':');
  if (a == nullptr) return false;
  *a = 0;
  char* end = nullptr;
  fs->base = strtoull(a + 1, &end, 0);
  if (end == a + 1 || *end != 0) return false;
  fs->size = strtoull(b + 1, &end, 0);
  if (end == b + 1 || *end != 0 || fs->size == 0) return false;
  fs->fd = open(path, O_RDONLY | O_CLOEXEC);
  return fs->fd >= 0;
}

double now_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

void print_walk(const shaderlist::Counts& c) {
  printf("walk: files %u archives %u models %u materials %u undecoded %u (variants %u)\n", c.files,
         c.archives, c.models, c.rows, c.undecoded_rows, c.undecoded_variants);
}

void print_row(void*, const shaderlist::Row& r) {
  char material[16] = "-";
  if (r.material >= 0) snprintf(material, sizeof material, "%d", r.material);
  printf("%s\t%s\t%s\t%c\t", r.archive, r.model, material, r.override ? 'o' : 'n');
  if (r.why != nullptr) {
    printf("UNDECODED %s\n", r.why);
    return;
  }
  for (uint32_t i = 0; i < r.n; ++i)
    printf("%s%03x:%08x", i ? " " : "", unsigned(r.words[i].reg), unsigned(r.words[i].value));
  printf("\n");
}

// --- --capture: the recording's command lists through runtime/pica, every draw compared ------
struct Check : pica::Renderer {
  const shaderlist::List* list;
  uint32_t draws = 0, config_same = 0, config_other = 0, glsl_same = 0, glsl_other = 0;
  uint64_t program = 0, program_glsl = 0;  // the last vertex program's hash and its GLSL's
  bool program_known = false;
  uint64_t* met = nullptr;  // distinct fragment GLSL hashes met
  uint32_t nmet = 0, capmet = 0, listed = 0;
  uint32_t frame = 0;

  bool flush(const pica::Gpu&, uint32_t*) override { return true; }
  bool invalidate(const pica::Gpu&, uint32_t*) override { return true; }

  bool in_list(uint64_t h) const {
    for (uint32_t i = 0; i < list->size(); ++i)
      if ((*list)[i].glsl_hash == h) return true;
    return false;
  }
  // A program met for the first time; one not in the list is printed with the registers it
  // came from (the six stages' SOURCE, OPERAND, COMBINER and SCALE, TEXUNIT_CONFIG,
  // TEXENV_UPDATE_BUFFER, FRAGOP_ALPHA_TEST, the lighting enables), so that a miss can be traced
  // to what set them.
  void meet(uint64_t h, const pica::Gpu& g, bool fog, uint32_t count) {
    for (uint32_t i = 0; i < nmet; ++i)
      if (met[i] == h) return;
    if (nmet == capmet) {
      capmet = capmet ? 2 * capmet : 64;
      met = static_cast<uint64_t*>(realloc(met, capmet * sizeof *met));
      if (met == nullptr) abort();
    }
    met[nmet++] = h;
    if (in_list(h)) return void(++listed);
    printf("miss %016llx frame %u draw %u fog%d count%u lit %x/%x units %08x buf %08x alpha %08x stages",
           (unsigned long long)h, frame, draws, fog ? 1 : 0, count, g.reg(0x08F), g.reg(0x1C6),
           g.reg(0x080), g.reg(0x0E0), g.reg(0x104));
    for (uint32_t s = 0; s < 6; ++s) {
      const uint32_t r = pica::texenv_reg(s);
      printf(" %08x.%08x.%08x.%08x", g.reg(r), g.reg(r + 1), g.reg(r + 2), g.reg(r + 4));
    }
    printf("\n");
  }
  // The fragment program of the draw as pipeline::Pipeline::draw asks fshader::Cache::get for it
  // (its order: combiner_config, the alpha test Never, the texture text, fragment_ops,
  // fragment_config, the fog, lighting_off_shown), and its count program under zero_factor().
  void fragment(const pica::Gpu& g, const pica::VshConfig& v) {
    pica::Combiner c;
    if (pica::combiner_config(g, &c) != pica::kNumRegs) return;
    if (pica::Fragment never; pica::fragment_config(g, &never) == pica::kNumRegs &&
                              never.alpha_func == 0)
      return;
    const uint32_t units = c.sources >> pica::kSrcTexture0 & 7;
    char text[1024];
    for (uint32_t n = 0; n < 3; ++n) {
      uint8_t uv[2];
      if ((units >> n & 1) && !pica::texunit_coords(v, n, uv)) return;
    }
    if (units != 0 && !pica::texunit_glsl(c, v, units, text, sizeof text)) return;
    if (pica::fragment_ops(g) != pica::kNumRegs) return;
    pica::Fragment f;
    pica::fragment_config(g, &f);
    pica::Fog fog;
    pica::fog_config(g, &fog);
    c.fog = fog.on;
    if (pica::lighting_off_shown(c, f) != pica::kNumRegs) return;
    for (int k = 0; k < 2; ++k) {
      if (k == 1 && !(c.unknown_rgb && pica::zero_factor(c, nullptr, nullptr))) break;
      char* src = nullptr;
      if (pica::combiner_glsl(c, v, units != 0 ? text : nullptr, &src, f.alpha_func,
                              k ? pica::kCountFactorNonZero : pica::kCountNone) != pica::kNumRegs)
        return;
      meet(fnv(src, strlen(src)), g, c.fog, k ? pica::kCountFactorNonZero : pica::kCountNone);
      free(src);
    }
  }
  bool draw(const pica::Gpu& g, const pica::Draw&, uint32_t*) override {
    ++draws;
    pica::VshConfig v;
    const pica::VshConfig& want = list->vertex().config;
    if (pica::vsh_config(g, &v) != pica::kNumRegs) {
      ++config_other, ++glsl_other;
      return true;
    }
    const bool same = v.entry == want.entry && v.outputs == want.outputs &&
                      memcmp(v.out_reg, want.out_reg, sizeof v.out_reg) == 0 &&
                      memcmp(v.position, want.position, sizeof v.position) == 0 &&
                      memcmp(v.colour, want.colour, sizeof v.colour) == 0 &&
                      memcmp(v.texcoord, want.texcoord, sizeof v.texcoord) == 0 &&
                      memcmp(v.normquat, want.normquat, sizeof v.normquat) == 0 &&
                      memcmp(v.view, want.view, sizeof v.view) == 0 &&
                      v.semantics == want.semantics;
    ++(same ? config_same : config_other);
    const uint64_t p = g.vsh_program_hash() ^ fnv(&v, offsetof(pica::VshConfig, c));
    if (!program_known || p != program) {
      char* src = nullptr;
      uint32_t inputs = 0;
      program_glsl = pica::vsh_glsl(g, v, &src, &inputs) == pica::kNumRegs ? fnv(src, strlen(src)) : 0;
      free(src);
      program = p, program_known = true;
    }
    ++(program_glsl == list->vertex().glsl_hash ? glsl_same : glsl_other);
    fragment(g, v);
    return true;
  }
};

int capture(const shaderlist::List& list, const char* dir) {
  char path[4096];
  snprintf(path, sizeof path, "%s/capture.bin", dir);
  FILE* f = fopen(path, "rb");
  if (f == nullptr) return fprintf(stderr, "shader-list: no %s\n", path), 2;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t* d = size > 16 ? static_cast<uint8_t*>(malloc(size_t(size))) : nullptr;
  if (d == nullptr || fread(d, 1, size_t(size), f) != size_t(size) || memcmp(d, "PICACAP", 8) != 0) {
    fclose(f);
    free(d);
    return fprintf(stderr, "shader-list: %s is not a recording\n", path), 2;
  }
  fclose(f);
  static Check check;  // static: pica::Renderer's destructor is protected
  check.list = &list;
  static pica::Gpu gpu;
  gpu.set_renderer(&check);
  uint32_t frames = 0;
  // Frame records from the header's offset on (docs/pica-capture.md); an incomplete last one
  // (a killed run) ends the walk.
  uint64_t at = 16;
  while (at + 16 <= uint64_t(size) && memcmp(d + at, "FRAM", 4) == 0) {
    uint32_t fsize, nrec;
    memcpy(&fsize, d + at + 8, 4);
    memcpy(&nrec, d + at + 12, 4);
    if (fsize < 16 || at + fsize > uint64_t(size)) break;
    gpu.begin_frame(frames);
    check.frame = frames;
    uint64_t r = at + 16;
    for (uint32_t k = 0; k < nrec && r + 8 <= at + fsize; ++k) {
      uint32_t type, rsize;
      memcpy(&type, d + r, 4);
      memcpy(&rsize, d + r + 4, 4);
      if (rsize < 8 || r + rsize > at + fsize) break;
      if (type == 2 && rsize >= 16) {
        uint32_t lsize;
        memcpy(&lsize, d + r + 12, 4);
        if (16 + uint64_t(lsize) <= rsize)
          gpu.submit_list(reinterpret_cast<const uint32_t*>(d + r + 16), lsize / 4);
      }
      r += rsize;
    }
    ++frames;
    at += fsize;
    if (gpu.status().stop != pica::Stop::kNone) break;
  }
  free(d);
  char line[160] = "";
  if (gpu.status().stop != pica::Stop::kNone) printf("%s\n", pica::format_stop(gpu.status(), line, sizeof line));
  printf("capture: frames %u draws %u; vertex config same %u other %u; vertex glsl same %u other %u; "
         "fragment programs met %u listed %u\n",
         frames, check.draws, check.config_same, check.config_other, check.glsl_same,
         check.glsl_other, check.nmet, check.listed);
  return check.config_other == 0 && check.glsl_other == 0 ? 0 : 1;
}

// The bytes of the file `path` (malloc'd, the caller frees them), or nullptr.
uint8_t* read_file(const char* path, size_t* size) {
  FILE* f = fopen(path, "rb");
  if (f == nullptr) return nullptr;
  uint8_t* d = nullptr;
  long n = -1;
  if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0)
    d = static_cast<uint8_t*>(malloc(size_t(n)));
  if (d != nullptr && fread(d, 1, size_t(n), f) != size_t(n)) free(d), d = nullptr;
  fclose(f);
  *size = d != nullptr ? size_t(n) : 0;
  return d;
}

}  // namespace

int main(int argc, char** argv) {
  // Private host export: tab-separated origins followed by NUL-terminated GLSL.
  const bool export_list = argc == 5 && strcmp(argv[4], "--materials") == 0;
  if (export_list) {
    if (strcmp(argv[2], "--code") != 0) return usage();
    --argc;
  }
  const char* code = nullptr;
  if (argc >= 4 && strcmp(argv[2], "--code") == 0) {
    code = argv[3];
    for (int i = 2; i + 2 <= argc; ++i) argv[i] = argv[i + 2];
    argc -= 2;
  }
  if (argc != 2 && !(argc == 3 && code == nullptr && strcmp(argv[2], "--words") == 0) &&
      !(argc == 4 && strcmp(argv[2], "--capture") == 0))
    return usage();
  shaderlist::RomFs fs;
  if (!open_romfs(argv[1], &fs)) {
    fprintf(stderr, "shader-list: cannot open the RomFS %s\n", argv[1]);
    return usage();
  }
  char err[256] = "";
  if (argc == 3) {
    shaderlist::Counts c;
    if (!shaderlist::walk(fs, print_row, nullptr, &c, err, sizeof err))
      return fprintf(stderr, "shader-list: %s\n", err), 2;
    print_walk(c);
    return 0;
  }
  static shaderlist::List list;
  if (export_list) {
    list.observe = [](const shaderlist::Row& r, uint64_t hash, bool unknown_alpha, bool) {
      uint32_t blend = 0;
      for (uint32_t i = 0; i < r.n; ++i)
        if (r.words[i].reg == 0x101) blend = r.words[i].value;
      printf("%016llx\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%u\t%d\t%u\n",
             (unsigned long long)hash, r.archive, r.model, r.material, r.override,
             r.cull, r.test, r.write, r.depth, blend, unknown_alpha, r.template_va);
    };
  }
  const double t0 = now_ms();
  if (!list.make(fs, err, sizeof err)) return fprintf(stderr, "shader-list: %s\n", err), 2;
  if (code != nullptr) {
    size_t n = 0;
    uint8_t* elf = read_file(code, &n);
    if (elf == nullptr) return fprintf(stderr, "shader-list: cannot read %s\n", code), 2;
    const bool added = list.add_code(elf, n, err, sizeof err);
    free(elf);
    if (!added) return fprintf(stderr, "shader-list: %s\n", err), 2;
  }
  if (export_list) {
    const auto& c = list.counts();
    fprintf(stderr, "materials %u undecoded %u code %u undecoded %u variants %u\n",
            c.rows, c.undecoded_rows, list.code_counts().materials,
            list.code_counts().undecoded, list.variants());
    if (c.undecoded_rows || list.code_counts().undecoded) return 2;
    printf("%c%s%c", 0, list.vertex_glsl(), 0);
    for (uint32_t i = 0; i < list.size(); ++i) {
      char* src = nullptr;
      if (!list.glsl(i, &src)) return 2;
      printf("%016llx%s%c", (unsigned long long)list[i].glsl_hash, src, 0);
      free(src);
    }
    return fflush(stdout) == 0 ? 0 : 2;
  }
  const double t = now_ms() - t0;
  if (argc == 4) return capture(list, argv[3]);
  const shaderlist::Counts& c = list.counts();
  printf("shader-list: %u programs (%u count programs) from %u materials in %.0f ms\n",
         list.size(), list.count_programs(), c.rows, t);
  const pica::VshConfig& v = list.vertex().config;
  printf("vertex %016llx inputs %04x outputs %u semantics %06x\n",
         (unsigned long long)list.vertex().glsl_hash, list.vertex().inputs, v.outputs, v.semantics);
  uint32_t skipped = 0;
  for (int s = 0; s < shaderlist::kSkips; ++s) skipped += list.skipped(shaderlist::Skip(s));
  printf("skipped %u of %u: write %u combiner %u fragment %u never %u texcoords %u glsl %u\n",
         skipped, list.variants(), list.skipped(shaderlist::kSkipWrite),
         list.skipped(shaderlist::kSkipCombiner), list.skipped(shaderlist::kSkipFragment),
         list.skipped(shaderlist::kSkipNever), list.skipped(shaderlist::kSkipTexcoords),
         list.skipped(shaderlist::kSkipGlsl));
  print_walk(c);
  if (code != nullptr)
    printf("code: %u programs from %u code materials, %u templates filled at start, undecoded %u\n",
           list.code_programs(), list.code_counts().materials, list.code_counts().filled,
           list.code_counts().undecoded);
  for (uint32_t i = 0; i < list.size(); ++i) {
    const shaderlist::Program& p = list[i];
    printf("P %016llx fog%d af%u count%u lit%d st=", (unsigned long long)p.glsl_hash, p.c.fog ? 1 : 0,
           p.alpha_func, p.count, p.c.lit ? 1 : 0);
    const uint8_t* b = reinterpret_cast<const uint8_t*>(p.c.stage);
    for (size_t k = 0; k < sizeof p.c.stage; ++k) printf("%02x", b[k]);
    printf(" src=%08x bi=%02x%02x tx=%016llx\n", p.c.sources, p.c.buffer_input[0],
           p.c.buffer_input[1],
           (unsigned long long)(p.textures != nullptr ? fnv(p.textures, strlen(p.textures)) : 0));
  }
  return 0;
}
