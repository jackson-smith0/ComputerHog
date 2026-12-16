#include "ui/field_view.hpp"

#include <cmath>
#include <cstdint>

#include "ui/fonts/fonts.hpp"
#include "ui/images/images.hpp"

namespace hog {
namespace {

constexpr int kPad = 6;
constexpr int kZoneBarW = 6;
constexpr float kPi = 3.14159265f;
// Ink on a zone-filled cell: every zone colour is light enough for it.
const lv_color_t kInkOnFill = lv_color_hex(0x0B0D10);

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

bool uses_gauge(const CellRect& r) {
  return r.style == ZoneStyle::kGauge && field_zone_kind(r.field) == ZoneKind::kHeartRate;
}

}  // namespace

FieldView::FieldView(lv_obj_t* parent, CellRect rect)
    : rect_(rect), size_(choose_numeral_size(rect.w, rect.h, max_value_chars(rect.field))) {
  cell_ = plain_box(parent);
  lv_obj_set_pos(cell_, rect.x, rect.y);
  lv_obj_set_size(cell_, rect.w, rect.h);
  lv_obj_set_style_bg_opa(cell_, LV_OPA_COVER, 0);

  zone_bar_ = plain_box(cell_);
  lv_obj_set_size(zone_bar_, kZoneBarW, rect.h);
  lv_obj_set_pos(zone_bar_, 0, 0);
  lv_obj_set_style_bg_opa(zone_bar_, LV_OPA_COVER, 0);
  lv_obj_set_hidden(zone_bar_, true);

  if (uses_gauge(rect)) {
    geo_ = gauge_geometry(rect.w, rect.h);
    size_ = geo_.size;
    gauge_ = plain_box(cell_);
    lv_obj_set_size(gauge_, rect.w, geo_.arc_bottom + 2);
    lv_obj_set_pos(gauge_, 0, 0);
    lv_obj_add_event_cb(gauge_, draw_gauge, LV_EVENT_DRAW_MAIN, this);
    heart_ = lv_image_create(cell_);
    lv_image_set_src(heart_, geo_.heart_px > 20 ? &heart_icon_44 : &heart_icon_20);
    lv_obj_set_style_image_recolor_opa(heart_, LV_OPA_COVER, 0);
  }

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

NumeralSize fit_numeral_size(const CellRect& rect, const std::string& text) {
  NumeralSize size = uses_gauge(rect) ? gauge_geometry(rect.w, rect.h).size
                                      : choose_numeral_size(rect.w, rect.h, max_value_chars(rect.field));
  while (size != NumeralSize::k24 && text_width(text, numeral_font(size)) > rect.w - 12) {
    size = static_cast<NumeralSize>(static_cast<int>(size) - 1);
  }
  return size;
}

void FieldView::fit_value(const std::string& text) {
  const NumeralSize size = fit_numeral_size(rect_, text);
  if (size == size_ && !first_) return;
  size_ = size;
  const lv_font_t* font = numeral_font(size);
  lv_obj_set_style_text_font(value_, font, 0);
  int value_y = value_baseline(rect_.h, size) - (font->line_height - font->base_line);
  if (gauge_ != nullptr) {
    const int baseline = geo_.value_mid_y + digit_height(numeral_px(size)) / 2;
    value_y = baseline - (font->line_height - font->base_line);
  }
  lv_obj_align(value_, LV_ALIGN_TOP_MID, 0, value_y);
}

void FieldView::place_heart() {
  if (heart_ == nullptr) return;
  const int text_w = text_width(last_value_, numeral_font(size_));
  const int gap = geo_.heart_px > 20 ? 6 : 3;
  const int x = rect_.w / 2 - text_w / 2 - gap - geo_.heart_px;
  lv_obj_set_pos(heart_, x < 2 ? 2 : x, geo_.value_mid_y - geo_.heart_px / 2 + 1);
}

void FieldView::draw_gauge(lv_event_t* e) {
  auto* self = static_cast<FieldView*>(lv_event_get_user_data(e));
  lv_layer_t* layer = lv_event_get_layer(e);
  lv_area_t a;
  lv_obj_get_coords(self->gauge_, &a);
  const GaugeGeometry& g = self->geo_;
  const float cx = static_cast<float>(a.x1) + g.cx;
  const float cy = static_cast<float>(a.y1) + g.cy;
  const float start = 270.0f - g.span_deg / 2;
  // A gap of about 2 px between the zones, as an angle at this radius.
  const float gap = 1.0f * 180.0f / (kPi * g.radius);
  lv_draw_arc_dsc_t arc;
  lv_draw_arc_dsc_init(&arc);
  arc.width = g.stroke;
  arc.center.x = static_cast<int32_t>(std::lround(cx));
  arc.center.y = static_cast<int32_t>(std::lround(cy));
  arc.radius = static_cast<uint16_t>(std::lround(g.radius + g.stroke / 2.0f));
  for (int i = 0; i < 5; ++i) {
    arc.color = zone_color(ZoneKind::kHeartRate, i);
    arc.start_angle = static_cast<lv_value_precise_t>(start + g.span_deg * static_cast<float>(i) / 5 + gap);
    arc.end_angle = static_cast<lv_value_precise_t>(start + g.span_deg * static_cast<float>(i + 1) / 5 - gap);
    lv_draw_arc(layer, &arc);
  }
  if (!self->gauge_pos_) return;
  const float ang = (start + g.span_deg * *self->gauge_pos_) * kPi / 180.0f;
  const float out = g.radius + g.stroke * 1.1f;
  const float in = g.radius - g.stroke * 1.1f;
  lv_draw_line_dsc_t line;
  lv_draw_line_dsc_init(&line);
  line.p1.x = static_cast<lv_value_precise_t>(cx + out * std::cos(ang));
  line.p1.y = static_cast<lv_value_precise_t>(cy + out * std::sin(ang));
  line.p2.x = static_cast<lv_value_precise_t>(cx + in * std::cos(ang));
  line.p2.y = static_cast<lv_value_precise_t>(cy + in * std::sin(ang));
  line.round_start = 1;
  line.round_end = 1;
  // An outline in the background colour first, so the marker stands out on any zone.
  line.width = static_cast<int32_t>(std::lround(g.stroke * 0.9f + 2));
  line.color = self->marker_edge_;
  lv_draw_line(layer, &line);
  line.width = g.stroke > 4 ? 4 : 2;
  line.color = self->marker_;
  lv_draw_line(layer, &line);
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
    last_value_ = f.value;
    fit_value(f.value);
    lv_label_set_text(value_, f.value.c_str());
    place_heart();
  }
  if (gauge_ != nullptr && (first_ || f.gauge != gauge_pos_)) {
    gauge_pos_ = f.gauge;
    lv_obj_invalidate(gauge_);
  }
  const ZoneStyle style = field_zone_kind(rect_.field) == ZoneKind::kNone ? ZoneStyle::kOff : rect_.style;
  const std::optional<int> zone =
      f.zone_kind != ZoneKind::kNone && style != ZoneStyle::kOff ? f.zone : std::optional<int>{};
  if (first_ || &p != last_palette_ || zone != last_zone_) {
    const lv_color_t zc = zone ? zone_color(f.zone_kind, *zone) : p.text_muted;
    const bool fill = zone && style == ZoneStyle::kFill;
    lv_obj_set_style_bg_color(cell_, fill ? zc : p.bg, 0);
    lv_obj_set_style_text_color(label_, fill ? kInkOnFill : p.text_muted, 0);
    lv_obj_set_style_text_opa(label_, fill ? LV_OPA_70 : LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(unit_, fill ? kInkOnFill : p.text_muted, 0);
    lv_obj_set_style_text_opa(unit_, fill ? LV_OPA_70 : LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(value_, fill ? kInkOnFill : (zone && style == ZoneStyle::kNumber ? zc : p.text), 0);
    if (zone && style == ZoneStyle::kBar) {
      lv_obj_set_style_bg_color(zone_bar_, zc, 0);
      lv_obj_set_hidden(zone_bar_, false);
    } else {
      lv_obj_set_hidden(zone_bar_, true);
    }
    if (heart_ != nullptr) lv_obj_set_style_image_recolor(heart_, zc, 0);
    marker_ = p.text;
    marker_edge_ = p.bg;
    if (gauge_ != nullptr) lv_obj_invalidate(gauge_);
    last_palette_ = &p;
    last_zone_ = zone;
  }
  first_ = false;
}

}  // namespace hog
