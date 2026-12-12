#include "core/nav/course.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>

#include "core/nav/polyline.hpp"
#include "core/util/climb_totals.hpp"

namespace hog {
namespace {

constexpr std::size_t kMaxPoints = 100000;
constexpr double kDuplicateM = 0.5;
constexpr double kFinishNearEndM = 30;

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return out;
}

bool starts_with(const std::string& s, std::string_view prefix) { return s.rfind(prefix, 0) == 0; }

// Points with no elevation get it by distance between their neighbours that have one, or
// the nearest one at either end, so every point has elevation once any does.
void fill_elevation(std::vector<CoursePoint>& pts) {
  std::optional<std::size_t> last;
  for (std::size_t i = 0; i < pts.size(); ++i) {
    if (!pts[i].ele_m) continue;
    if (!last) {
      for (std::size_t k = 0; k < i; ++k) pts[k].ele_m = pts[i].ele_m;
    } else if (i > *last + 1) {
      const CoursePoint& a = pts[*last];
      const double span = pts[i].dist_m - a.dist_m;
      for (std::size_t k = *last + 1; k < i; ++k) {
        const double t = span > 0 ? (pts[k].dist_m - a.dist_m) / span : 0;
        pts[k].ele_m = static_cast<float>(*a.ele_m + (*pts[i].ele_m - *a.ele_m) * t);
      }
    }
    last = i;
  }
  if (last) {
    for (std::size_t k = *last + 1; k < pts.size(); ++k) pts[k].ele_m = pts[*last].ele_m;
  }
}

}  // namespace

bool valid_position(LatLon p) {
  return std::isfinite(p.lat_deg) && std::isfinite(p.lon_deg) && std::abs(p.lat_deg) <= 90 &&
         std::abs(p.lon_deg) <= 180 && !(p.lat_deg == 0 && p.lon_deg == 0);
}

float Course::total_ascent_m() const {
  if (!has_elevation) return 0;
  std::vector<float> alts;
  alts.reserve(pts.size());
  for (const auto& p : pts) {
    if (p.ele_m) alts.push_back(*p.ele_m);
  }
  return climb_totals(alts).ascent_m;
}

std::optional<CourseFormat> sniff_course_format(std::span<const std::uint8_t> b) {
  if (b.size() >= 12 && std::memcmp(b.data() + 8, ".FIT", 4) == 0) return CourseFormat::kFit;
  const std::string_view head(reinterpret_cast<const char*>(b.data()), std::min<std::size_t>(b.size(), 2048));
  if (head.find("<TrainingCenterDatabase") != std::string_view::npos) return CourseFormat::kTcx;
  if (head.find("<gpx") != std::string_view::npos) return CourseFormat::kGpx;
  return std::nullopt;
}

std::optional<Course> parse_course(std::span<const std::uint8_t> bytes, std::string fallback_name) {
  const auto fmt = sniff_course_format(bytes);
  if (!fmt) return std::nullopt;
  const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  std::optional<Course> c;
  switch (*fmt) {
    case CourseFormat::kGpx: c = parse_course_gpx(text); break;
    case CourseFormat::kTcx: c = parse_course_tcx(text); break;
    case CourseFormat::kFit: c = parse_course_fit(bytes); break;
  }
  if (!c) return std::nullopt;
  if (c->name.empty()) c->name = std::move(fallback_name);
  return c;
}

void finalize_course(Course& c) {
  // Drops impossible points and repeats in place, so a big route is never copied.
  std::vector<CoursePoint>& pts = c.pts;
  std::size_t kept_n = 0;
  for (std::size_t i = 0; i < pts.size(); ++i) {
    CoursePoint p = pts[i];
    if (!valid_position(p.pos)) continue;
    if (p.ele_m && !std::isfinite(*p.ele_m)) p.ele_m.reset();
    if (kept_n > 0 && haversine_m(pts[kept_n - 1].pos, p.pos) < kDuplicateM) continue;
    pts[kept_n++] = p;
  }
  pts.resize(kept_n);
  if (pts.size() > kMaxPoints) {
    const LocalFrame frame(pts.front().pos);
    std::vector<XY> xy;
    xy.reserve(pts.size());
    for (const auto& p : pts) xy.push_back(frame.to_xy(p.pos));
    std::vector<CoursePoint> kept;
    for (const std::size_t i : douglas_peucker(xy, 2.0)) kept.push_back(pts[i]);
    pts = std::move(kept);
  }
  double d = 0;
  for (std::size_t i = 0; i < pts.size(); ++i) {
    if (i > 0) d += haversine_m(pts[i - 1].pos, pts[i].pos);
    pts[i].dist_m = d;
  }
  c.has_elevation = std::any_of(pts.begin(), pts.end(), [](const CoursePoint& p) { return p.ele_m.has_value(); });
  if (c.has_elevation) fill_elevation(pts);
  std::stable_sort(c.cues.begin(), c.cues.end(), [](const Cue& a, const Cue& b) { return a.dist_m < b.dist_m; });
  if (c.cues_from_file && c.pts.size() >= 2) {
    const bool has_finish = std::any_of(c.cues.begin(), c.cues.end(), [&](const Cue& q) {
      return q.kind == CueKind::kFinish && q.dist_m >= c.length_m() - kFinishNearEndM;
    });
    if (!has_finish) c.cues.push_back({c.length_m(), CueKind::kFinish, {}});
  }
}

