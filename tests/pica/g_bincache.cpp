// The program-binary cache (round 123; runtime/pica/replay/fshader.h, set_binary_dir; vshader.h,
// set_lazy): with a directory, a program linked from source is saved there and a new cache (a new
// run) loads it without compiling the vertex shader; a binary the driver refuses, or a file cut
// short, is linked from source again and rewritten; another source is another file; without a
// directory nothing is written. On the headless GLES context of tests/pica (Mesa); the cost it
// saves is the RG DS's (fshader.h).
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "egl.h"
#include "fshader.h"
#include "glsl_test.h"

using namespace vt;

namespace {

// MOV o0, v0; MOV o1, c0; END (descriptor 0 = .xyzw).
const uint32_t kCode[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), c(0), 0, 0), kEnd};

uint32_t files(const char* dir) {
  uint32_t n = 0;
  DIR* d = opendir(dir);
  if (d == nullptr) return 0;
  while (const dirent* e = readdir(d)) n += strstr(e->d_name, ".bin") != nullptr;
  closedir(d);
  return n;
}

bool compiled(GLuint shader) {
  GLint ok = GL_FALSE;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  return ok == GL_TRUE;
}

bool linked(GLuint program) {
  GLint ok = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &ok);
  return ok == GL_TRUE && glGetUniformLocation(program, "c") >= 0;
}

// One lookup through a fresh pair of caches (a new run): the program, and whether its vertex
// shader was compiled for it.
struct Got {
  uint32_t stop;
  GLuint program;
  bool vs_compiled;
};
Got lookup(const pica::Gpu& g, uint32_t alpha_func) {
  static vshader::Cache* vc[16];
  static fshader::Cache* fc[16];
  static int n = 0;
  vc[n] = new vshader::Cache;   // kept: their programs stay alive for the checks
  fc[n] = new fshader::Cache;
  vc[n]->set_lazy(true);
  pica::VshConfig v;
  pica::Combiner c;
  CHECK(pica::vsh_config(g, &v) == pica::kNumRegs && pica::combiner_config(g, &c) == pica::kNumRegs);
  uint32_t shader, inputs;
  CHECK(vc[n]->get(g, v, &shader, &inputs) == pica::kNumRegs);
  Got r = {};
  uint32_t program = 0;
  r.stop = fc[n]->get(c, v, shader, nullptr, &program, uint8_t(alpha_func), false, vc[n]);
  r.program = program;
  r.vs_compiled = compiled(shader);
  ++n;
  return r;
}

}  // namespace

int main(int argc, char** argv) {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  char dir[] = "/tmp/g_bincache-XXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  (void)argc, (void)argv;
  GLint formats = 0;
  glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
  printf("GL_NUM_PROGRAM_BINARY_FORMATS %d\n", formats);
  CHECK(formats > 0);
  pica::Gpu g;
  const uint32_t d = desc(kAll);
  load(g, kCode, sizeof kCode / 4, &d, 1);
  uniform(g, 0, 1, 0.5f, 0.25f, 1);
  config(g, 0, 0, 2, kMap);

  fshader::set_binary_dir(dir);
  // A first run: linked from source (the vertex shader compiled for it), the binary saved.
  Got a = lookup(g, 1);
  CHECK(a.stop == pica::kNumRegs && linked(a.program) && a.vs_compiled && files(dir) == 1);
  // A second run: the program from the binary, the vertex shader never compiled, no new file.
  Got b = lookup(g, 1);
  CHECK(b.stop == pica::kNumRegs && linked(b.program) && !b.vs_compiled && files(dir) == 1);
  // Another fragment source (alpha test function 2): another program, another file.
  Got e = lookup(g, 2);
  CHECK(e.stop == pica::kNumRegs && linked(e.program) && e.vs_compiled && files(dir) == 2);
  // A file cut short: linked from source again and rewritten whole, then loaded again.
  DIR* dd = opendir(dir);
  char path[512] = "";
  while (const dirent* f = readdir(dd))
    if (strstr(f->d_name, ".bin") != nullptr) snprintf(path, sizeof path, "%s/%s", dir, f->d_name);
  closedir(dd);
  struct stat st;
  CHECK(stat(path, &st) == 0 && st.st_size > 16);
  const off_t whole = st.st_size;
  CHECK(truncate(path, 20) == 0);
  Got h = lookup(g, 1), k = lookup(g, 2);
  CHECK(h.stop == pica::kNumRegs && linked(h.program) && k.stop == pica::kNumRegs && linked(k.program));
  CHECK(h.vs_compiled != k.vs_compiled);   // the one cut short linked, the other loaded
  CHECK(stat(path, &st) == 0 && st.st_size == whole);
  Got m = lookup(g, 1);
  CHECK(linked(m.program) && !m.vs_compiled);
  // A binary the driver refuses (its bytes changed after the header): linked from source.
  FILE* f = fopen(path, "r+b");
  CHECK(f != nullptr && fseek(f, 40, SEEK_SET) == 0);
  for (int i = 0; i < 64; ++i) fputc(0x5A, f);
  fclose(f);
  Got q = lookup(g, 1), q2 = lookup(g, 2);
  CHECK(linked(q.program) && linked(q2.program) && q.vs_compiled != q2.vs_compiled);
  CHECK(glGetError() == GL_NO_ERROR);
  // No directory: nothing written.
  fshader::set_binary_dir(nullptr);
  CHECK(!fshader::binary_dir_set());
  Got z = lookup(g, 3);
  CHECK(linked(z.program) && z.vs_compiled && files(dir) == 2);
  DIR* rd = opendir(dir);
  while (const dirent* x = readdir(rd)) {
    if (x->d_name[0] == '.') continue;
    snprintf(path, sizeof path, "%s/%s", dir, x->d_name);
    unlink(path);
  }
  closedir(rd);
  rmdir(dir);
  return pass("bincache");
}
