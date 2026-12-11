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
