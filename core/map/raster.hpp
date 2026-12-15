#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "core/map/map_camera.hpp"

// A small software rasteriser for the map: filled polygons and thick lines into an RGB565
// buffer, clipped to it. No anti-aliasing. The scratch vectors are kept between calls so a
// warmed-up canvas draws without allocating.
namespace hog {

class Canvas565 {
 public:
  Canvas565(std::uint16_t* px, int w, int h, int stride_px = 0)
      : px_(px), w_(w), h_(h), stride_(stride_px > 0 ? stride_px : w) {}

  int width() const { return w_; }
  int height() const { return h_; }
  std::uint16_t at(int x, int y) const { return px_[y * stride_ + x]; }

  void fill(std::uint16_t c);
  // Even-odd fill of one or more rings (outline plus holes). `rings` as in MapWay.
  void fill_polygon(std::span<const MapPoint> pts, std::span<const std::uint32_t> rings,
                    std::uint16_t c);
  // A polyline `width` pixels wide with round joins and ends. Dashed lines leave gaps of
  // `gap` pixels between dashes of `dash` pixels, carried across vertices.
  void stroke(std::span<const MapPoint> pts, float width, std::uint16_t c, float dash = 0,
              float gap = 0);

 private:
  void span(int y, float x0, float x1, std::uint16_t c);
  void segment(MapPoint a, MapPoint b, float r, std::uint16_t c);
  void disc(MapPoint p, float r, std::uint16_t c);
  void convex(const MapPoint* p, int n, std::uint16_t c);

  std::uint16_t* px_;
  int w_, h_, stride_;
  std::vector<float> xs_;
  // Polygon edges for the scanline fill: x at the centre of row y0, its step per row, and the
  // rows [y0, y1) it crosses. Sorted by y0 and walked with an active list, so each row only
  // looks at the edges that cross it (a coastline can have tens of thousands).
  struct Edge {
    float x, dxdy;
    int y0, y1;
  };
  std::vector<Edge> edges_;
  std::vector<std::uint32_t> active_;
};

}  // namespace hog
