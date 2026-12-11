#include "ui/field_view.hpp"

#include <cstdint>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

constexpr int kPad = 6;
constexpr int kZoneBarW = 4;

lv_obj_t* plain_box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_clickable(o, false);
  return o;
}

// Values are ASCII digits and punctuation, so summing glyph advances gives the label width.
int text_width(const std::string& text, const lv_font_t* font) {
  int w = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const std::uint32_t next = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0;
    w += lv_font_get_glyph_width(font, static_cast<unsigned char>(text[i]), next);
  }
  return w;
}

}  // namespace

FieldView::FieldView(lv_obj_t* parent, CellRect rect)
    : rect_(rect),
      base_size_(choose_numeral_size(rect.w, rect.h, max_value_chars(rect.field))),
      size_(base_size_) {
  cell_ = plain_box(parent);
  lv_obj_set_pos(cell_, rect.x, rect.y);
  lv_obj_set_size(cell_, rect.w, rect.h);
  lv_obj_set_style_bg_opa(cell_, LV_OPA_COVER, 0);

  zone_bar_ = plain_box(cell_);
  lv_obj_set_size(zone_bar_, kZoneBarW, rect.h);
  lv_obj_set_pos(zone_bar_, 0, 0);
  lv_obj_set_style_bg_opa(zone_bar_, LV_OPA_COVER, 0);
  lv_obj_set_hidden(zone_bar_, true);

  label_ = lv_label_create(cell_);
  lv_obj_set_style_text_font(label_, &hog_text_12, 0);
  lv_obj_set_style_text_letter_space(label_, 1, 0);
  lv_obj_align(label_, LV_ALIGN_TOP_LEFT, kPad + 2, 3);

  unit_ = lv_label_create(cell_);
  lv_obj_set_style_text_font(unit_, &hog_text_12, 0);
  lv_obj_align(unit_, LV_ALIGN_TOP_RIGHT, -kPad, 3);

  value_ = lv_label_create(cell_);
  fit_value("");

  for (lv_obj_t* l : {label_, unit_, value_}) lv_label_set_text(l, "");
}

void FieldView::fit_value(const std::string& text) {
  NumeralSize size = base_size_;
  const int max_w = rect_.w - 12;
  while (size != NumeralSize::k24 &&
         text_width(text, numeral_font(size)) > max_w) {
    size = static_cast<NumeralSize>(static_cast<int>(size) - 1);
  }
  if (size == size_ && !first_) return;
  size_ = size;
  const lv_font_t* font = numeral_font(size);
  lv_obj_set_style_text_font(value_, font, 0);
  // Centre the digits in the space below the label row; in short cells that puts the
  // baseline 6 px above the bottom edge, which is as low as it goes.
  constexpr int kLabelRow = 22;
  const int digit_h = digit_height(numeral_px(size));
  const int centred = kLabelRow + (rect_.h - kPad - kLabelRow + digit_h) / 2;
  const int baseline = centred < rect_.h - kPad ? centred : rect_.h - kPad;
  const int value_y = baseline - (font->line_height - font->base_line);
  lv_obj_align(value_, LV_ALIGN_TOP_MID, 0, value_y);
}

void FieldView::set(const FormattedField& f, const Palette& p) {
  if (first_ || f.label != last_label_) {
    lv_label_set_text(label_, f.label.c_str());
    last_label_ = f.label;
  }
  if (first_ || f.unit != last_unit_) {
    lv_label_set_text(unit_, f.unit.c_str());
    last_unit_ = f.unit;
  }
  if (first_ || f.value != last_value_) {
    fit_value(f.value);
    lv_label_set_text(value_, f.value.c_str());
    last_value_ = f.value;
  }
  const std::optional<int> zone =
      f.zone_kind != ZoneKind::kNone ? f.zone : std::optional<int>{};
  if (first_ || &p != last_palette_ || zone != last_zone_) {
    lv_obj_set_style_bg_color(cell_, p.bg, 0);
    lv_obj_set_style_text_color(label_, p.text_muted, 0);
    lv_obj_set_style_text_color(unit_, p.text_muted, 0);
    lv_obj_set_style_text_color(value_, p.text, 0);
    if (zone) {
      lv_obj_set_style_bg_color(zone_bar_, zone_color(f.zone_kind, *zone), 0);
      lv_obj_set_hidden(zone_bar_, false);
    } else {
      lv_obj_set_hidden(zone_bar_, true);
    }
    last_palette_ = &p;
    last_zone_ = zone;
  }
  first_ = false;
}

}  // namespace hog
