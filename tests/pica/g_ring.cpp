// The persistent stream ring (runtime/pica/replay/persist.h) on the host's GLES: not wanted on
// Mesa by default or with kOff, wanted with kOn; each buffer's bytes reach GL, over more turns than
// the ring has buffers and with copies of the earlier ones still to run; a size GL refuses gives no
// ring and leaves no GL error. The renderer drawn through it: run.sh, job ring.
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <string.h>

#include "egl.h"
#include "persist.h"
#include "vsh_test.h"

using namespace vt;

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES context: %s\n", why);
  CHECK(opened);
  CHECK(!persist::wanted());
  persist::mode = persist::Mode::kOff;
  CHECK(!persist::wanted());
  persist::mode = persist::Mode::kOn;
  CHECK(persist::wanted());

  constexpr uint32_t kBytes = 1u << 16;
  constexpr int kTurns = 3 * persist::Ring::kBuffers + 1;
  persist::Ring r;
  CHECK(!r.made());
  CHECK(r.make(kBytes) && r.made());
  GLuint out;
  glGenBuffers(1, &out);
  glBindBuffer(GL_COPY_WRITE_BUFFER, out);
  glBufferData(GL_COPY_WRITE_BUFFER, GLsizeiptr(kBytes) * kTurns, nullptr, GL_STREAM_READ);
  uint32_t first = 0;
  for (int t = 0; t < kTurns; ++t) {
    if (t == 0) first = r.name();
    CHECK((r.name() == first) == (t % persist::Ring::kBuffers == 0));
    memset(r.map(), 0x11 + t, kBytes);
    glBindBuffer(GL_COPY_READ_BUFFER, r.name());
    glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, GLintptr(kBytes) * t, kBytes);
    CHECK(r.next());
  }
  const uint8_t* got = static_cast<const uint8_t*>(
      glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, GLsizeiptr(kBytes) * kTurns, GL_MAP_READ_BIT));
  CHECK(got != nullptr);
  uint32_t wrong = 0;
  for (uint32_t i = 0; got != nullptr && i < kBytes * kTurns; ++i) wrong += got[i] != 0x11 + i / kBytes;
  CHECK(wrong == 0);
  glUnmapBuffer(GL_COPY_WRITE_BUFFER);
  r.drop();
  CHECK(!r.made() && glGetError() == GL_NO_ERROR);

  persist::Ring none;
  CHECK(!none.make(0) && !none.made() && glGetError() == GL_NO_ERROR);
  return pass("ring");
}
