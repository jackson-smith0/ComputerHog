#include "core/map/mapsforge_source.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "core/map/map_style.hpp"

namespace hog {
namespace {

constexpr double kDeg = 3.14159265358979 / 180.0;
// Metres per pixel at zoom 0 on the equator, 256 px tiles (Web Mercator).
constexpr double kZoom0MPerPx = 156543.03392804097;
// A screen never needs more base tiles than this; a request for more is cut to this many.
constexpr std::uint32_t kMaxTilesPerSide = 8;

double e6(std::int32_t v) { return v / 1e6; }

constexpr std::size_t kSeenSlots = 8192;  // power of two; grows if a view holds over half that

std::uint64_t fnv(std::uint64_t h, const void* data, std::size_t n) {
  const auto* p = static_cast<const unsigned char*>(data);
  for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

}  // namespace

MapsforgeSource::~MapsforgeSource() { close(); }

bool MapsforgeSource::open(const std::string& path) {
  close();
  tiles_.clear();
  mf_ = mapfile_t{};
  if (mapfile_open(&mf_, path.c_str()) != ESP_OK) return false;
  open_ = true;
  tag_feature_.assign(mf_.n_way_tags, MapFeature::kNone);
  tag_bike_.assign(mf_.n_way_tags, 0);
  for (std::uint16_t i = 0; i < mf_.n_way_tags; ++i) {
    const std::string_view t(mf_.way_tags[i]);
    tag_feature_[i] = classify(std::span<const std::string_view>(&t, 1));
    tag_bike_[i] = t == "bicycle=designated";
  }
  mf_.filter = &MapsforgeSource::filter;
  mf_.filter_ctx = this;
  return true;
}

void MapsforgeSource::close() {
  if (open_) mapfile_close(&mf_);
  open_ = false;
}

GeoBox MapsforgeSource::bounds() const {
  return {e6(mf_.min_lat), e6(mf_.min_lon), e6(mf_.max_lat), e6(mf_.max_lon)};
}

bool MapsforgeSource::contains(LatLon p) const {
  return open_ && mapfile_contains(&mf_, static_cast<std::int32_t>(std::lround(p.lat_deg * 1e6)),
                                   static_cast<std::int32_t>(std::lround(p.lon_deg * 1e6)));
}

int MapsforgeSource::zoom_for(double m_per_px, double lat_deg) const {
  if (!open_ || mf_.n_zoom == 0) return 0;
  const double z = std::log2(kZoom0MPerPx * std::cos(lat_deg * kDeg) / std::max(m_per_px, 0.01));
  const int lo = mf_.zoom[0].min_zoom, hi = mf_.zoom[mf_.n_zoom - 1].max_zoom;
  return std::clamp(static_cast<int>(std::lround(z)), lo, hi);
}

// Same rule as classify(): a highway tag wins, bicycle=designated makes a path a cycleway.
MapFeature MapsforgeSource::feature_of(const std::uint16_t* tags, int ntags) const {
  MapFeature road = MapFeature::kNone, other = MapFeature::kNone;
  bool bike = false;
  for (int i = 0; i < ntags; ++i) {
    if (tags[i] >= tag_feature_.size()) continue;
    const MapFeature f = tag_feature_[tags[i]];
    bike = bike || tag_bike_[tags[i]];
    if (is_road(f)) {
      if (road == MapFeature::kNone) road = f;
    } else if (other == MapFeature::kNone) {
      other = f;
    }
  }
  if (bike && (road == MapFeature::kPath || road == MapFeature::kFootway))
    return MapFeature::kCycleway;
  return road != MapFeature::kNone ? road : other;
}

// Ways that are not drawn at this scale are skipped by the reader before their points are read.
bool MapsforgeSource::filter(const std::uint16_t* tags, int ntags, void* ctx) {
  const auto* self = static_cast<const MapsforgeSource*>(ctx);
  const MapFeature f = self->feature_of(tags, ntags);
  if (f == MapFeature::kNone) return false;
  const double max_mpp = feature_style(f, true).max_m_per_px;
  return max_mpp <= 0 || self->m_per_px_ <= max_mpp;
}

bool MapsforgeSource::seen_before(std::uint64_t h) {
  if (h == 0) h = 1;
  if (seen_.empty() || seen_count_ * 2 >= seen_.size()) {
    std::vector<std::uint64_t> old;
    old.swap(seen_);
    seen_.assign(std::max(kSeenSlots, old.size() * 2), 0);
    seen_count_ = 0;
    for (std::uint64_t o : old) {
      if (o != 0) seen_before(o);
    }
  }
  std::size_t i = static_cast<std::size_t>(h) & (seen_.size() - 1);
  while (seen_[i] != 0) {
    if (seen_[i] == h) return true;
    i = (i + 1) & (seen_.size() - 1);
  }
  seen_[i] = h;
  ++seen_count_;
  return false;
}

// Adds each way the reader hands over to the tile being filled. Integers only: the device
// has no hardware for doubles.
void MapsforgeSource::on_way(const mapfile_way_t* w, void* ctx) {
  auto* self = static_cast<MapsforgeSource*>(ctx);
  Tile& t = *self->filling_;
  if (w->block == 0) {
    self->first_e6_ = static_cast<std::uint32_t>(t.e6.size());
    self->first_ring_ = static_cast<std::uint32_t>(t.rings.size());
    self->lat_lo_ = self->lon_lo_ = INT32_MAX;
    self->lat_hi_ = self->lon_hi_ = INT32_MIN;
  }
  for (std::uint16_t i = 0; i < w->n_points; ++i) {
    const std::int32_t lat = w->lat[i], lon = w->lon[i];
    t.e6.push_back(lat);
    t.e6.push_back(lon);
    self->lat_lo_ = std::min(self->lat_lo_, lat);
    self->lat_hi_ = std::max(self->lat_hi_, lat);
    self->lon_lo_ = std::min(self->lon_lo_, lon);
    self->lon_hi_ = std::max(self->lon_hi_, lon);
  }
  t.rings.push_back(w->n_points);
  if (w->block + 1 < w->n_blocks) return;
  CachedWay c{};
  c.feature = self->feature_of(w->tags, w->tag_count);
  c.e6_at = self->first_e6_;
  c.n_pts = static_cast<std::uint32_t>(t.e6.size() - self->first_e6_) / 2;
  c.ring_at = self->first_ring_;
  c.n_rings = static_cast<std::uint32_t>(t.rings.size() - self->first_ring_);
  c.name_at = static_cast<std::uint32_t>(t.names.size());
  if (w->name) t.names.append(w->name);
  c.name_len = static_cast<std::uint32_t>(t.names.size() - c.name_at);
  c.lat_lo = self->lat_lo_;
  c.lat_hi = self->lat_hi_;
  c.lon_lo = self->lon_lo_;
  c.lon_hi = self->lon_hi_;
  std::uint64_t h = 1469598103934665603ull;
  h = fnv(h, &c.feature, sizeof c.feature);
  h = fnv(h, t.e6.data() + c.e6_at, c.n_pts * 2 * sizeof(std::int32_t));
  h = fnv(h, t.rings.data() + c.ring_at, c.n_rings * sizeof(std::uint32_t));
  h = fnv(h, t.names.data() + c.name_at, c.name_len);
  c.hash = h;
  t.ways.push_back(c);
}

std::size_t MapsforgeSource::cache_bytes() const {
  std::size_t n = 0;
  for (const auto& t : tiles_) n += t->bytes();
  return n;
}

// The cached tile, or a new empty one; tiles not used by the current view are dropped, least
// recently used first, to stay within kCacheBytes.
MapsforgeSource::Tile& MapsforgeSource::tile(std::uint32_t btx, std::uint32_t bty, int zoom) {
  for (auto& t : tiles_) {
    if (t->btx == btx && t->bty == bty && t->zoom == zoom) {
      t->used = uses_;
      return *t;
    }
  }
  std::size_t total = cache_bytes();
  while (total > kCacheBytes || tiles_.size() >= kMaxTiles) {
    auto lru = tiles_.end();
    for (auto it = tiles_.begin(); it != tiles_.end(); ++it) {
      if ((*it)->used != uses_ && (lru == tiles_.end() || (*it)->used < (*lru)->used)) lru = it;
    }
    if (lru == tiles_.end()) break;  // every tile is on screen
    total -= (*lru)->bytes();
    tiles_.erase(lru);
  }
  auto t = std::make_unique<Tile>();
  t->btx = btx;
  t->bty = bty;
  t->zoom = zoom;
  t->used = uses_;
  tiles_.push_back(std::move(t));
  return *tiles_.back();
}

void MapsforgeSource::emit_water_tile(std::uint32_t btx, std::uint32_t bty, int base_zoom,
                                      MapWayVisitor& v) {
  const auto z = static_cast<std::uint8_t>(base_zoom);
  const double x0 = btx * 256.0, x1 = x0 + 256, y0 = bty * 256.0, y1 = y0 + 256;
  pts_.clear();
  for (const auto& [x, y] : {std::pair{x0, y0}, std::pair{x1, y0}, std::pair{x1, y1},
                             std::pair{x0, y1}, std::pair{x0, y0}}) {
    pts_.push_back({mapfile_py_to_lat(y, z), mapfile_px_to_lon(x, z)});
  }
  MapWay way;
  way.feature = MapFeature::kSea;
  way.pts = pts_;
  v.way(way);
}

void MapsforgeSource::ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) {
  stats_ = {};
  if (!open_ || !box.intersects(bounds())) return;
  const double lat = (box.min_lat + box.max_lat) / 2;
  const int zoom = zoom_for(m_per_px, lat);
  const mapfile_zoom_interval_t* zi = mapfile_interval(&mf_, static_cast<std::uint8_t>(zoom));
  if (!zi || zi->tw == 0 || zi->th == 0) return;
  const auto bz = zi->base_zoom;
  const auto tile_of = [](double px) { return static_cast<std::int64_t>(std::floor(px / 256.0)); };
  std::int64_t tx0 = tile_of(mapfile_lon_to_px(box.min_lon, bz)),
               tx1 = tile_of(mapfile_lon_to_px(box.max_lon, bz));
  std::int64_t ty0 = tile_of(mapfile_lat_to_py(box.max_lat, bz)),
               ty1 = tile_of(mapfile_lat_to_py(box.min_lat, bz));
  tx0 = std::max<std::int64_t>(tx0, zi->tx0);
  ty0 = std::max<std::int64_t>(ty0, zi->ty0);
  tx1 = std::min<std::int64_t>({tx1, zi->tx0 + zi->tw - 1, tx0 + kMaxTilesPerSide - 1});
  ty1 = std::min<std::int64_t>({ty1, zi->ty0 + zi->th - 1, ty0 + kMaxTilesPerSide - 1});
  // A cached tile serves every scale that uses its zoom, so the tag filter keeps what the most
  // zoomed in of those draws (zoom_for() rounds, so up to half a zoom level in; past the top zoom,
  // any scale). The renderer still drops what is too small for the actual scale.
  const int top_zoom = mf_.zoom[mf_.n_zoom - 1].max_zoom;
  m_per_px_ = zoom >= top_zoom ? 0.0 : kZoom0MPerPx * std::cos(lat * kDeg) / std::pow(2.0, zoom) / 1.42;
  auto e6i = [](double deg, int dir) {
    return static_cast<std::int32_t>(dir < 0 ? std::floor(deg * 1e6) : std::ceil(deg * 1e6));
  };
  const std::int32_t q_lat_lo = e6i(box.min_lat, -1), q_lat_hi = e6i(box.max_lat, 1);
  const std::int32_t q_lon_lo = e6i(box.min_lon, -1), q_lon_hi = e6i(box.max_lon, 1);
  std::fill(seen_.begin(), seen_.end(), 0);
  seen_count_ = 0;
  ++uses_;
  // The view in base zoom pixels, to pick the 4 x 4 sub-tiles of each tile it covers: only
  // those are read, and only once for each cached tile.
  const double vx0 = mapfile_lon_to_px(box.min_lon, bz), vx1 = mapfile_lon_to_px(box.max_lon, bz);
  const double vy0 = mapfile_lat_to_py(box.max_lat, bz), vy1 = mapfile_lat_to_py(box.min_lat, bz);
  for (std::int64_t ty = ty0; ty <= ty1; ++ty) {
    for (std::int64_t tx = tx0; tx <= tx1; ++tx) {
      ++stats_.tiles;
      const auto btx = static_cast<std::uint32_t>(tx), bty = static_cast<std::uint32_t>(ty);
      std::uint16_t mask = 0;
      for (int row = 0; row < 4; ++row) {
        const double sy0 = ty * 256.0 + row * 64.0;
        if (sy0 > vy1 || sy0 + 64 < vy0) continue;
        for (int col = 0; col < 4; ++col) {
          const double sx0 = tx * 256.0 + col * 64.0;
          if (sx0 > vx1 || sx0 + 64 < vx0) continue;
          mask |= static_cast<std::uint16_t>(0x8000u >> (row * 4 + col));
        }
      }
      if (mask == 0) mask = 0xFFFF;
      Tile& t = tile(btx, bty, zoom);
      const std::uint16_t need = static_cast<std::uint16_t>(mask & ~t.done);
      if (need != 0) {
        bool water = false;
        mf_.subtile_mask = need;
        mf_.subtile_done = t.done;
        filling_ = &t;
        const esp_err_t err = mapfile_read_base_tile(&mf_, zi, btx, bty, static_cast<std::uint8_t>(zoom), &water,
                                                     &MapsforgeSource::on_way, this);
        filling_ = nullptr;
        mf_.subtile_mask = 0;
        mf_.subtile_done = 0;
        ++stats_.tiles_read;
        if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) ++stats_.errors;
        // A tile that failed is read again next time; one outside the map never is.
        if (err == ESP_OK || err == ESP_ERR_NOT_FOUND) t.done |= need;
        t.water = t.water || (err == ESP_OK && water);
      }
      if (t.water) emit_water_tile(btx, bty, bz, v);
      for (const CachedWay& c : t.ways) {
        if (c.lat_hi < q_lat_lo || c.lat_lo > q_lat_hi || c.lon_hi < q_lon_lo || c.lon_lo > q_lon_hi) {
          ++stats_.outside;  // the tile holds it, but it is off screen
          continue;
        }
        if (seen_before(c.hash)) {
          ++stats_.duplicates;
          continue;
        }
        ++stats_.ways;
        MapWay way;
        way.feature = c.feature;
        way.name = std::string_view(t.names).substr(c.name_at, c.name_len);
        way.e6 = std::span<const std::int32_t>(t.e6).subspan(c.e6_at, 2 * std::size_t{c.n_pts});
        if (c.n_rings > 1) way.rings = std::span<const std::uint32_t>(t.rings).subspan(c.ring_at, c.n_rings);
        v.way(way);
      }
    }
  }
}

}  // namespace hog
