#include "core/map/map_memory.hpp"

#include <cstdlib>

namespace hog {
namespace {
MapMemory g_memory;
}

void set_map_memory(MapMemory m) { g_memory = m; }

void* map_alloc(std::size_t bytes) {
  void* p = g_memory.alloc ? g_memory.alloc(bytes) : nullptr;
  if (!p) p = std::malloc(bytes == 0 ? 1 : bytes);
  if (!p) std::abort();  // as operator new does without exceptions
  return p;
}

// Both allocators hand out blocks that free() takes back on the device (heap_caps), so a
// block from the fallback is released the same way.
void map_release(void* p) {
  if (g_memory.release) {
    g_memory.release(p);
  } else {
    std::free(p);
  }
}

}  // namespace hog
