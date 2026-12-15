#include "core/map/raster.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace hog {
namespace {

// Clips the segment a + t (b - a), t in [0, 1], to the box. Returns false when nothing is left.
bool clip(MapPoint a, MapPoint b, float x0, float y0, float x1, float y1, float& t0, float& t1) {
  t0 = 0;
  t1 = 1;
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float p[4] = {-dx, dx, -dy, dy};
  const float q[4] = {a.x - x0, x1 - a.x, a.y - y0, y1 - a.y};
  for (int i = 0; i < 4; ++i) {
    if (p[i] == 0) {
      if (q[i] < 0) return false;
      continue;
    }
    const float r = q[i] / p[i];
    if (p[i] < 0) {
      if (r > t1) return false;
      t0 = std::max(t0, r);
    } else {
      if (r < t0) return false;
      t1 = std::min(t1, r);
    }
  }
  return t0 <= t1;
}

MapPoint lerp(MapPoint a, MapPoint b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

}  // namespace

void Canvas565::fill(std::uint16_t c) {
  for (int y = 0; y < h_; ++y) std::fill_n(px_ + y * stride_, w_, c);
}

// Pixels whose centres lie in [x0, x1).
void Canvas565::span(int y, float x0, float x1, std::uint16_t c) {
  if (y < 0 || y >= h_ || !(x1 > x0)) return;
  const float lo = std::max(x0 - 0.5f, -1.0f);
  const float hi = std::min(x1 - 0.5f, static_cast<float>(w_));
  int a = static_cast<int>(std::ceil(lo));
  int b = static_cast<int>(std::ceil(hi)) - 1;
  a = std::max(a, 0);
  b = std::min(b, w_ - 1);
  if (b < a) return;
  std::fill_n(px_ + y * stride_ + a, b - a + 1, c);
}

void Canvas565::fill_polygon(std::span<const MapPoint> pts, std::span<const std::uint32_t> rings,
                             std::uint16_t c) {
  edges_.clear();
  std::size_t start = 0;
  const std::size_t nrings = rings.empty() ? 1 : rings.size();
  for (std::size_t r = 0; r < nrings; ++r) {
    const std::size_t n =
        rings.empty() ? pts.size() : std::min<std::size_t>(rings[r], pts.size() - start);
    if (n >= 3) {
      for (std::size_t i = 0; i < n; ++i) {
        MapPoint a = pts[start + i], b = pts[start + (i + 1) % n];
        if (a.y == b.y) continue;
        if (a.y > b.y) std::swap(a, b);
        // Rows whose centres lie in [a.y, b.y), kept to the canvas: edges above or below it
        // never cross a row drawn.
        const int y0 = std::max(0, static_cast<int>(std::ceil(a.y - 0.5f)));
        const int y1 = std::min(h_, static_cast<int>(std::ceil(b.y - 0.5f)));
        if (y0 >= y1) continue;
        const float dxdy = (b.x - a.x) / (b.y - a.y);
        edges_.push_back({a.x + (y0 + 0.5f - a.y) * dxdy, dxdy, y0, y1});
      }
    }
    start += n;
    if (start >= pts.size()) break;
  }
  if (edges_.size() < 2) return;
  std::sort(edges_.begin(), edges_.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });
  active_.clear();
  std::size_t next = 0;
  for (int y = edges_[0].y0; y < h_; ++y) {
    while (next < edges_.size() && edges_[next].y0 == y) active_.push_back(static_cast<std::uint32_t>(next++));
    xs_.clear();
    std::size_t keep = 0;
    for (std::uint32_t i : active_) {
      Edge& e = edges_[i];
      if (e.y1 <= y) continue;
      active_[keep++] = i;
      xs_.push_back(e.x);
      e.x += e.dxdy;
    }
    active_.resize(keep);
    std::sort(xs_.begin(), xs_.end());
    for (std::size_t i = 0; i + 1 < xs_.size(); i += 2) span(y, xs_[i], xs_[i + 1], c);
    if (active_.empty() && next >= edges_.size()) break;
  }
}

