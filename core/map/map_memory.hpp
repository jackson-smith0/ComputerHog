#pragma once

#include <cstddef>
#include <string>

// Where the map keeps its large buffers (decoded tiles). On the device these belong in PSRAM:
// small blocks would otherwise land in the internal RAM that Wi-Fi and Bluetooth need.
namespace hog {

struct MapMemory {
  void* (*alloc)(std::size_t bytes) = nullptr;  // nullptr: plain malloc
  void (*release)(void* p) = nullptr;
};

// Set once at boot, before any map is opened.
void set_map_memory(MapMemory m);

void* map_alloc(std::size_t bytes);
void map_release(void* p);

template <class T>
struct MapAllocator {
  using value_type = T;
  MapAllocator() = default;
  template <class U>
  MapAllocator(const MapAllocator<U>&) {}
  T* allocate(std::size_t n) { return static_cast<T*>(map_alloc(n * sizeof(T))); }
  void deallocate(T* p, std::size_t) { map_release(p); }
  template <class U>
  bool operator==(const MapAllocator<U>&) const { return true; }
};

using MapString = std::basic_string<char, std::char_traits<char>, MapAllocator<char>>;

}  // namespace hog
