// persist.h's ring. Spec: GL_EXT_buffer_storage, Khronos OpenGL ES registry.
#include "persist.h"

#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <stdio.h>
#include <string.h>

namespace persist {

Mode mode = Mode::kAuto;

namespace {
struct Driver {
  PFNGLBUFFERSTORAGEEXTPROC storage;
  bool adreno;
};
const Driver& driver() {
  static const Driver d = [] {
    Driver r = {nullptr, false};
    const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    if (ext != nullptr && strstr(ext, "GL_EXT_buffer_storage") != nullptr)
      r.storage = reinterpret_cast<PFNGLBUFFERSTORAGEEXTPROC>(eglGetProcAddress("glBufferStorageEXT"));
    r.adreno = renderer != nullptr && strstr(renderer, "Adreno") != nullptr;
    return r;
  }();
  return d;
}
}  // namespace

bool wanted() {
  return mode != Mode::kOff && driver().storage != nullptr && (mode == Mode::kOn || driver().adreno);
}

bool Ring::make(uint32_t bytes) {
  // GL_COPY_WRITE_BUFFER: no draw reads it, so no binding of the renderer's changes.
  constexpr GLbitfield kFlags =
      GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT_EXT | GL_MAP_COHERENT_BIT_EXT;
  glGenBuffers(kBuffers, name_);
  for (int i = 0; i < kBuffers; ++i) {
    glBindBuffer(GL_COPY_WRITE_BUFFER, name_[i]);
    driver().storage(GL_COPY_WRITE_BUFFER, GLsizeiptr(bytes), nullptr, kFlags);
    map_[i] = static_cast<uint8_t*>(
        glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, GLsizeiptr(bytes), kFlags));
    if (map_[i] == nullptr) {
      drop();
      // Ours, not a draw's: the caller goes on without a ring.
      while (glGetError() != GL_NO_ERROR) {
      }
      fprintf(stderr, "pica-replay: no persistent buffers of %u bytes: streams mapped per draw\n", bytes);
      return false;
    }
  }
  glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
  return true;
}

void Ring::drop() {
  // Deleting a mapped buffer unmaps it; GL keeps the store for the calls already made.
  if (name_[0] != 0) glDeleteBuffers(kBuffers, name_);
  for (int i = 0; i < kBuffers; ++i) {
    if (fence_[i] != nullptr) glDeleteSync(static_cast<GLsync>(fence_[i]));
    name_[i] = 0, map_[i] = nullptr, fence_[i] = nullptr;
  }
  at_ = 0;
}

bool Ring::next() {
  const int to = (at_ + 1) % kBuffers;
  if (fence_[to] != nullptr) {
    const GLsync f = static_cast<GLsync>(fence_[to]);
    // 2 s: the GPU has a whole buffer of draws less than that behind, or it hangs.
    const GLenum r = glClientWaitSync(f, GL_SYNC_FLUSH_COMMANDS_BIT, 2000000000u);
    if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) return false;
    glDeleteSync(f);
    fence_[to] = nullptr;
  }
  fence_[at_] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  if (fence_[at_] == nullptr) return false;
  at_ = to;
  return true;
}

}  // namespace persist
