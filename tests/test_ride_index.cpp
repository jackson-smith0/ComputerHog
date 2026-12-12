#include <doctest/doctest.h>

#include <string>

#include "core/record/fit_scan.hpp"
#include "core/transfer/crc32.hpp"
#include "core/transfer/ride_index.hpp"
#include "tests/alloc_counter.hpp"
#include "tests/ride_fixtures.hpp"

using namespace hog;
using hog::test::CountingStorage;
using hog::test::recorded_ride;

namespace {

void put(MemStorage& st, const std::string& path, const std::vector<std::uint8_t>& b) {
  REQUIRE(st.write_atomic(path, b));
}

}  // namespace

TEST_CASE("ride index: built from rides on storage") {
  MemStorage st;
  const auto& ride = recorded_ride();
  REQUIRE(ride.size() > 1000);
  put(st, "rides/2024-01-01-000000.fit", ride);
  put(st, "rides/2024-01-02-080000.fit", ride);
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 2);
  const FitScan scan = fit_scan(ride);
  for (const auto& r : rides) {
    CHECK(r.size == ride.size());
    CHECK(r.crc == crc32(ride));
    CHECK(r.distance_m == doctest::Approx(scan.session_distance_m));
    CHECK(r.start_utc == *scan.first_timer_start_unix_s);
    CHECK(r.moving_s > 1500);
    CHECK(r.moving_s <= 1800);
    CHECK_FALSE(r.synced);
  }
  CHECK(rides[0].name == "2024-01-02-080000.fit");  // newest first
  CHECK(idx.unsynced() == 2);
  CHECK(st.exists(RideIndex::kPath));
}

TEST_CASE("ride index: skips ride in progress") {
  MemStorage st;
  put(st, "rides/2024-01-01-000000.fit", recorded_ride());
  put(st, "rides/current.fit", recorded_ride());
  put(st, "rides/current.state", {1, 2, 3});
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 1);
  CHECK(rides[0].name == "2024-01-01-000000.fit");
  CHECK(idx.to_json().find("current") == std::string::npos);
}

TEST_CASE("ride index: drops deleted rides") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  put(st, "rides/b.fit", recorded_ride());
  {
    RideIndex idx(st);
    CHECK(idx.refresh().size() == 2);
  }
  st.remove("rides/a.fit");
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 1);
  CHECK(rides[0].name == "b.fit");
}

TEST_CASE("ride index: corrupt index is rebuilt") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  const std::string junk = "{\"version\":1,\"rides\":[{\"name\":";
  put(st, RideIndex::kPath, {junk.begin(), junk.end()});
  RideIndex idx(st);
  CHECK(idx.refresh().size() == 1);
  CHECK(idx.unsynced() == 1);
}

TEST_CASE("ride index: mark synced survives reload") {
  MemStorage st;
  put(st, "rides/a.fit", recorded_ride());
  put(st, "rides/b.fit", recorded_ride());
  {
    RideIndex idx(st);
    idx.refresh();
    CHECK(idx.mark_synced("a.fit"));
    CHECK_FALSE(idx.mark_synced("zzz.fit"));
    CHECK(idx.unsynced() == 1);
  }
  RideIndex idx(st);
  const auto& rides = idx.refresh();
  REQUIRE(rides.size() == 2);
  for (const auto& r : rides) CHECK(r.synced == (r.name == "a.fit"));
}

TEST_CASE("ride index: refresh does not rescan indexed rides") {
  CountingStorage st;
  put(st, "rides/a.fit", recorded_ride());
  {
    RideIndex idx(st);
    idx.refresh();
  }
  CHECK(st.read_ats > 0);
  st.read_ats = 0;
  RideIndex idx(st);
  idx.refresh();
  idx.refresh();
  CHECK(st.read_ats == 0);
}

TEST_CASE("ride index: describing a 3 MB ride stays small") {
  MemStorage st;
  // A ride with 3 MB of padding after its header: only the tail is parsed, all of it is CRCd.
  std::vector<std::uint8_t> big(recorded_ride().begin(), recorded_ride().begin() + 14);
  big.resize(14 + 3 * 1024 * 1024, 0);
  big.insert(big.end(), recorded_ride().begin() + 14, recorded_ride().end());
  put(st, "rides/big.fit", big);
  alloc::reset_peak();
  const std::size_t before = alloc::live();
  const RideEntry e = describe_ride(st, "rides/big.fit");
  CHECK(alloc::peak() - before < 16 * 1024);
  CHECK(e.size == big.size());
  CHECK(e.crc == crc32(big));
  CHECK(e.distance_m == doctest::Approx(fit_scan(recorded_ride()).session_distance_m));
}
