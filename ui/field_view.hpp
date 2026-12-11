#pragma once

#include <lvgl.h>

#include <optional>
#include <string>

#include "core/ride/fields.hpp"
#include "ui/layout.hpp"
#include "ui/theme.hpp"

namespace hog {

// One data field: label top-left, unit top-right, big tabular value with its baseline 6 px
// above the cell bottom, and a 4 px zone bar on the left edge when the field has a zone.
class FieldView {
 public:
  FieldView(lv_obj_t* parent, CellRect rect);
  void set(const FormattedField& f, const Palette& p);

 private:
  lv_obj_t* cell_;
  lv_obj_t* label_;
  lv_obj_t* unit_;
  lv_obj_t* value_;
  lv_obj_t* zone_bar_;
  std::string last_label_, last_unit_, last_value_;
  const Palette* last_palette_ = nullptr;
  std::optional<int> last_zone_;
  bool first_ = true;
};

}  // namespace hog
