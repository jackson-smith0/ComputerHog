#include "ui/sensors_screen.hpp"

#include <algorithm>

#include "ui/fonts/fonts.hpp"
#include "ui/images/images.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kColumns = 3;
constexpr int kCellW = 72;
constexpr int kCellH = 92;
constexpr int kGridTop = 96;
constexpr int kCircle = 52;

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

const lv_image_dsc_t* icon_of(SensorKind k) {
  switch (k) {
    case SensorKind::kHeartRate: return &heart_icon_28;
    case SensorKind::kPower: return &power_icon_28;
    case SensorKind::kSpeedCadence: return &speed_cadence_icon_28;
  }
  return &heart_icon_28;
}

std::string status_text(const SensorTile& t) {
  switch (t.state) {
    case LinkState::kConnected:
      return t.battery_pct ? std::to_string(*t.battery_pct) + "%" : "Connected";
    case LinkState::kConnecting: return "Connecting";
    case LinkState::kSearching: return "Searching";
  }
  return "";
}

}  // namespace

SensorsScreen::SensorsScreen(std::vector<SensorTile> tiles, bool can_add, const std::string& subtitle,
                             ThemeMode mode, int initial)
    : mode_(mode), subtitle_(subtitle) {
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);

  // The arrow and title together are one large target for going back, as in the settings.
  back_ = lv_obj_create(root_);
  lv_obj_remove_style_all(back_);
  lv_obj_set_scrollable(back_, false);
  lv_obj_set_pos(back_, 0, 22);
  lv_obj_set_size(back_, 150, 40);
  lv_obj_set_clickable(back_, true);
  lv_obj_add_event_cb(back_, on_clicked, LV_EVENT_CLICKED, this);
  back_icon_ = make_label(back_, &lv_font_montserrat_14, LV_SYMBOL_LEFT);
  lv_obj_align(back_icon_, LV_ALIGN_LEFT_MID, 14, 0);
  title_ = make_label(back_, &hog_text_18, "Sensors");
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 34, 0);
  subtitle_label_ = make_label(root_, &hog_text_14, subtitle.c_str());
  lv_obj_set_pos(subtitle_label_, 16, 64);

  const int left = (kScreenW - kColumns * kCellW) / 2;
  const auto add_cell = [&](const SensorTile* t) {
    const int i = static_cast<int>(cells_.size());
    Cell c{};
    c.box = lv_obj_create(root_);
    lv_obj_remove_style_all(c.box);
    lv_obj_set_scrollable(c.box, false);
    lv_obj_set_size(c.box, kCellW, kCellH);
    lv_obj_set_pos(c.box, left + (i % kColumns) * kCellW, kGridTop + (i / kColumns) * (kCellH + 4));
    lv_obj_set_clickable(c.box, true);
    lv_obj_add_event_cb(c.box, on_clicked, LV_EVENT_CLICKED, this);

    c.circle = lv_obj_create(c.box);
    lv_obj_remove_style_all(c.circle);
    lv_obj_set_scrollable(c.circle, false);
    lv_obj_set_clickable(c.circle, false);  // taps go to the cell
    lv_obj_set_size(c.circle, kCircle, kCircle);
    lv_obj_align(c.circle, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_style_radius(c.circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c.circle, LV_OPA_COVER, 0);
    lv_obj_set_style_outline_pad(c.circle, 3, 0);
    if (t != nullptr) {
      c.symbol = lv_image_create(c.circle);
      lv_image_set_src(c.symbol, icon_of(t->kind));
      lv_obj_set_style_image_recolor_opa(c.symbol, LV_OPA_COVER, 0);
    } else {
      c.symbol = make_label(c.circle, &lv_font_montserrat_14, LV_SYMBOL_PLUS);
      c.is_label = true;
    }
    lv_obj_center(c.symbol);

    c.name = make_label(c.box, &hog_text_12, t != nullptr ? t->name.c_str() : "Add sensor");
    lv_label_set_long_mode(c.name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(c.name, kCellW - 4, lv_font_get_line_height(&hog_text_12));
    lv_obj_set_style_text_align(c.name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(c.name, LV_ALIGN_TOP_MID, 0, kCircle + 12);
    const std::string st = t != nullptr ? status_text(*t) : (can_add ? "" : "Full");
    c.status = make_label(c.box, &hog_text_12, st.c_str());
    lv_obj_set_width(c.status, kCellW - 4);
    lv_obj_set_style_text_align(c.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(c.status, LV_ALIGN_TOP_MID, 0, kCircle + 26);
    c.connected = t != nullptr && t->state == LinkState::kConnected;
    c.dim = t == nullptr && !can_add;
    cells_.push_back(c);
  };
  for (const SensorTile& t : tiles) add_cell(&t);
  add_cell(nullptr);

  hint_ = make_label(root_, &hog_text_12, "Tap, or Lap moves    hold Lap goes back");
  lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -12);
  select(initial);
}

SensorsScreen::~SensorsScreen() {
  if (tap_queued_) lv_async_call_cancel(run_tap, this);
  if (root_ != nullptr) lv_obj_delete(root_);
}

void SensorsScreen::next() { select((selected_ + 1) % count()); }

void SensorsScreen::select(int i) {
  selected_ = std::clamp(i, 0, count() - 1);
  paint();
}

std::string SensorsScreen::name(int i) const {
  return lv_label_get_text(cells_[static_cast<std::size_t>(i)].name);
}

std::string SensorsScreen::status(int i) const {
  return lv_label_get_text(cells_[static_cast<std::size_t>(i)].status);
}

void SensorsScreen::paint() {
  const Palette& p = palette(mode_);
  const lv_color_t white = lv_color_hex(0xFFFFFF);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(back_icon_, p.text_muted, 0);
  lv_obj_set_style_text_color(title_, p.text, 0);
  lv_obj_set_style_text_color(subtitle_label_, p.text_muted, 0);
  lv_obj_set_style_text_color(hint_, p.text_muted, 0);
  for (std::size_t i = 0; i < cells_.size(); ++i) {
    const Cell& c = cells_[i];
    // Connected: filled in orange with a white symbol. Otherwise a plain disc, the symbol in
    // orange while it can be used and grey while dimmed (the "+" when full).
    lv_obj_set_style_bg_color(c.circle, c.connected ? p.accent : p.surface, 0);
    const lv_color_t ink = c.connected ? white : c.dim ? p.text_muted : p.accent;
    if (c.is_label) {
      lv_obj_set_style_text_color(c.symbol, ink, 0);
    } else {
      lv_obj_set_style_image_recolor(c.symbol, ink, 0);
    }
    // The highlight for the buttons is a ring around the disc.
    const bool on = static_cast<int>(i) == selected_;
    lv_obj_set_style_outline_width(c.circle, on ? 3 : 0, 0);
    lv_obj_set_style_outline_color(c.circle, p.text, 0);
    lv_obj_set_style_text_color(c.name, p.text, 0);
    lv_obj_set_style_text_color(c.status, c.connected ? p.accent : p.text_muted, 0);
  }
}

void SensorsScreen::on_clicked(lv_event_t* e) {
  auto* self = static_cast<SensorsScreen*>(lv_event_get_user_data(e));
  const auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  int tapped = kBack;
  for (std::size_t i = 0; i < self->cells_.size(); ++i) {
    if (self->cells_[i].box == target) tapped = static_cast<int>(i);
  }
  if (tapped != kBack) self->select(tapped);
  self->tapped_ = tapped;
  // The handler may close this screen, which must not happen inside LVGL's own event.
  if (self->on_tap_ && !self->tap_queued_) {
    self->tap_queued_ = true;
    lv_async_call(run_tap, self);
  }
}

void SensorsScreen::run_tap(void* p) {
  auto* self = static_cast<SensorsScreen*>(p);
  self->tap_queued_ = false;
  if (self->on_tap_) {
    const std::function<void(int)> f = self->on_tap_;  // the call may delete this screen
    f(self->tapped_);
  }
}

}  // namespace hog
