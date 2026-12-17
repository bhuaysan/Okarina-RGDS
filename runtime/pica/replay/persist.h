// Streams the CPU writes while the GPU reads, without a GL call per write (the Adreno path).
//
// pipeline.cpp writes a draw's indices, vertices and instances' uniforms through glMapBufferRange
// with GL_MAP_UNSYNCHRONIZED_BIT. The Adreno driver of the RG DDS does not do that for nothing:
// in a scene with many instanced draws (a played recording, guest frames 17020-17680, 2026-12-17)
// write_instances() took 78 % of the render thread's CPU, in a memcpy and an ioctl below the GL
// call, 153 us a draw call, and the game ran at 80 % of real time.
// ASSUMPTION: the driver gives a buffer the GPU still reads a new store there and copies the old
// one; a profile with those copies and the ring in use would prove it wrong. With the ring the same
// scene took 28 us a draw call and ran at full speed.
//
// So there a stream is a ring of buffers with immutable storage, mapped once for good
// (GL_MAP_PERSISTENT_BIT, GL_MAP_COHERENT_BIT: GL_EXT_buffer_storage). A full buffer is left
// behind a fence, and the next one is written once its own fence says the GPU is done with it.
#pragma once

#include <stdint.h>

namespace persist {

enum class Mode {
  kAuto,  // a ring on Adreno with GL_EXT_buffer_storage, else none (the default)
  kOff,   // none on every driver
  kOn,    // a ring on every driver with the extension, for tests
};
extern Mode mode;

// Whether the streams are rings here. A context must be current; the driver is looked up once.
bool wanted();

class Ring {
 public:
  static constexpr int kBuffers = 3;
  // Makes the buffers, `bytes` each, all mapped. False when GL refuses one: nothing is kept, no GL
  // error is left pending, and the caller streams without a ring.
  bool make(uint32_t bytes);
  void drop();
  bool made() const { return map_[0] != nullptr; }
  // The buffer being written, and its memory.
  uint32_t name() const { return name_[at_]; }
  uint8_t* map() const { return map_[at_]; }
  // Leaves the buffer for the next one: every GL call that reads it must have been made. False
  // when the wait for the next one fails; the ring then stays at the buffer it was at.
  bool next();

 private:
  uint32_t name_[kBuffers] = {};
  uint8_t* map_[kBuffers] = {};
  void* fence_[kBuffers] = {};  // GLsync: the last calls that read the buffer
  int at_ = 0;
};

}  // namespace persist
