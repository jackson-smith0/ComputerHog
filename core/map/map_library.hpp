#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/map/map_source.hpp"
#include "core/map/mapsforge_source.hpp"

// Every .map file in a folder, as one MapSource: each view reads the maps it overlaps.
namespace hog {

class MapLibrary final : public MapSource {
 public:
  // The folder the maps live in, under the storage root ("maps" on the eMMC).
  static constexpr const char* kDir = "maps";

  // (Re)opens every *.map file in `dir`, in name order. Returns how many opened; files that
  // are not map files are left out.
  std::size_t open_dir(const std::string& dir);
  std::size_t size() const { return maps_.size(); }
  const std::string& name(std::size_t i) const { return names_[i]; }
  bool covers(LatLon p) const;

  void ways_in(const GeoBox& box, double m_per_px, MapWayVisitor& v) override;

 private:
  std::vector<std::unique_ptr<MapsforgeSource>> maps_;
  std::vector<std::string> names_;
};

}  // namespace hog