RouteHit nearest_on_course(const Course& c, LatLon p, double min_along_m) {
  RouteHit best{0, 1e18};
  if (c.pts.empty()) return best;
  const LocalFrame frame(c.pts.front().pos);
  const XY q = frame.to_xy(p);
  if (c.pts.size() == 1) return {0, haversine_m(c.pts[0].pos, p)};
  XY a = frame.to_xy(c.pts[0].pos);
  for (std::size_t i = 0; i + 1 < c.pts.size(); ++i) {
    const XY b = frame.to_xy(c.pts[i + 1].pos);
    if (c.pts[i + 1].dist_m >= min_along_m) {
      SegmentHit h = nearest_on_segment(a, b, q);
      double along = c.pts[i].dist_m + (c.pts[i + 1].dist_m - c.pts[i].dist_m) * h.t;
      if (along < min_along_m) {
        // Clamp to the allowed part of this segment.
        const double seg = c.pts[i + 1].dist_m - c.pts[i].dist_m;
        const double t = seg > 0 ? (min_along_m - c.pts[i].dist_m) / seg : 1.0;
        const XY at{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        h.dist_m = std::hypot(q.x - at.x, q.y - at.y);
        along = min_along_m;
      }
      if (h.dist_m < best.off_m) {
        best.off_m = h.dist_m;
        best.along_m = along;
      }
    }
    a = b;
  }
  return best;
}

void place_file_cues(Course& c, const std::vector<FileCue>& raw) {
  constexpr double kCueSnapM = 30;
  if (c.pts.size() >= 2) {
    const LocalFrame frame(c.pts.front().pos);
    std::vector<XY> xy;
    xy.reserve(c.pts.size());
    for (const auto& p : c.pts) xy.push_back(frame.to_xy(p.pos));
    struct Pass {
      double along_m;
      double off_m;
    };
    std::vector<Pass> passes;
    double min_along = 0;
    for (const auto& r : raw) {
      if (!valid_position(r.pos)) continue;
      // Each pass of the route by the cue is a local minimum of the distance to it.
      const XY q = frame.to_xy(r.pos);
      passes.clear();
      double prev_off = 1e18;
      std::optional<Pass> falling;  // the current run of segments getting closer
      for (std::size_t i = 0; i + 1 < xy.size(); ++i) {
        const SegmentHit h = nearest_on_segment(xy[i], xy[i + 1], q);
        if (h.dist_m <= prev_off) {
          falling = Pass{c.pts[i].dist_m + (c.pts[i + 1].dist_m - c.pts[i].dist_m) * h.t, h.dist_m};
        } else if (falling) {
          if (falling->off_m <= kCueSnapM) passes.push_back(*falling);
          falling.reset();
        }
        prev_off = h.dist_m;
      }
      if (falling && falling->off_m <= kCueSnapM) passes.push_back(*falling);
      if (passes.empty()) continue;
      const CueKind kind = refine_cue_kind(r.kind, r.note);
      const auto next = std::find_if(passes.begin(), passes.end(),
                                     [&](const Pass& p) { return p.along_m >= min_along - 1.0; });
      double at = 0;
      if (next != passes.end()) {
        at = next->along_m;
        if (is_turn(kind) || kind == CueKind::kFinish) min_along = at;
      } else {
        at = std::min_element(passes.begin(), passes.end(), [](const Pass& a, const Pass& b) {
               return a.off_m < b.off_m;
             })->along_m;
      }
      c.cues.push_back({at, kind, r.note});
    }
  }
  c.cues_from_file = std::any_of(c.cues.begin(), c.cues.end(), [](const Cue& q) { return is_turn(q.kind); });
  finalize_course(c);
}

CueKind refine_cue_kind(CueKind basic, std::string_view note) {
  const std::string n = lower(note);
  if (starts_with(n, "finish") || starts_with(n, "arrive") || starts_with(n, "end of route")) return CueKind::kFinish;
  if (starts_with(n, "u-turn") || starts_with(n, "u turn") || starts_with(n, "make a u") ||
      starts_with(n, "turn around")) {
    return CueKind::kUTurn;
  }
  if (starts_with(n, "slight left") || starts_with(n, "bear left") || starts_with(n, "keep left")) return CueKind::kSlightLeft;
  if (starts_with(n, "slight right") || starts_with(n, "bear right") || starts_with(n, "keep right")) return CueKind::kSlightRight;
  if (starts_with(n, "sharp left")) return CueKind::kSharpLeft;
  if (starts_with(n, "sharp right")) return CueKind::kSharpRight;
  return basic;
}

}  // namespace hog
