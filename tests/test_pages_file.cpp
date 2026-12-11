#include <doctest/doctest.h>

#include <string>

#include "ui/pages_file.hpp"

using hog::FieldId;

namespace {

bool has_error(const hog::PagesLoad& l, const std::string& needle) {
  for (const auto& e : l.errors) {
    if (e.find(needle) != std::string::npos) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("round trip of the default pages") {
  const auto configs = hog::default_page_configs();
  const std::string json = hog::write_pages_json(configs);
  auto load = hog::parse_pages_json(json);
  CHECK(load.errors.empty());
  CHECK_FALSE(load.used_defaults);
  REQUIRE(load.configs.size() == 4);
  REQUIRE(load.pages.size() == 4);
  auto defaults = hog::default_pages();
  for (std::size_t i = 0; i < 4; ++i) {
    CHECK(load.pages[i].name == defaults[i].name);
    CHECK(load.pages[i].layout_key == defaults[i].layout_key);
    CHECK(load.pages[i].rows == defaults[i].rows);
    CHECK(load.pages[i].row_weights == defaults[i].row_weights);
  }
}

TEST_CASE("a custom file") {
  auto load = hog::parse_pages_json(R"({"version": 1, "pages": [
    {"name": "BIG", "layout": "full", "fields": ["speed"]},
    {"name": "HIDE", "layout": "two_rows", "visible": false, "fields": ["cadence", "grade"]},
    {"name": "GRID", "layout": "grid_4", "fields": ["power_3s", "heart_rate", "cadence", "grade"]}
  ]})");
  CHECK(load.errors.empty());
  CHECK_FALSE(load.used_defaults);
  REQUIRE(load.configs.size() == 3);  // hidden pages are kept in the file
  CHECK_FALSE(load.configs[1].visible);
  REQUIRE(load.pages.size() == 2);    // but not shown
  CHECK(load.pages[0].name == "BIG");
  CHECK(load.pages[0].rows == std::vector<std::vector<FieldId>>{{FieldId::kSpeed}});
  CHECK(load.pages[1].name == "GRID");
}

TEST_CASE("bad pages are dropped with an error, good ones kept") {
  auto load = hog::parse_pages_json(R"({"version": 1, "pages": [
    {"name": "A", "layout": "hexagon", "fields": ["speed"]},
    {"name": "B", "layout": "full", "fields": ["warp_speed"]},
    {"name": "C", "layout": "grid_4", "fields": ["speed"]},
    {"name": "D", "layout": "full", "fields": ["speed"]}
  ]})");
  CHECK(has_error(load, "unknown layout \"hexagon\""));
  CHECK(has_error(load, "unknown field \"warp_speed\""));
  CHECK(has_error(load, "needs 4 fields, has 1"));
  CHECK_FALSE(load.used_defaults);
  REQUIRE(load.pages.size() == 1);
  CHECK(load.pages[0].name == "D");
}

TEST_CASE("nothing usable falls back to the default pages") {
  for (const char* text : {"", "not json", "[]", R"({"version": 2, "pages": []})",
                           R"({"version": 1, "pages": []})",
                           R"({"version": 1, "pages": [{"name": "X", "layout": "full", "visible": false, "fields": ["speed"]}]})"}) {
    INFO(text);
    auto load = hog::parse_pages_json(text);
    CHECK(load.used_defaults);
    CHECK(load.pages.size() == hog::default_pages().size());
    CHECK_FALSE(load.errors.empty());
  }
}

TEST_CASE("at most 10 pages, names at most 12 characters") {
  std::string json = R"({"version": 1, "pages": [)";
  for (int i = 0; i < 12; ++i) {
    if (i) json += ",";
    json += R"({"name": "A VERY LONG PAGE NAME", "layout": "full", "fields": ["speed"]})";
  }
  json += "]}";
  auto load = hog::parse_pages_json(json);
  CHECK(load.pages.size() == 10);
  CHECK(has_error(load, "only the first 10 pages are used"));
  CHECK(load.pages[0].name == "A VERY LONG ");
  CHECK(load.pages[0].name.size() == 12);
}

TEST_CASE("missing names get a default") {
  auto load = hog::parse_pages_json(R"({"version": 1, "pages": [{"layout": "full", "fields": ["speed"]}]})");
  REQUIRE(load.pages.size() == 1);
  CHECK(load.pages[0].name == "PAGE 1");
}

TEST_CASE("pages: kind map with two fields round-trips; unknown kind is skipped with an error") {
  auto load = hog::parse_pages_json(R"({"version": 1, "pages": [
    {"name": "MAP", "kind": "map", "layout": "map_2", "fields": ["speed", "turn_distance"]},
    {"name": "UP", "kind": "elevation", "layout": "elevation_2", "fields": ["dist_remaining", "ascent_remaining"]},
    {"name": "HILL", "kind": "climb", "layout": "climb_2", "fields": ["climb_remaining", "grade"]},
    {"name": "X", "kind": "radar", "layout": "full", "fields": ["speed"]},
    {"name": "Y", "kind": "map", "layout": "full", "fields": ["speed"]},
    {"name": "Z", "layout": "map_2", "fields": ["speed", "cadence"]},
    {"name": "D", "layout": "full", "fields": ["speed"]}
  ]})");
  CHECK(has_error(load, "unknown kind \"radar\""));
  CHECK(has_error(load, "layout \"full\" is not a map layout"));
  CHECK(has_error(load, "layout \"map_2\" is not a data layout"));
  REQUIRE(load.pages.size() == 4);
  CHECK(load.pages[0].kind == hog::PageKind::kMap);
  CHECK(load.pages[0].rows == std::vector<std::vector<FieldId>>{{FieldId::kSpeed, FieldId::kTurnDistance}});
  CHECK(load.pages[1].kind == hog::PageKind::kElevation);
  CHECK(load.pages[2].kind == hog::PageKind::kClimb);
  CHECK(load.pages[3].kind == hog::PageKind::kData);

  const std::string json = hog::write_pages_json(load.configs);
  CHECK(json.find("\"kind\":\t\"map\"") != std::string::npos);
  auto again = hog::parse_pages_json(json);
  CHECK(again.errors.empty());
  REQUIRE(again.pages.size() == 4);
  CHECK(again.pages[0].kind == hog::PageKind::kMap);
  CHECK(again.pages[2].layout_key == "climb_2");
}

TEST_CASE("pages: route page fields sit in an 80 px strip at the bottom") {
  const auto page = hog::make_page("MAP", "map_2", {FieldId::kSpeed, FieldId::kTurnDistance});
  REQUIRE(page.has_value());
  const auto cells = hog::compute_cells(*page, 240, 300, 2);
  REQUIRE(cells.size() == 2);
  CHECK(cells[0].y == 220);
  CHECK(cells[0].h == 80);
  CHECK(cells[1].x == 121);
  CHECK(hog::route_view_height(300, 2) == 218);
}
