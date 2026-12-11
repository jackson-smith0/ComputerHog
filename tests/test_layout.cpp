#include <doctest/doctest.h>

#include "ui/layout.hpp"

using hog::FieldId;
using hog::NumeralSize;

TEST_CASE("default pages") {
  auto pages = hog::default_pages();
  REQUIRE(pages.size() == 4);
  CHECK(pages[0].name == "RIDE");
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
  REQUIRE(ts.size() == 13);
  const std::vector<std::pair<std::string_view, int>> expected = {
      {"full", 1},   {"two_rows", 2}, {"three_rows", 3}, {"hero_2", 3}, {"two_rows_2", 4},
      {"grid_4", 4}, {"hero_4", 5},   {"grid_6", 6},     {"hero_6", 7}, {"grid_8", 8},
      {"map_2", 2},  {"elevation_2", 2}, {"climb_2", 2}};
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
  CHECK(pages[1].layout_key == "hero_6");
  CHECK(pages[2].layout_key == "hero_4");
  CHECK(pages[3].layout_key == "two_rows_2");
}
