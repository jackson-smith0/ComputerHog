#include "core/map/map_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <span>

#include "core/map/map_style.hpp"

namespace hog {
namespace {

constexpr int kMarginPx = 16;  // ways just outside the screen still reach its edge
constexpr std::uint8_t kMaxRank = 4;

// Whether the first `n` points of `w` form a closed ring.
bool closed(const MapWay& w, std::size_t n) {
  if (n < 4) return false;
  if (!w.e6.empty()) return w.e6[0] == w.e6[2 * n - 2] && w.e6[1] == w.e6[2 * n - 1];
  const LatLon a = w.pts[0], b = w.pts[n - 1];
  return std::abs(a.lat_deg - b.lat_deg) < 1e-7 && std::abs(a.lon_deg - b.lon_deg) < 1e-7;
}

}  // namespace

class MapRenderer::Collector final : public MapWayVisitor {
 public:
  Collector(MapRenderer& r, const MapCamera& cam, bool dark, MapRenderStats& st)
      : r_(r), cam_(cam), dark_(dark), st_(st) {}

  void way(const MapWay& w) override {
    ++st_.ways;
    const std::size_t n = w.size();
    if (w.feature == MapFeature::kNone || n < 2) return;
    const FeatureStyle& s = feature_style(w.feature, dark_);
    if (s.max_m_per_px > 0 && cam_.m_per_px() > s.max_m_per_px) return;
    if (is_area(w.feature)) {
      const std::size_t outer = w.rings.empty() ? n : std::min<std::size_t>(w.rings[0], n);
      if (!closed(w, outer)) return;
    }
    const std::size_t first = r_.pts_.size(), first_ring = r_.rings_.size();
    // Points closer than kMinStepPx to the last one kept add nothing at this scale, so they are
    // dropped; each ring keeps its first and last point, so rings stay closed.
    std::size_t start = 0;
    const std::size_t nrings = w.rings.empty() ? 1 : w.rings.size();
    for (std::size_t r = 0; r < nrings && start < n; ++r) {
      const std::size_t len = w.rings.empty() ? n : std::min<std::size_t>(w.rings[r], n - start);
      const std::size_t ring_at = r_.pts_.size();
      for (std::size_t i = start; i < start + len; ++i) {
        const MapPoint p = point(w, i);
        if (i != start && i + 1 != start + len) {
          const MapPoint& last = r_.pts_.back();
          if (std::abs(p.x - last.x) < kMinStepPx && std::abs(p.y - last.y) < kMinStepPx) continue;
        }
        r_.pts_.push_back(p);
      }
      if (!w.rings.empty()) r_.rings_.push_back(static_cast<std::uint32_t>(r_.pts_.size() - ring_at));
      start += len;
    }
    Way rec{w.feature, static_cast<std::uint32_t>(first),
            static_cast<std::uint32_t>(r_.pts_.size() - first), static_cast<std::uint32_t>(first_ring),
            static_cast<std::uint32_t>(r_.rings_.size() - first_ring)};
    r_.ways_.push_back(rec);
    ++st_.drawn;
    st_.points += rec.n_pts;
  }

 private:
  static constexpr float kMinStepPx = 0.75f;
  MapPoint point(const MapWay& w, std::size_t i) const {
    return w.e6.empty() ? cam_.project(w.pts[i]) : cam_.project_e6(w.e6[2 * i], w.e6[2 * i + 1]);
  }

  MapRenderer& r_;
  const MapCamera& cam_;
  bool dark_;
  MapRenderStats& st_;
};

MapRenderStats MapRenderer::render(MapSource& src, const MapCamera& cam, Canvas565& canvas,
                                   bool dark) {
  MapRenderStats st;
  pts_.clear();
  rings_.clear();
  ways_.clear();
  Collector col(*this, cam, dark, st);
  src.ways_in(cam.visible_box(canvas.width(), canvas.height(), kMarginPx), cam.m_per_px(), col);

  canvas.fill(rgb565(map_palette(dark).land));
  const double ppm = cam.px_per_m();  // per way below, not per point
  for (int pass = 0; pass < static_cast<int>(MapPass::kCount); ++pass) {
    const MapPass p = static_cast<MapPass>(pass);
    for (std::uint8_t rank = 0; rank <= kMaxRank; ++rank) {
      for (const Way& w : ways_) {
        const FeatureStyle& s = feature_style(w.feature, dark);
        const bool casing_pass = p == MapPass::kCasings;
        if (casing_pass ? (s.casing == 0 || s.rank != rank) : (s.pass != p || s.rank != rank))
          continue;
        const std::span<const MapPoint> pts(pts_.data() + w.first_pt, w.n_pts);
        const std::span<const std::uint32_t> rings(rings_.data() + w.first_ring, w.n_rings);
        if (p == MapPass::kAreas) {
          canvas.fill_polygon(pts, rings, rgb565(s.color));
          continue;
        }
        const float width = feature_width_px(s, ppm);
        const float line_w = casing_pass ? width + 2.4f : width;
        const std::uint16_t color = rgb565(casing_pass ? s.casing : s.color);
        const float dash = s.dashed && !casing_pass ? std::max(3.0f, 2.5f * width) : 0;
        const float gap = s.dashed && !casing_pass ? std::max(2.0f, 1.5f * width) : 0;
        std::size_t start = 0;
        const std::size_t n = w.n_rings == 0 ? 1 : w.n_rings;
        for (std::size_t i = 0; i < n && start < pts.size(); ++i) {
          const std::size_t len =
              w.n_rings == 0 ? pts.size() : std::min<std::size_t>(rings[i], pts.size() - start);
          canvas.stroke(pts.subspan(start, len), line_w, color, dash, gap);
          start += len;
        }
      }
    }
  }
  return st;
}

}  // namespace hog
