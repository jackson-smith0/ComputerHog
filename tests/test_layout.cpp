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
