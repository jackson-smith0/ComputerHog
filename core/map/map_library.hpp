#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/map/map_source.hpp"
#include "core/map/mapsforge_source.hpp"

// Every .map file in a folder, as one MapSource: each view reads the maps it overlaps.
//
// Only a few maps are open at once (kMaxOpen). The eMMC mount allows 8 open files in all and
// rides, settings and downloads need some, so a folder of many states must not hold a file
// handle per map. Every map is opened once to learn the area it covers, then closed; a view
// opens the maps it overlaps, closing the one used least recently when kMaxOpen are open.
namespace hog {

class MapLibrary final : public MapSource {
 public:
  // The folder the maps live in, under the storage root ("maps" on the eMMC).
  static constexpr const char* kDir = "maps";
  // At most this many map files open at a time (a view near a state border needs two).
  static constexpr std::size_t kMaxOpen = 2;

  // Lists every *.map file in `dir`, in name order. Returns how many are usable; files that
  // are not map files are left out.
  std::size_t open_dir(const std::string& dir);
  std::size_t size() const { return maps_.size(); }
  const std::string& name(std::size_t i) const { return maps_[i].name; }
  const GeoBox& bounds(std::size_t i) const { return maps_[i].bounds; }
  bool covers(LatLon p) const;
  // How many map files are open now (never more than kMaxOpen).
  std::size_t open_files() const;
  // Closes every open map file (before the eMMC is handed to a computer); the next view opens
  // them again.
  void close_files();

  void ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) override;
  void drop_cache() override;

 private:
  struct Map {
    std::string name, path;
    GeoBox bounds;
  };
  struct Slot {
    std::unique_ptr<MapsforgeSource> src = std::make_unique<MapsforgeSource>();
    int map = -1;               // index into maps_, -1 = closed
    std::uint64_t used = 0;     // use counter value of the last view, for least recently used
  };
  MapsforgeSource* source_for(int map);

  std::vector<Map> maps_;
  Slot slots_[kMaxOpen];
  std::uint64_t uses_ = 0;
};

}  // namespace hog
