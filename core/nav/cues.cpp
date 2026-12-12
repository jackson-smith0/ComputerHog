#include "core/nav/cues.hpp"

#include <algorithm>
#include <optional>
#include <cmath>

#include "core/nav/polyline.hpp"

namespace hog {
namespace {

constexpr double kSimplifyM = 5;
constexpr double kWindowM = 30;
constexpr double kTurnDeg = 35;
constexpr double kSlightDeg = 60;
constexpr double kSharpDeg = 135;
constexpr double kUTurnDeg = 165;
constexpr double kMergeM = 40;
constexpr double kMergeSpanM = 80;  // a merged run of bends is never longer than this
constexpr double kPi = 3.14159265358979323846;

struct Line {
  std::vector<XY> xy;
  std::vector<double> dist;

  XY at(double d) const {
    d = std::clamp(d, 0.0, dist.back());
    const auto it = std::upper_bound(dist.begin(), dist.end(), d);
    const std::size_t i = it == dist.begin() ? 0 : std::min<std::size_t>(it - dist.begin() - 1, dist.size() - 2);
    const double seg = dist[i + 1] - dist[i];
    const double t = seg > 0 ? (d - dist[i]) / seg : 0;
    return {xy[i].x + (xy[i + 1].x - xy[i].x) * t, xy[i].y + (xy[i + 1].y - xy[i].y) * t};
  }
};

double bearing(XY a, XY b) { return std::atan2(b.x - a.x, b.y - a.y) * 180.0 / kPi; }

// Signed turn at the route between distances `from` and `to`, the bearings measured over
// `window` metres on either side: positive is right.
double turn_deg(const Line& l, double from, double to, double window = kWindowM) {
  const double before = bearing(l.at(from - window), l.at(from));
  const double after = bearing(l.at(to), l.at(to + window));
  double d = after - before;
  while (d > 180) d -= 360;
  while (d <= -180) d += 360;
  return d;
}

CueKind classify(double deg) {
  const double a = std::abs(deg);
  const bool right = deg > 0;
  if (a > kUTurnDeg) return CueKind::kUTurn;
  if (a > kSharpDeg) return right ? CueKind::kSharpRight : CueKind::kSharpLeft;
  if (a < kSlightDeg) return right ? CueKind::kSlightRight : CueKind::kSlightLeft;
  return right ? CueKind::kRight : CueKind::kLeft;
}

}  // namespace

std::vector<Cue> compute_cues(const std::vector<CoursePoint>& pts) {
  std::vector<Cue> out;
  if (pts.size() < 2) return out;
  const LocalFrame frame(pts.front().pos);
  Line line;
  for (const auto& p : pts) {
    line.xy.push_back(frame.to_xy(p.pos));
    line.dist.push_back(p.dist_m);
  }
  const double length = line.dist.back();

  struct Candidate {
    double dist;
    double deg;
  };
  std::vector<Candidate> cands;
  const auto keep = douglas_peucker(line.xy, kSimplifyM);
  for (std::size_t k = 1; k + 1 < keep.size(); ++k) {
    const double d = line.dist[keep[k]];
    // Within one window of either end the bearing is measured over less than 30 m and
    // jitter reads as a turn.
    if (d < kWindowM || d > length - kWindowM) continue;
    const double deg = turn_deg(line, d, d);
    if (std::abs(deg) >= kTurnDeg) cands.push_back({d, deg});
  }

  // Merge runs of candidates closer than kMergeM; the combined turn is measured across the run.
  for (std::size_t chain = 0; chain < cands.size();) {
    // The whole chain of close bends...
    std::size_t chain_end = chain;
    while (chain_end + 1 < cands.size() && cands[chain_end + 1].dist - cands[chain_end].dist <= kMergeM) ++chain_end;
    const bool long_chain = cands[chain_end].dist - cands[chain].dist > kMergeSpanM;
    // ...is cued in runs no longer than kMergeSpanM, so on a winding road the cue stays where
    // the rider turns. In a long chain, a run is a turn only if the road keeps a new direction,
    // measured over kMergeSpanM either side, and turns more than slightly: a zigzag that weaves
    // about a straight line cues nothing.
    // Two neighbouring runs can both see one real turn in their 80 m windows: of neighbours
    // turning the same way, only the one at the sharpest bend is kept. In a long chain the cue
    // goes at the run's sharpest bend that way.
    std::optional<double> last_peak;  // the previous run's cue in this chain, if it had one
    for (std::size_t i = chain; i <= chain_end;) {
      std::size_t j = i;
      while (j < chain_end && cands[j + 1].dist - cands[i].dist <= kMergeSpanM) ++j;
      const double deg = long_chain ? turn_deg(line, cands[i].dist, cands[j].dist, kMergeSpanM)
                                    : (j == i ? cands[i].deg : turn_deg(line, cands[i].dist, cands[j].dist));
      double at = cands[i].dist;
      if (j > i) at = (cands[i].dist + cands[j].dist) / 2;
      double peak = deg;
      if (long_chain) {
        std::size_t k_best = i;
        for (std::size_t k = i; k <= j; ++k) {
          if ((cands[k].deg > 0) == (deg > 0) && std::abs(cands[k].deg) > std::abs(cands[k_best].deg)) k_best = k;
        }
        at = cands[k_best].dist;
        peak = cands[k_best].deg;
      }
      if (std::abs(deg) >= (long_chain ? kSlightDeg : kTurnDeg) && at < length - 1.0) {
        if (last_peak && (*last_peak > 0) == (deg > 0)) {
          if (std::abs(peak) > std::abs(*last_peak)) {
            out.back() = {at, classify(deg), {}};
            last_peak = peak;
          }
        } else {
          out.push_back({at, classify(deg), {}});
          last_peak = peak;
        }
      } else {
        last_peak.reset();
      }
      i = j + 1;
    }
    chain = chain_end + 1;
  }
  out.push_back({length, CueKind::kFinish, {}});
  return out;
}

void ensure_cues(Course& c) {
  if (c.cues_from_file || c.cues_computed) return;
  // Places from the file (water, a summit) stay, between the computed turns.
  std::vector<Cue> places;
  for (Cue& q : c.cues) {
    if (q.kind != CueKind::kFinish) places.push_back(std::move(q));
  }
  c.cues = compute_cues(c.pts);
  for (Cue& q : places) c.cues.push_back(std::move(q));
  std::stable_sort(c.cues.begin(), c.cues.end(), [](const Cue& a, const Cue& b) { return a.dist_m < b.dist_m; });
  c.cues_computed = true;
}

}  // namespace hog
