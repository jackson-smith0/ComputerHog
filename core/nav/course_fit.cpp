#include "core/nav/course.hpp"
#include "core/record/fit_reader.hpp"

namespace hog {
namespace {

constexpr double kSemicircleDeg = 180.0 / 2147483648.0;

std::optional<LatLon> position(const FitMessage& m, std::uint8_t lat_field, std::uint8_t lon_field) {
  const auto lat = m.sint(lat_field);
  const auto lon = m.sint(lon_field);
  if (!lat || !lon) return std::nullopt;
  return LatLon{*lat * kSemicircleDeg, *lon * kSemicircleDeg};
}

}  // namespace

// Values from the FIT profile's course_point enum.
CueKind cue_kind_from_fit_type(std::uint64_t type) {
  switch (type) {
    case 1: return CueKind::kSummit;
    case 3: return CueKind::kWater;
    case 4: return CueKind::kFood;
    case 5: return CueKind::kDanger;
    case 6: return CueKind::kLeft;
    case 7: return CueKind::kRight;
    case 8: return CueKind::kStraight;
    case 16: return CueKind::kLeft;   // left_fork
    case 17: return CueKind::kRight;  // right_fork
    case 19: return CueKind::kSlightLeft;
    case 20: return CueKind::kSharpLeft;
    case 21: return CueKind::kSlightRight;
    case 22: return CueKind::kSharpRight;
    case 23: return CueKind::kUTurn;
    default: return CueKind::kGeneric;
  }
}

std::optional<Course> parse_course_fit(std::span<const std::uint8_t> bytes) {
  Course c;
  std::vector<FileCue> file_cues;
  struct DistanceCue {
    double dist_m;
    CueKind kind;
    std::string note;
  };
  std::vector<DistanceCue> distance_only;
  const FitWalk w = fit_walk(bytes, [&](const FitMessage& m) {
    switch (m.global) {
      case 31:  // course
        if (auto n = m.str(5)) c.name = *n;
        break;
      case 20: {  // record
        const auto pos = position(m, 0, 1);
        if (!pos) break;
        CoursePoint p;
        p.pos = *pos;
        if (auto a = m.uint(78)) {
          p.ele_m = static_cast<float>(*a / 5.0 - 500.0);
        } else if (auto a2 = m.uint(2)) {
          p.ele_m = static_cast<float>(*a2 / 5.0 - 500.0);
        }
        c.pts.push_back(p);
        break;
      }
      case 32: {  // course_point
        std::string note = m.str(6).value_or("");
        const CueKind kind = cue_kind_from_fit_type(m.uint(5).value_or(0));
        if (const auto pos = position(m, 2, 3)) {
          file_cues.push_back({*pos, kind, std::move(note)});
        } else if (const auto d = m.uint(4)) {
          distance_only.push_back({static_cast<double>(*d) / 100.0, refine_cue_kind(kind, note), note});
        }
        break;
      }
      default:
        break;
    }
  });
  if (!w.header_ok) return std::nullopt;
  finalize_course(c);
  if (c.pts.size() < 2) return std::nullopt;
  for (auto& d : distance_only) c.cues.push_back({d.dist_m, d.kind, std::move(d.note)});
  place_file_cues(c, file_cues);
  return c;
}

}  // namespace hog
