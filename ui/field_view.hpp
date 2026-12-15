#pragma once

#include <lvgl.h>

#include <optional>
#include <string>

#include "core/ride/fields.hpp"
#include "ui/layout.hpp"
#include "ui/theme.hpp"

namespace hog {

// The numeral size a cell uses for `text`: its normal size, or smaller when the text would not fit.
NumeralSize fit_numeral_size(const CellRect& rect, const std::string& text);

// One data field: label top-left, unit top-right, big tabular value with its baseline 6 px
// above the cell bottom. A field with zones shows its zone colour as the cell's ZoneStyle says:
// a 6 px bar on the left edge, the number in the colour, the whole cell filled, or (heart rate)
// the zone gauge: an arc of the five zones with a marker, the number under it and a heart in
// the zone colour to its left.
class FieldView {
 public:
  FieldView(lv_obj_t* parent, CellRect rect);
  void set(const FormattedField& f, const Palette& p);
  lv_obj_t* cell() const { return cell_; }
  bool gauge() const { return gauge_ != nullptr; }

 private:
  // Uses the cell's normal numeral size, or a smaller one when `text` would not fit.
  void fit_value(const std::string& text);
  void place_heart();
  static void draw_gauge(lv_event_t* e);

  CellRect rect_;
  NumeralSize size_;
  lv_obj_t* cell_;
  lv_obj_t* label_;
  lv_obj_t* unit_;
  lv_obj_t* value_;
  lv_obj_t* zone_bar_;
  lv_obj_t* gauge_ = nullptr;  // the arc, for the gauge style only
  lv_obj_t* heart_ = nullptr;
  GaugeGeometry geo_{};
  std::optional<float> gauge_pos_;
  lv_color_t marker_{};
  lv_color_t marker_edge_{};
  std::string last_label_, last_unit_, last_value_;
  const Palette* last_palette_ = nullptr;
  std::optional<int> last_zone_;
  bool first_ = true;
};

}  // namespace hog
