#include <doctest/doctest.h>

#include <cmath>
#include <utility>

#include "ui/layout.hpp"

using hog::FieldId;
using hog::NumeralSize;

TEST_CASE("default pages") {
  auto pages = hog::default_pages();
  REQUIRE(pages.size() == 5);
  CHECK(pages[0].name == "RIDE");
  CHECK(pages[1].name == "MAP");
  CHECK(pages[1].kind == hog::PageKind::kMap);
  CHECK(pages[1].rows == std::vector<std::vector<FieldId>>{{FieldId::kSpeed, FieldId::kDistance}});
  pages.erase(pages.begin() + 1);  // the data pages, in order
  CHECK(pages[1].name == "POWER");
  CHECK(pages[2].name == "CLIMB");
  CHECK(pages[3].name == "TIME");

  using R = std::vector<std::vector<FieldId>>;
  CHECK(pages[0].rows == R{{FieldId::kSpeed},
                           {FieldId::kPower3s, FieldId::kHeartRate},
                           {FieldId::kDistance, FieldId::kMovingTime},
                           {FieldId::kAvgSpeed, FieldId::kAscent}});
  CHECK(pages[0].row_weights == std::vector<int>{2, 1, 1, 1});
  CHECK(pages[1].rows == R{{FieldId::kPower3s},
                           {FieldId::kAvgPower, FieldId::kNormalizedPower},
                           {FieldId::kCadence, FieldId::kKilojoules},
                           {FieldId::kIntensityFactor, FieldId::kTss}});
  CHECK(pages[1].row_weights == std::vector<int>{2, 1, 1, 1});
  CHECK(pages[2].rows == R{{FieldId::kGrade},
                           {FieldId::kAltitude, FieldId::kAscent},
                           {FieldId::kSpeed, FieldId::kHeartRate}});
  CHECK(pages[2].row_weights == std::vector<int>{2, 1, 1});
  CHECK(pages[3].rows ==
        R{{FieldId::kMovingTime}, {FieldId::kElapsedTime}, {FieldId::kTimeOfDay, FieldId::kDistance}});
  CHECK(pages[3].row_weights == std::vector<int>{1, 1, 1});
  for (const auto& p : pages) CHECK(p.rows.size() == p.row_weights.size());
}

TEST_CASE("cells tile the page area") {
  auto page = hog::default_pages()[0];
  auto cells = hog::compute_cells(page, 240, 300, 2);
  REQUIRE(cells.size() == 7);
  CHECK(cells[0].field == FieldId::kSpeed);
  CHECK(cells[0].x == 0);
  CHECK(cells[0].y == 0);
  CHECK(cells[0].w == 240);
  CHECK(cells.back().y + cells.back().h == 300);
  long area = 0;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const auto& a = cells[i];
    CHECK(a.x >= 0);
    CHECK(a.y >= 0);
    CHECK(a.x + a.w <= 240);
    CHECK(a.y + a.h <= 300);
    area += static_cast<long>(a.w) * a.h;
    for (std::size_t j = i + 1; j < cells.size(); ++j) {
      const auto& b = cells[j];
      const bool overlap = a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
      CHECK_FALSE(overlap);
    }
  }
  // Everything except the gaps is covered: 3 full-width row gaps, one 2 px cell gap per half row.
  CHECK(area == 240L * (300 - 3 * 2) - 2L * (cells[1].h + cells[3].h + cells[5].h));
  // 294 px split 2:1:1:1, floors, remainder to the last row.
  CHECK(cells[0].h == 117);
  CHECK(cells[1].h == 58);
  CHECK(cells[3].h == 58);
  CHECK(cells[5].h == 61);
  CHECK(cells[1].w == 119);
  CHECK(cells[2].x == 121);
}

TEST_CASE("hero speed cell gets the 96 px numerals") {
  CHECK(hog::choose_numeral_size(240, 117, 4) == NumeralSize::k96);
}

TEST_CASE("half width power cell") {
  CHECK(hog::choose_numeral_size(119, 58, 4) == NumeralSize::k44);
}

TEST_CASE("half width time cell") {
  CHECK(hog::choose_numeral_size(119, 58, 6) == NumeralSize::k32);
}

TEST_CASE("nothing fits returns smallest") {
  CHECK(hog::choose_numeral_size(20, 10, 5) == NumeralSize::k24);
}

TEST_CASE("layout templates") {
  const auto& ts = hog::layout_templates();
  REQUIRE(ts.size() == 14);
  const std::vector<std::pair<std::string_view, int>> expected = {
      {"full", 1},   {"two_rows", 2}, {"three_rows", 3}, {"hero_2", 3}, {"two_rows_2", 4},
      {"grid_4", 4}, {"hero_4", 5},   {"grid_6", 6},     {"hero_6", 7}, {"grid_8", 8},
      {"map_2", 2},  {"map_4", 4},     {"elevation_2", 2}, {"climb_2", 2}};
  for (std::size_t i = 0; i < ts.size(); ++i) {
    CHECK(ts[i].key == expected[i].first);
    CHECK(ts[i].slot_count() == expected[i].second);
    CHECK(ts[i].row_slots.size() == ts[i].row_weights.size());
    CHECK_FALSE(ts[i].name.empty());
  }
}

