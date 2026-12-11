#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/util/geo.hpp"

namespace hog {

enum class CueKind {
  kLeft, kRight, kSlightLeft, kSlightRight, kSharpLeft, kSharpRight, kUTurn,
  kStraight, kSummit, kFood, kWater, kDanger, kGeneric, kFinish
};

struct CoursePoint {
  LatLon pos{0, 0};
  std::optional<float> ele_m;
  double dist_m = 0;  // along the route from its start
};

struct Cue {
  double dist_m = 0;
  CueKind kind = CueKind::kGeneric;
  std::string note;
};

// Left, right, slight, sharp, u-turn or straight on: a direction, not a place.
inline bool is_turn(CueKind k) { return k <= CueKind::kStraight; }

// A route to follow, from a GPX, TCX or FIT course file.
struct Course {
  std::string name;
  std::vector<CoursePoint> pts;
  std::vector<Cue> cues;      // sorted by distance
  bool cues_from_file = false;  // the file gave turn cues (places such as water alone do not)
  bool cues_computed = false;   // ensure_cues() added turns computed from the shape
  bool has_elevation = false;

  double length_m() const { return pts.empty() ? 0 : pts.back().dist_m; }
  float total_ascent_m() const;
};

enum class CourseFormat { kGpx, kTcx, kFit };

std::optional<CourseFormat> sniff_course_format(std::span<const std::uint8_t> bytes);

// Any supported format. Nothing when the file can't be read or has fewer than 2 points.
std::optional<Course> parse_course(std::span<const std::uint8_t> bytes, std::string fallback_name);
std::optional<Course> parse_course_gpx(std::string_view xml);
std::optional<Course> parse_course_tcx(std::string_view xml);
std::optional<Course> parse_course_fit(std::span<const std::uint8_t> bytes);
// The cue for a FIT course_point type (field 5 of message 32); unknown types are generic.
CueKind cue_kind_from_fit_type(std::uint64_t type);

// A position a route point can have: finite, within +-90 / +-180, and not 0,0 (which broken
// exports write for "unknown").
bool valid_position(LatLon p);

// Drops impossible positions (see valid_position) and non-finite elevations, fills dist_m,
// drops consecutive points under 0.5 m apart, sets has_elevation and fills in elevation for
// points without one, simplifies with Douglas-Peucker 2 m above 100000 points, sorts the cues
// and adds a finish cue to file cues that have none near the end.
void finalize_course(Course& c);

// Distance along the course of the point nearest `p`, and how far `p` is from the route.
struct RouteHit {
  double along_m = 0;
  double off_m = 0;
};
// Only route parts at or beyond `min_along_m` are considered (for cues listed in route order).
RouteHit nearest_on_course(const Course& c, LatLon p, double min_along_m = 0);

// A cue as a file gives it: a position, a basic kind and a note.
struct FileCue {
  LatLon pos;
  CueKind kind;
  std::string note;
};
// Snaps file cues onto a finalized course. Each cue goes to the first pass of the route near it
// (within 30 m) at or after the previous turn cue, which keeps out-and-back routes right; a cue
// with no such pass (places listed out of order, as GPX waypoints often are) goes to the
// nearest pass and does not move the order on. Cues over 30 m from the route are dropped. Sets
// cues_from_file when a turn was placed, and finalizes again.
void place_file_cues(Course& c, const std::vector<FileCue>& cues);

// Refines a basic cue kind from its note: "Slight right", "Sharp left", "U-turn", "Finish".
CueKind refine_cue_kind(CueKind basic, std::string_view note);

}  // namespace hog
