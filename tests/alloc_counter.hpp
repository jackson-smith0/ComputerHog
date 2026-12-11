#pragma once

#include <cstddef>

// Heap use seen by the test binary's replacement operator new (alloc_counter.cpp): bytes live
// now, the most live at once since reset_peak(), and how many allocations were made.
namespace alloc {
std::size_t live();
std::size_t peak();
std::size_t count();
void reset_peak();
}  // namespace alloc
