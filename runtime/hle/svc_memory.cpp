// svc 0x01 ControlMemory (docs/overnight/018-control-memory.md). Operation word,
// regions and permissions: docs/reference/Memory Management - 3dbrew.html; the two regions:
// docs/reference/Memory layout - 3dbrew.html. The game's own two start-up calls are quoted
// in that card; every other shape of request stops the process rather than being guessed.
#include <sys/mman.h>

#include "handles.h"
#include "ipc.h"
#include "svc_handlers.h"

constexpr uint32_t kHeapBase = 0x08000000, kHeapEnd = 0x10000000;       // 3dbrew "Memory layout"
constexpr uint32_t kLinearBase = 0x14000000, kLinearEnd = 0x1C000000;
static uint32_t g_linear_next = kLinearBase;   // linear allocations are handed out upwards

// Every linear allocation lies below this address (ipc.h; read by capture.cpp).
uint32_t linear_heap_end() { return g_linear_next; }
// A savestate's load (state.cpp): where the next linear allocation goes, as the save found it.
void linear_heap_end_set(uint32_t end) { g_linear_next = end; }

// svc 0x01 ControlMemory. In: r0 operation, r1 addr0, r2 addr1, r3 size, r4 permissions.
// Out: r0 result, r1 address.
void svc_control_memory(GuestCpu* cpu) {
  const uint32_t op = cpu->r[0];
  uint32_t addr = cpu->r[1];
  const uint32_t size = cpu->r[3];
  const uint32_t action = op & 0xFF;
  const bool linear = (op & 0x10000u) != 0;

  if ((op & ~0x100FFu) != 0 || (action != 1 && action != 3)) {
    hle_stop("ControlMemory operation 0x%08x", unsigned(op));
  }
  if (size == 0 || size % 0x1000 != 0) {
    hle_stop("ControlMemory size 0x%08x", unsigned(size));
  }

  if (action == 3) {  // commit
    const uint32_t perm = cpu->r[4];
    if (perm != 1 && perm != 3) {
      hle_stop("ControlMemory permissions %u", unsigned(perm));
    }
    const int prot = (perm == 3) ? (PROT_READ | PROT_WRITE) : PROT_READ;
    if (!linear) {
      // Never compute addr + size: the range test must not be able to overflow.
      if (addr % 0x1000 != 0 || addr < kHeapBase || size > kHeapEnd - kHeapBase ||
          addr > kHeapEnd - size) {
        hle_stop("ControlMemory heap range 0x%08x+0x%08x", unsigned(addr), unsigned(size));
      }
    } else {
      if (addr != 0) {
        hle_stop("ControlMemory linear at a fixed address 0x%08x", unsigned(addr));
      }
      addr = g_linear_next;
      if (size > kLinearEnd - addr) {
        hle_stop("ControlMemory linear heap exhausted");
      }
    }
    // The main stack sits at the top of the heap region; this is what protects it.
    if (!guest_range_free(addr, size)) {
      hle_stop("ControlMemory overlaps mapped memory at 0x%08x", unsigned(addr));
    }
    void* mapped = mmap(reinterpret_cast<void*>(addr), size, prot,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (reinterpret_cast<uint32_t>(mapped) != addr) {
      hle_stop("ControlMemory mmap failed");
    }
    guest_range_add(addr, size, perm == 3);
    guest_commit_add(int32_t(size));
    cpu->r[0] = kResultSuccess;
    cpu->r[1] = addr;
    if (linear) g_linear_next += size;
  } else {  // free (action == 1)
    // Only the heap and the linear heap may be freed. Without this test the game could
    // "free" the program image or the system pages, which the loader also registered.
    if (!((addr >= kHeapBase && size <= kHeapEnd - kHeapBase && addr <= kHeapEnd - size) ||
          (addr >= kLinearBase && size <= kLinearEnd - kLinearBase &&
           addr <= kLinearEnd - size))) {
      hle_stop("ControlMemory free outside the heap 0x%08x+0x%08x", unsigned(addr),
               unsigned(size));
    }
    // Only memory this call committed: a range the loader registered is refused here.
    if (!guest_range_remove(addr, size)) {
      hle_stop("ControlMemory free of a range that was not committed 0x%08x+0x%08x",
               unsigned(addr), unsigned(size));
    }
    // Give the pages back to the reservation without munmap: a hole is something else
    // could be mapped into.
    mmap(reinterpret_cast<void*>(addr), size, PROT_NONE,
         MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
    guest_commit_add(-int32_t(size));
    cpu->r[0] = kResultSuccess;
    cpu->r[1] = addr;
  }
}

// svc 0x1F MapMemoryBlock (docs/overnight/036-map-memory-block.md). In: r0 block handle, r1
// address, r2 this process's permissions, r3 the other process's permissions
// (docs/reference/SVC - 3dbrew.html). Out: r0 result. The only blocks are the one GSP hands
// out (RegisterInterruptRelayQueue) and the one HID hands out (GetIPCHandles); the game maps
// each once, the other permissions DONTCARE (site 0x0030DD34): GSP's at 0x10000000, read-write,
// HID's read-only (docs/overnight/046-hid-shared-memory.md). Each block says which permission
// it is mapped with (KObject::c). The memory is anonymous, starts as zeros (ledgers A53, A66)
// and is mapped at the game's address; the block keeps that address so that its owner reaches
// the same memory. Every other shape of request stops.
void svc_map_memory_block(GuestCpu* cpu) {
  constexpr uint32_t kSharedBase = 0x10000000, kSharedEnd = 0x14000000;   // Memory layout
  constexpr uint32_t kDontCare = 0x10000000;   // Memory Management, enum MemoryPermission
  KObject* block = handle_get(cpu->r[0], ObjKind::memory_block);
  const uint32_t addr = cpu->r[1];
  if (block == nullptr) hle_stop("MapMemoryBlock handle 0x%08x", unsigned(cpu->r[0]));
  if (block->b != 0) hle_stop("MapMemoryBlock of a block mapped at 0x%08x", unsigned(block->b));
  if (cpu->r[2] != block->c || cpu->r[3] != kDontCare)
    hle_stop("MapMemoryBlock permissions 0x%x 0x%08x", unsigned(cpu->r[2]), unsigned(cpu->r[3]));
  const uint32_t size = block->a;
  // Never compute addr + size: the range test must not be able to overflow.
  if (addr % 0x1000 != 0 || addr < kSharedBase || addr > kSharedEnd - size ||
      !guest_range_free(addr, size))
    hle_stop("MapMemoryBlock at 0x%08x+0x%08x", unsigned(addr), unsigned(size));
  const int prot = block->c == 3 ? PROT_READ | PROT_WRITE : PROT_READ;   // 3 RW, 1 R
  void* mapped = mmap(reinterpret_cast<void*>(addr), size, prot,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (reinterpret_cast<uint32_t>(mapped) != addr) hle_stop("MapMemoryBlock mmap failed");
  guest_range_add(addr, size, block->c == 3);
  block->b = addr;
  cpu->r[0] = kResultSuccess;
}
