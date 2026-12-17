#include <doctest/doctest.h>

#include <cmath>
#include <string>

#include "core/nav/route_library.hpp"
#include "hal/mem_storage.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

void put(MemStorage& st, const std::string& path, const std::vector<std::uint8_t>& bytes) {
  REQUIRE(st.append(path, bytes));
}

void put(MemStorage& st, const std::string& path, const std::string& text) {
  put(st, path, std::vector<std::uint8_t>(text.begin(), text.end()));
}

}  // namespace

TEST_CASE("library: lists routes with distance and ascent, unreadable flagged") {
  MemStorage st;
  put(st, "routes/b_loop.gpx", navfix::read("nav_route.gpx"));
  put(st, "routes/a_cues.TCX", navfix::read("nav_route_cues.tcx"));
  put(st, "routes/c_course.fit", navfix::read("nav_route.fit"));
  put(st, "routes/junk.gpx", std::string("<gpx>not a route</gpx>"));
  put(st, "routes/notes.txt", std::string("not listed"));
  put(st, "rides/ride.fit", navfix::read("nav_route.fit"));  // other folders are not routes

  RouteLibrary lib{st};
  const std::vector<RouteEntry> list = lib.list();
  REQUIRE(list.size() == 4);
  for (const RouteEntry& e : list) {
    if (!e.readable) continue;
    CHECK(std::abs(e.length_m - navfix::kRouteLength) < 30);
    CHECK(std::abs(e.ascent_m - navfix::kRouteAscent) < 6);
    CHECK_FALSE(e.name.empty());
  }
  int unreadable = 0;
  for (const RouteEntry& e : list) {
    if (!e.readable) {
      ++unreadable;
      CHECK(e.path == "routes/junk.gpx");
      CHECK(e.name == "junk");
    }
  }
  CHECK(unreadable == 1);
  // Sorted by name, case ignored.
  for (std::size_t i = 1; i < list.size(); ++i) {
    std::string a = list[i - 1].name, b = list[i].name;
    for (auto& ch : a) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (auto& ch : b) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    CHECK(a <= b);
  }

  const auto course = lib.load("routes/c_course.fit");
  REQUIRE(course.has_value());
  CHECK(course->pts.size() > 100);
  CHECK_FALSE(lib.load("routes/junk.gpx").has_value());
  CHECK_FALSE(lib.load("routes/missing.gpx").has_value());
}

TEST_CASE("library: an empty or missing folder lists nothing") {
  MemStorage st;
  RouteLibrary lib{st};
  CHECK(lib.list().empty());
}

TEST_CASE("library: unique_path sanitizes and never overwrites") {
  MemStorage st;
  RouteLibrary lib{st};
  CHECK(lib.unique_path("Big Loop/../x \xc3\xa9", CourseFormat::kGpx) == "routes/Big_Loopx.gpx");
  put(st, "routes/Big_Loopx.gpx", std::string("x"));
  CHECK(lib.unique_path("Big Loop/../x \xc3\xa9", CourseFormat::kGpx) == "routes/Big_Loopx-2.gpx");
  put(st, "routes/Big_Loopx-2.gpx", std::string("x"));
  CHECK(lib.unique_path("Big Loop/../x \xc3\xa9", CourseFormat::kGpx) == "routes/Big_Loopx-3.gpx");
  CHECK(lib.unique_path("", CourseFormat::kGpx) == "routes/route.gpx");
  CHECK(lib.unique_path("../../..", CourseFormat::kFit) == "routes/route.fit");
  CHECK(lib.unique_path("  _Tour de Ville_ ", CourseFormat::kTcx) == "routes/Tour_de_Ville.tcx");
  const std::string long_name(80, 'a');
  CHECK(lib.unique_path(long_name, CourseFormat::kGpx) == "routes/" + std::string(40, 'a') + ".gpx");
}

TEST_CASE("library: start, outline, count and remove") {
  MemStorage st;
  put(st, "routes/loop.gpx", navfix::read("nav_route.gpx"));
  put(st, "routes/junk.gpx", std::string("<gpx>not a route</gpx>"));
  put(st, "routes/notes.txt", std::string("not a route"));
  RouteLibrary lib{st};
  CHECK(lib.count() == 2);
  const std::vector<RouteEntry> list = lib.list();
  const RouteEntry* loop = nullptr;
  for (const RouteEntry& e : list) {
    if (e.readable) loop = &e;
    if (!e.readable) {
      CHECK_FALSE(e.start.has_value());
      CHECK(e.outline.empty());
    }
  }
  REQUIRE(loop != nullptr);
  REQUIRE(loop->start.has_value());
  CHECK(loop->outline.size() == 32);
  CHECK(haversine_m(loop->outline.front(), *loop->start) < 1);

  CHECK_FALSE(lib.remove("rides/ride.fit"));
  CHECK_FALSE(lib.remove("routes/notes.txt"));
  CHECK_FALSE(lib.remove("routes/../rides/x.gpx"));
  CHECK_FALSE(lib.remove("routes/sub/x.gpx"));
  CHECK(lib.remove("routes/junk.gpx"));
  CHECK(lib.count() == 1);
  CHECK_FALSE(lib.remove("routes/junk.gpx"));  // gone already
}