void Canvas565::convex(const MapPoint* p, int n, std::uint16_t c) {
  float ymin = p[0].y, ymax = p[0].y;
  for (int i = 1; i < n; ++i) {
    ymin = std::min(ymin, p[i].y);
    ymax = std::max(ymax, p[i].y);
  }
  const int y0 = std::max(0, static_cast<int>(std::ceil(ymin - 0.5f)));
  const int y1 = std::min(h_ - 1, static_cast<int>(std::ceil(ymax - 0.5f)) - 1);
  for (int y = y0; y <= y1; ++y) {
    const float yc = y + 0.5f;
    float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
    for (int i = 0; i < n; ++i) {
      const MapPoint a = p[i], b = p[(i + 1) % n];
      if ((yc < a.y && yc < b.y) || (yc > a.y && yc > b.y)) continue;
      if (a.y == b.y) {
        lo = std::min({lo, a.x, b.x});
        hi = std::max({hi, a.x, b.x});
        continue;
      }
      const float x = a.x + (yc - a.y) * (b.x - a.x) / (b.y - a.y);
      lo = std::min(lo, x);
      hi = std::max(hi, x);
    }
    span(y, lo, hi, c);
  }
}

void Canvas565::disc(MapPoint p, float r, std::uint16_t c) {
  if (p.x + r < 0 || p.x - r > w_ || p.y + r < 0 || p.y - r > h_) return;
  const int y0 = std::max(0, static_cast<int>(std::ceil(p.y - r - 0.5f)));
  const int y1 = std::min(h_ - 1, static_cast<int>(std::floor(p.y + r - 0.5f)));
  for (int y = y0; y <= y1; ++y) {
    const float dy = y + 0.5f - p.y;
    const float d2 = r * r - dy * dy;
    if (d2 < 0) continue;
    const float half = std::sqrt(d2);
    span(y, p.x - half, p.x + half, c);
  }
}

void Canvas565::segment(MapPoint a, MapPoint b, float r, std::uint16_t c) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float len = std::sqrt(dx * dx + dy * dy);
  if (len < 1e-3f) {
    disc(a, std::max(r, 0.5f), c);
    return;
  }
  const float nx = -dy / len * r, ny = dx / len * r;
  const MapPoint q[4] = {
      {a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
  convex(q, 4, c);
}

void Canvas565::stroke(std::span<const MapPoint> pts, float width, std::uint16_t c, float dash,
                       float gap) {
  if (pts.size() < 2) return;
  const float r = std::max(width, 1.0f) / 2;
  const bool round = r >= 1.0f;
  const float period = dash > 0 && gap > 0 ? dash + gap : 0;
  // Clip box: the canvas grown by the line's half width.
  const float bx0 = -r - 1, by0 = -r - 1, bx1 = w_ + r + 1, by1 = h_ + r + 1;
  float phase = 0;  // distance into the dash period at the start of the current segment
  for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
    const MapPoint a = pts[i], b = pts[i + 1];
    const float len = std::hypot(b.x - a.x, b.y - a.y);
    float t0, t1;
    const bool visible = clip(a, b, bx0, by0, bx1, by1, t0, t1);
    if (visible) {
      if (period == 0) {
        const MapPoint p = lerp(a, b, t0), q = lerp(a, b, t1);
        segment(p, q, r, c);
        // Round joins for thick lines, one disc per point; thin ones still get their end pixels.
        const bool first = i == 0, last = i + 2 == pts.size();
        if (t0 == 0 && first) disc(a, r, c);
        if (t1 == 1 && (round || last)) disc(b, r, c);
      } else if (len > 0) {
        // Walk the visible part dash by dash, starting at the right point of the period.
        float s = t0 * len;
        const float end = t1 * len;
        float ph = std::fmod(phase + s, period);
        while (s < end) {
          const bool on = ph < dash;
          const float step = std::min(end - s, on ? dash - ph : period - ph);
          if (on) {
            const MapPoint p = lerp(a, b, s / len), q = lerp(a, b, (s + step) / len);
            segment(p, q, r, c);
            if (round) {
              disc(p, r, c);
              disc(q, r, c);
            }
          }
          s += step;
          ph += step;
          if (ph >= period - 1e-4f) ph = 0;
        }
      }
    }
    if (period > 0) phase = std::fmod(phase + len, period);
  }
}

}  // namespace hog
