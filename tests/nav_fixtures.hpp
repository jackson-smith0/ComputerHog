#pragma once

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/nav/course.hpp"

// Helpers for the navigation fixtures written by tools/fixtures/make_nav_fixtures.py.
namespace navfix {

inline std::vector<std::uint8_t> read(const std::string& name) {
  std::ifstream in(std::string(HOG_FIXTURE_DIR) + "/" + name, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

inline std::string read_text(const std::string& name) {
  const auto b = read(name);
  return {b.begin(), b.end()};
}

struct ExpectedCue {
  double dist_m;
  hog::CueKind kind;
};

// Same list as tests/fixtures/nav_route_cues.json.
inline const std::vector<ExpectedCue>& route_cues() {
  using K = hog::CueKind;
  static const std::vector<ExpectedCue> cues = {
      {4400, K::kRight},      {7400, K::kLeft},  {9900, K::kSlightRight}, {12400, K::kSharpLeft},
      {14400, K::kUTurn},     {14800, K::kRight}, {17800, K::kLeft},      {21000, K::kFinish}};
  return cues;
}

inline constexpr double kRouteLength = 21000;
inline constexpr float kRouteAscent = 116;

}  // namespace navfix
