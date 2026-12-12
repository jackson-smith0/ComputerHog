#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "hal/mem_storage.hpp"

namespace hog::test {

// A whole 30 minute ride recorded from the synthetic GPX, as the recorder saves it. Built once.
const std::vector<std::uint8_t>& recorded_ride();

// Storage forwarding to MemStorage that counts read and read_at calls.
class CountingStorage : public MemStorage {
 public:
  std::optional<std::vector<std::uint8_t>> read(std::string_view p) override {
    ++reads;
    return MemStorage::read(p);
  }
  std::optional<std::vector<std::uint8_t>> read_at(std::string_view p, std::size_t o,
                                                   std::size_t n) override {
    ++read_ats;
    if (p.size() > 4 && p.substr(p.size() - 4) == ".fit") ++fit_read_ats;
    return MemStorage::read_at(p, o, n);
  }
  int reads = 0, read_ats = 0;
  int fit_read_ats = 0;  // read_at calls on ride files
};

}  // namespace hog::test