TEST_CASE("every template keeps every field at 32 px numerals or larger") {
  for (const auto& t : hog::layout_templates()) {
    std::vector<FieldId> fields(static_cast<std::size_t>(t.slot_count()), FieldId::kSpeed);
    auto page = hog::make_page("X", t.key, fields);
    REQUIRE(page.has_value());
    auto cells = hog::compute_cells(*page, 240, 300, 2);
    REQUIRE(static_cast<int>(cells.size()) == t.slot_count());
    for (std::size_t i = 0; i < cells.size(); ++i) {
      for (std::size_t j = i + 1; j < cells.size(); ++j) {
        const auto& a = cells[i];
        const auto& b = cells[j];
        CHECK_FALSE((a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h));
      }
      for (int f = 0; f < hog::kFieldCount; ++f) {
        const auto id = static_cast<FieldId>(f);
        INFO(t.key, " cell ", i, " field ", hog::field_key(id));
        CHECK(static_cast<int>(hog::choose_numeral_size(cells[i].w, cells[i].h,
                                                        hog::max_value_chars(id))) >=
              static_cast<int>(NumeralSize::k32));
      }
    }
    CHECK(cells.back().y + cells.back().h == 300);
  }
}

TEST_CASE("make_page rejects unknown layouts and wrong field counts") {
  CHECK_FALSE(hog::make_page("X", "hexagon", {FieldId::kSpeed}).has_value());
  CHECK_FALSE(hog::make_page("X", "grid_4", {FieldId::kSpeed}).has_value());
  auto p = hog::make_page("MINE", "hero_2", {FieldId::kSpeed, FieldId::kCadence, FieldId::kHeartRate});
  REQUIRE(p.has_value());
  CHECK(p->name == "MINE");
  CHECK(p->layout_key == "hero_2");
  using R = std::vector<std::vector<FieldId>>;
  CHECK(p->rows == R{{FieldId::kSpeed}, {FieldId::kCadence, FieldId::kHeartRate}});
  CHECK(p->row_weights == std::vector<int>{3, 2});
}

TEST_CASE("default pages are built from templates") {
  auto pages = hog::default_pages();
  CHECK(pages[0].layout_key == "hero_6");
  CHECK(pages[1].layout_key == "map_2");
  CHECK(pages[2].layout_key == "hero_6");
  CHECK(pages[3].layout_key == "hero_4");
  CHECK(pages[4].layout_key == "two_rows_2");
}

TEST_CASE("zone styles: what each field may use, and the defaults") {
  using hog::ZoneStyle;
  CHECK(hog::default_zone_style(FieldId::kHeartRate) == ZoneStyle::kGauge);
  CHECK(hog::default_zone_style(FieldId::kPower3s) == ZoneStyle::kBar);
  CHECK(hog::default_zone_style(FieldId::kSpeed) == ZoneStyle::kOff);
  CHECK(hog::zone_style_allowed(FieldId::kHeartRate, ZoneStyle::kGauge));
  CHECK_FALSE(hog::zone_style_allowed(FieldId::kPower3s, ZoneStyle::kGauge));
  CHECK(hog::zone_style_allowed(FieldId::kPower3s, ZoneStyle::kFill));
  CHECK_FALSE(hog::zone_style_allowed(FieldId::kSpeed, ZoneStyle::kBar));
  CHECK(hog::zone_style_allowed(FieldId::kSpeed, ZoneStyle::kOff));
  for (ZoneStyle s : {ZoneStyle::kOff, ZoneStyle::kBar, ZoneStyle::kNumber, ZoneStyle::kFill, ZoneStyle::kGauge}) {
    CHECK(hog::zone_style_from_key(hog::zone_style_key(s)) == s);
  }
  CHECK_FALSE(hog::zone_style_from_key("rainbow").has_value());
}

TEST_CASE("heart rate gauge fits its cell") {
  for (auto [w, h] : {std::pair{120, 96}, std::pair{240, 96}, std::pair{240, 150}, std::pair{240, 300}}) {
    CAPTURE(w);
    CAPTURE(h);
    const auto g = hog::gauge_geometry(w, h);
    CHECK(g.heart_px == (h > 100 ? 44 : 20));
    // The arc stays inside the cell, and the number fits under it with the heart beside it.
    CHECK(g.cx - g.radius * std::sin(g.span_deg * 3.14159f / 360.0f) - g.stroke >= 0);
    CHECK(g.arc_bottom < g.value_mid_y);
    const int px = hog::numeral_px(g.size);
    CHECK(g.value_mid_y + hog::digit_height(px) / 2 <= h);
    CHECK(3 * hog::digit_advance(px) + 2 * (g.heart_px + 6) <= w);
  }
  // A big cell gets a bigger number than a small one.
  CHECK(hog::numeral_px(hog::gauge_geometry(240, 150).size) >
        hog::numeral_px(hog::gauge_geometry(120, 96).size));
}

TEST_CASE("the map with four fields has two rows of fields under a shorter map") {
  auto page = hog::make_page("MAP", "map_4", {FieldId::kSpeed, FieldId::kHeartRate, FieldId::kPower3s, FieldId::kDistance});
  REQUIRE(page.has_value());
  const auto cells = hog::compute_cells(*page, 240, 300, 2);
  REQUIRE(cells.size() == 4);
  CHECK(hog::route_view_height(300, 2, 2) == 164);
  CHECK(cells[0].y == 166);
  CHECK(cells[0].h == 66);
  CHECK(cells[2].y == 234);
  CHECK(cells[2].y + cells[2].h == 300);
  CHECK(hog::route_view_height(300, 2) == 218);  // one row, as before
}
