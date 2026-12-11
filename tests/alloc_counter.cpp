#include "alloc_counter.hpp"

#include <cstdlib>
#include <new>

namespace {
std::size_t g_live = 0;
std::size_t g_peak = 0;
std::size_t g_count = 0;
constexpr std::size_t kHeader = alignof(std::max_align_t);

void* take(std::size_t n) {
  auto* p = static_cast<unsigned char*>(std::malloc(n + kHeader));
  if (p == nullptr) std::abort();
  *reinterpret_cast<std::size_t*>(p) = n;
  g_live += n;
  ++g_count;
  if (g_live > g_peak) g_peak = g_live;
  return p + kHeader;
}

void give(void* q) noexcept {
  if (q == nullptr) return;
  auto* p = static_cast<unsigned char*>(q) - kHeader;
  g_live -= *reinterpret_cast<std::size_t*>(p);
  std::free(p);
}
}  // namespace

namespace alloc {
std::size_t live() { return g_live; }
std::size_t peak() { return g_peak; }
std::size_t count() { return g_count; }
void reset_peak() { g_peak = g_live; }
}  // namespace alloc

void* operator new(std::size_t n) { return take(n); }
void* operator new[](std::size_t n) { return take(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return take(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return take(n); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, std::size_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t) noexcept { give(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { give(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { give(p); }
