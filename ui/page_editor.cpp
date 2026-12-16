#include "ui/page_editor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

#include "ui/field_view.hpp"
#include "ui/fonts/fonts.hpp"
#include "ui/images/images.hpp"
#include "ui/status_bar.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kMargin = 12;
constexpr int kGap = 2;
const lv_color_t kWhite = lv_color_hex(0xFFFFFF);

lv_obj_t* plain_box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_scrollable(o, false);
  lv_obj_set_clickable(o, false);
  return o;
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

lv_obj_t* make_screen() {
  lv_obj_t* root = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root);
  lv_obj_set_scrollable(root, false);
  lv_obj_set_size(root, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  return root;
}

// A rounded, tappable box.
lv_obj_t* make_button(lv_obj_t* parent, int x, int y, int w, int h, lv_event_cb_t cb, void* user) {
  lv_obj_t* b = plain_box(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_clickable(b, true);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  return b;
}

// The metric groups of the picker, in order, with their icons.
struct Group {
  std::string_view name;
  const lv_image_dsc_t* icon;
};
const std::array<Group, 9>& groups() {
  static const std::array<Group, 9> kGroups = {{
      {"Speed", &speed_icon_16},
      {"Distance and time", &clock_icon_16},
      {"Elevation", &hill_icon_16},
      {"Heart rate", &heart_icon_16},
      {"Power", &power_icon_16},
      {"Cadence", &speed_cadence_icon_16},
      {"Laps", &lap_icon_16},
      {"Navigation", &route_icon_16},
      {"Device", &device_icon_16},
  }};
  return kGroups;
}

int group_of(FieldId id) {
  const std::string_view g = field_group(id);
  for (std::size_t i = 0; i < groups().size(); ++i) {
    if (groups()[i].name == g) return static_cast<int>(i);
  }
  return 0;
}

std::vector<FieldId> fields_in_group(int group) {
  std::vector<FieldId> out;
  for (int i = 0; i < kFieldCount; ++i) {
    const auto id = static_cast<FieldId>(i);
    if (group_of(id) == group) out.push_back(id);
  }
  return out;
}

// Fills new slots after a layout change, skipping fields already on the page.
constexpr FieldId kFillOrder[] = {
    FieldId::kSpeed,     FieldId::kPower3s,   FieldId::kHeartRate,  FieldId::kDistance,
    FieldId::kMovingTime, FieldId::kAvgSpeed, FieldId::kAscent,     FieldId::kCadence,
    FieldId::kAvgPower,  FieldId::kTimeOfDay, FieldId::kGrade,      FieldId::kAltitude,
    FieldId::kElapsedTime, FieldId::kAvgHeartRate, FieldId::kNormalizedPower, FieldId::kLapTime};

FieldId next_free(const std::vector<FieldId>& used) {
  for (FieldId id : kFillOrder) {
    if (std::find(used.begin(), used.end(), id) == used.end()) return id;
  }
  return FieldId::kSpeed;
}

const char* style_name(ZoneStyle s) {
  switch (s) {
    case ZoneStyle::kOff: return "Off";
    case ZoneStyle::kBar: return "Bar";
    case ZoneStyle::kNumber: return "Number";
    case ZoneStyle::kFill: return "Fill";
    case ZoneStyle::kGauge: return "Gauge";
  }
  return "Off";
}

// Data pages and map pages can turn into each other from the layout picker.
bool switchable(PageKind k) { return k == PageKind::kData || k == PageKind::kMap; }

const char* kind_name(PageKind k) {
  switch (k) {
    case PageKind::kMap: return "Map";
    case PageKind::kElevation: return "Elevation";
    case PageKind::kClimb: return "Climb";
    case PageKind::kData: break;
  }
  return "";
}

// A back arrow and title that together go back when tapped, as on the settings pages.
struct Header {
  lv_obj_t* box;
  lv_obj_t* icon;
  lv_obj_t* title;
  lv_obj_t* right;
};
Header make_header(lv_obj_t* root, const std::string& title, const std::string& right, lv_event_cb_t cb,
                   void* user) {
  Header h{};
  h.box = plain_box(root);
  lv_obj_set_pos(h.box, 0, 20);
  lv_obj_set_size(h.box, 150, 36);
  lv_obj_set_clickable(h.box, true);
  lv_obj_add_event_cb(h.box, cb, LV_EVENT_CLICKED, user);
  h.icon = make_label(h.box, &lv_font_montserrat_14, LV_SYMBOL_LEFT);
  lv_obj_align(h.icon, LV_ALIGN_LEFT_MID, 14, 0);
  h.title = make_label(h.box, &hog_text_18, title.c_str());
  lv_obj_align(h.title, LV_ALIGN_LEFT_MID, 34, 0);
  h.right = make_label(root, &hog_text_12, right.c_str());
  lv_obj_align(h.right, LV_ALIGN_TOP_RIGHT, -kMargin, 32);
  return h;
}

void paint_header(const Header& h, const Palette& p) {
  lv_obj_set_style_text_color(h.icon, p.text_muted, 0);
  lv_obj_set_style_text_color(h.title, p.text, 0);
  lv_obj_set_style_text_color(h.right, p.text_muted, 0);
}

// The sample a zone colour tile shows: a heart rate in zone 2 or a power in zone 5.
struct Sample {
  ZoneKind kind;
  int zone;
  const char* value;
};
Sample sample_for(FieldId id) {
  if (field_zone_kind(id) == ZoneKind::kHeartRate) return {ZoneKind::kHeartRate, 1, "126"};
  return {ZoneKind::kPower, 4, "280"};
}

}  // namespace

// The page view -------------------------------------------------------------------------------

class EditPageView {
 public:
  static constexpr int kTopH = 28;
  static constexpr int kBottomH = 34;

  EditPageView(PageEditor& ed, const PageConfig& c, int index, int count, ThemeMode mode, Units units,
               const LocalTime* local, const RideSnapshot& s)
      : ed_(ed), units_(units), local_(local), mode_(mode) {
    const Palette& p = palette(mode);
    root_ = make_screen();
    lv_obj_set_style_bg_color(root_, p.bg, 0);
    lv_obj_add_event_cb(root_, on_gesture, LV_EVENT_GESTURE, this);

    std::string title = c.name + "  " + std::to_string(index + 1) + "/" + std::to_string(count);
    if (!c.visible) title += ", hidden";
    title_ = make_label(root_, &hog_text_14, title.c_str());
    lv_obj_set_style_text_color(title_, c.visible ? p.text : p.text_muted, 0);
    lv_obj_align(title_, LV_ALIGN_TOP_LEFT, 8, 5);
    done_ = make_button(root_, kScreenW - 8 - 58, 3, 58, 22, on_clicked, this);
    lv_obj_set_style_radius(done_, 6, 0);
    lv_obj_t* dl = make_label(done_, &hog_text_14, "Done");
    lv_obj_center(dl);
    lv_obj_set_style_text_color(dl, kWhite, 0);
    targets_.push_back(done_);

    const int page_h = kScreenH - kTopH - kBottomH;
    lv_obj_t* box = plain_box(root_);
    lv_obj_set_pos(box, 0, kTopH);
    lv_obj_set_size(box, kScreenW, page_h);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, p.divider, 0);
    lv_obj_set_gesture_bubble(box, true);
    const PageLayout layout = to_layout(c, index);
    if (layout.kind != PageKind::kData) {
      // The route view itself needs a route; a plain panel stands in for it here.
      lv_obj_t* panel = plain_box(box);
      lv_obj_set_size(panel, kScreenW, route_view_height(page_h, kGap, static_cast<int>(layout.rows.size())));
      lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
      lv_obj_set_style_bg_color(panel, p.surface, 0);
      lv_obj_t* l = make_label(panel, &hog_text_14, kind_name(layout.kind));
      lv_obj_set_style_text_color(l, p.text_muted, 0);
      lv_obj_center(l);
    }
    int slot = 0;
    for (const CellRect& rect : compute_cells(layout, kScreenW, page_h, kGap)) {
      fields_.push_back(std::make_unique<FieldView>(box, rect));
      ids_.push_back(rect.field);
      lv_obj_t* hit = plain_box(box);
      lv_obj_set_pos(hit, rect.x, rect.y);
      lv_obj_set_size(hit, rect.w, rect.h);
      lv_obj_set_clickable(hit, true);
      lv_obj_set_gesture_bubble(hit, true);
      lv_obj_add_event_cb(hit, on_clicked, LV_EVENT_CLICKED, this);
      lv_obj_add_event_cb(hit, draw_dashes, LV_EVENT_DRAW_POST, this);
      lv_obj_set_style_border_color(hit, p.accent, 0);
      lv_obj_set_style_border_width(hit, 0, 0);
      hits_.push_back(hit);
      ++slot;
    }
    (void)slot;
    update(s);

    const int bw = (kScreenW - 16 - 12) / 3;
    const char* labels[3] = {"Layout", c.visible ? "Hide" : "Show", "+ Screen"};
    const bool enabled[3] = {ed.can_change_layout(), c.visible ? ed.can_hide() : true, ed.can_add()};
    for (int i = 0; i < 3; ++i) {
      lv_obj_t* b = make_button(root_, 8 + i * (bw + 6), kScreenH - kBottomH + 3, bw, kBottomH - 6, on_clicked, this);
      lv_obj_t* l = make_label(b, &hog_text_14, labels[i]);
      lv_obj_center(l);
      if (!enabled[i]) {
        lv_obj_set_clickable(b, false);
        lv_obj_set_style_opa(b, LV_OPA_40, 0);
      }
      buttons_.push_back(b);
      button_labels_.push_back(l);
    }
    paint();
  }
  ~EditPageView() {
    if (root_ != nullptr) lv_obj_delete(root_);
  }
  EditPageView(const EditPageView&) = delete;
  EditPageView& operator=(const EditPageView&) = delete;

  lv_obj_t* root() const { return root_; }

  void update(const RideSnapshot& s) {
    const Palette& p = palette(mode_);
    for (std::size_t i = 0; i < fields_.size(); ++i) {
      fields_[i]->set(format_field(ids_[i], s, units_, local_ != nullptr ? *local_ : LocalTime{}), p);
    }
  }

  // The highlight the buttons move: the fields, then Layout, Hide, + Screen and Done.
  int focus_count() const { return static_cast<int>(hits_.size() + buttons_.size() + 1); }
  void next_focus() {
    for (int tries = 0; tries < focus_count(); ++tries) {
      focus_ = (focus_ + 1) % focus_count();
      if (focus_enabled(focus_)) break;
    }
    paint();
  }
  void press_focus() { act(focus_); }

 private:
  // 0..n-1 fields, n..n+2 the buttons, n+3 Done.
  bool focus_enabled(int f) const {
    const int n = static_cast<int>(hits_.size());
    if (f < n || f == n + 3) return true;
    return lv_obj_is_clickable(buttons_[static_cast<std::size_t>(f - n)]);
  }
  void act(int f) {
    const int n = static_cast<int>(hits_.size());
    PageEditor& ed = ed_;
    if (f < n) {
      ed.post([&ed, f] { ed.open_field(f); });
    } else if (f == n) {
      ed.post([&ed] { ed.open_layout(); });
    } else if (f == n + 1) {
      ed.post([&ed] { ed.toggle_visible(); });
    } else if (f == n + 2) {
      ed.post([&ed] { ed.add_page(); });
    } else {
      ed.post([&ed] { ed.done(); });
    }
  }

  void paint() {
    const Palette& p = palette(mode_);
    lv_obj_set_style_bg_color(done_, p.accent, 0);
    lv_obj_set_style_border_width(done_, focus_ == static_cast<int>(hits_.size()) + 3 ? 2 : 0, 0);
    lv_obj_set_style_border_color(done_, p.text, 0);
    for (std::size_t i = 0; i < hits_.size(); ++i) {
      lv_obj_set_style_border_width(hits_[i], static_cast<int>(i) == focus_ ? 3 : 0, 0);
    }
    for (std::size_t i = 0; i < buttons_.size(); ++i) {
      const bool on = focus_ == static_cast<int>(hits_.size() + i);
      lv_obj_set_style_bg_color(buttons_[i], on ? p.accent : p.surface, 0);
      lv_obj_set_style_text_color(button_labels_[i], on ? kWhite : p.text, 0);
    }
  }

  static void on_clicked(lv_event_t* e) {
    auto* self = static_cast<EditPageView*>(lv_event_get_user_data(e));
    const auto* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    const int n = static_cast<int>(self->hits_.size());
    int f = -1;
    for (int i = 0; i < n; ++i) {
      if (self->hits_[static_cast<std::size_t>(i)] == t) f = i;
    }
    for (std::size_t i = 0; i < self->buttons_.size(); ++i) {
      if (self->buttons_[i] == t) f = n + static_cast<int>(i);
    }
    if (t == self->done_) f = n + 3;
    if (f < 0) return;
    self->focus_ = f;
    self->paint();
    self->act(f);
  }

  static void on_gesture(lv_event_t* e) {
    auto* self = static_cast<EditPageView*>(lv_event_get_user_data(e));
    const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    PageEditor& ed = self->ed_;
    if (dir == LV_DIR_LEFT) ed.post([&ed] { ed.next_page(); });
    if (dir == LV_DIR_RIGHT) ed.post([&ed] { ed.prev_page(); });
  }

  // Dashed outline inside each field, so the rider sees what can be tapped.
  static void draw_dashes(lv_event_t* e) {
    auto* self = static_cast<EditPageView*>(lv_event_get_user_data(e));
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = palette(self->mode_).text_muted;
    d.width = 1;
    d.dash_width = 4;
    d.dash_gap = 3;
    const auto x1 = static_cast<lv_value_precise_t>(a.x1 + 3);
    const auto y1 = static_cast<lv_value_precise_t>(a.y1 + 3);
    const auto x2 = static_cast<lv_value_precise_t>(a.x2 - 3);
    const auto y2 = static_cast<lv_value_precise_t>(a.y2 - 3);
    const lv_point_precise_t pts[5] = {{x1, y1}, {x2, y1}, {x2, y2}, {x1, y2}, {x1, y1}};
    lv_layer_t* layer = lv_event_get_layer(e);
    for (int i = 0; i < 4; ++i) {
      d.p1 = pts[i];
      d.p2 = pts[i + 1];
      lv_draw_line(layer, &d);
    }
  }

  PageEditor& ed_;
  Units units_;
  const LocalTime* local_;
  ThemeMode mode_;
  int focus_ = -1;
  lv_obj_t* root_;
  lv_obj_t* title_;
  lv_obj_t* done_;
  std::vector<lv_obj_t*> targets_;
  std::vector<std::unique_ptr<FieldView>> fields_;
  std::vector<FieldId> ids_;
  std::vector<lv_obj_t*> hits_;
  std::vector<lv_obj_t*> buttons_, button_labels_;
};

// The metric picker ---------------------------------------------------------------------------

class FieldPickerView {
 public:
  static constexpr int kListTop = 90;
  static constexpr int kRowH = 30;
  static constexpr int kRowGap = 4;

  FieldPickerView(PageEditor& ed, int slot, FieldId current, ZoneStyle style, ThemeMode mode, Units units,
                  const LocalTime* local, const RideSnapshot& s)
      : ed_(ed), current_(current), style_(style), mode_(mode), units_(units), local_(local) {
    root_ = make_screen();
    status_ = std::make_unique<StatusBar>(root_);
    header_ = make_header(root_, "Field " + std::to_string(slot + 1), "", on_back, this);
    for (std::size_t g = 0; g < groups().size(); ++g) {
      lv_obj_t* c = plain_box(root_);
      lv_obj_set_size(c, 22, 22);
      lv_obj_set_pos(c, 10 + static_cast<int>(g) * 25, 60);
      lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
      lv_obj_set_clickable(c, true);
      lv_obj_set_ext_click_area(c, 2);
      lv_obj_add_event_cb(c, on_group, LV_EVENT_CLICKED, this);
      lv_obj_t* img = lv_image_create(c);
      lv_image_set_src(img, groups()[g].icon);
      lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
      lv_obj_center(img);
      circles_.push_back(c);
      icons_.push_back(img);
    }
    list_ = plain_box(root_);
    lv_obj_set_pos(list_, 0, kListTop);
    lv_obj_set_scrollable(list_, true);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_set_clickable(list_, true);

    zone_row_ = make_button(root_, kMargin, kScreenH - 34, kScreenW - 2 * kMargin, 30, on_zone, this);
    zone_label_ = make_label(zone_row_, &hog_text_14, "Zone colour");
    lv_obj_align(zone_label_, LV_ALIGN_LEFT_MID, 10, 0);
    zone_value_ = make_label(zone_row_, &hog_text_14, "");
    lv_obj_align(zone_value_, LV_ALIGN_RIGHT_MID, -10, 0);
    hint_ = make_label(root_, &hog_text_12, "Tap, or Lap moves    Start chooses");
    lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -10);
    snap_ = s;
    show_group(group_of(current));
    status_->set(s, local_ != nullptr ? *local_ : LocalTime{}, palette(mode_));
  }
  ~FieldPickerView() {
    status_.reset();
    if (root_ != nullptr) lv_obj_delete(root_);
  }
  FieldPickerView(const FieldPickerView&) = delete;
  FieldPickerView& operator=(const FieldPickerView&) = delete;

  lv_obj_t* root() const { return root_; }
  int group() const { return group_; }
  FieldId highlighted() const { return shown_[static_cast<std::size_t>(selected_)]; }

  void update(const RideSnapshot& s) {
    snap_ = s;
    status_->set(s, local_ != nullptr ? *local_ : LocalTime{}, palette(mode_));
    for (std::size_t i = 0; i < shown_.size(); ++i) lv_label_set_text(values_[i], value_text(shown_[i]).c_str());
  }

  void show_group(int g) {
    group_ = g;
    shown_ = fields_in_group(g);
    lv_obj_clean(list_);
    rows_.clear();
    labels_.clear();
    values_.clear();
    selected_ = 0;
    for (std::size_t i = 0; i < shown_.size(); ++i) {
      if (shown_[i] == current_) selected_ = static_cast<int>(i);
    }
    const bool zoned = field_zone_kind(current_) != ZoneKind::kNone;
    const int list_bottom = zoned ? kScreenH - 40 : kScreenH - 30;
    lv_obj_set_size(list_, kScreenW, list_bottom - kListTop);
    for (std::size_t i = 0; i < shown_.size(); ++i) {
      lv_obj_t* r = make_button(list_, kMargin, static_cast<int>(i) * (kRowH + kRowGap), kScreenW - 2 * kMargin,
                                kRowH, on_row, this);
      lv_obj_t* l = make_label(r, &hog_text_14, std::string(field_name(shown_[i])).c_str());
      lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
      lv_obj_t* v = make_label(r, &hog_text_14, value_text(shown_[i]).c_str());
      lv_obj_align(v, LV_ALIGN_RIGHT_MID, -10, 0);
      rows_.push_back(r);
      labels_.push_back(l);
      values_.push_back(v);
    }
    lv_label_set_text(header_.right, std::string(groups()[static_cast<std::size_t>(g)].name).c_str());
    lv_obj_set_hidden(zone_row_, !zoned);
    lv_obj_set_hidden(hint_, zoned);
    lv_label_set_text(zone_value_, style_name(style_));
    paint();
    if (!rows_.empty()) lv_obj_scroll_to_view(rows_[static_cast<std::size_t>(selected_)], LV_ANIM_OFF);
  }

  // Lap: down the list, then on into the next group.
  void next() {
    if (selected_ + 1 < static_cast<int>(rows_.size())) {
      ++selected_;
      paint();
      lv_obj_scroll_to_view(rows_[static_cast<std::size_t>(selected_)], LV_ANIM_OFF);
      return;
    }
    const FieldId keep = current_;
    current_ = FieldId::kSpeed;  // so the new group starts at its first metric
    show_group((group_ + 1) % static_cast<int>(groups().size()));
    current_ = keep;
    selected_ = 0;
    paint();
    lv_obj_scroll_to_y(list_, 0, LV_ANIM_OFF);
  }

 private:
  std::string value_text(FieldId id) const {
    const FormattedField f = format_field(id, snap_, units_, local_ != nullptr ? *local_ : LocalTime{});
    return f.unit.empty() ? f.value : f.value + " " + f.unit;
  }

  void paint() {
    const Palette& p = palette(mode_);
    lv_obj_set_style_bg_color(root_, p.bg, 0);
    paint_header(header_, p);
    lv_obj_set_style_text_color(hint_, p.text_muted, 0);
    for (std::size_t g = 0; g < circles_.size(); ++g) {
      const bool on = static_cast<int>(g) == group_;
      lv_obj_set_style_bg_color(circles_[g], on ? p.accent : p.surface, 0);
      lv_obj_set_style_outline_width(circles_[g], on ? 2 : 0, 0);
      lv_obj_set_style_outline_pad(circles_[g], 1, 0);
      lv_obj_set_style_outline_color(circles_[g], p.text, 0);
      lv_obj_set_style_image_recolor(icons_[g], on ? kWhite : p.accent, 0);
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      const bool on = static_cast<int>(i) == selected_;
      lv_obj_set_style_bg_color(rows_[i], on ? p.accent : p.surface, 0);
      lv_obj_set_style_text_color(labels_[i], on ? kWhite : p.text, 0);
      lv_obj_set_style_text_color(values_[i], on ? kWhite : p.text_muted, 0);
    }
    lv_obj_set_style_bg_color(zone_row_, p.surface, 0);
    lv_obj_set_style_text_color(zone_label_, p.text, 0);
    lv_obj_set_style_text_color(zone_value_, p.accent, 0);
  }

  static void on_group(lv_event_t* e) {
    auto* self = static_cast<FieldPickerView*>(lv_event_get_user_data(e));
    const auto* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    for (std::size_t g = 0; g < self->circles_.size(); ++g) {
      if (self->circles_[g] != t) continue;
      FieldPickerView* v = self;
      const int group = static_cast<int>(g);
      self->ed_.post([v, group] { v->show_group(group); });
    }
  }
  static void on_row(lv_event_t* e) {
    auto* self = static_cast<FieldPickerView*>(lv_event_get_user_data(e));
    const auto* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    for (std::size_t i = 0; i < self->rows_.size(); ++i) {
      if (self->rows_[i] != t) continue;
      self->selected_ = static_cast<int>(i);
      self->paint();
      PageEditor& ed = self->ed_;
      const FieldId id = self->shown_[i];
      ed.post([&ed, id] { ed.pick_field(id); });
    }
  }
  static void on_zone(lv_event_t* e) {
    auto* self = static_cast<FieldPickerView*>(lv_event_get_user_data(e));
    PageEditor& ed = self->ed_;
    ed.post([&ed] { ed.open_zone_style(); });
  }
  static void on_back(lv_event_t* e) {
    auto* self = static_cast<FieldPickerView*>(lv_event_get_user_data(e));
    PageEditor& ed = self->ed_;
    ed.post([&ed] { ed.back(); });
  }

  PageEditor& ed_;
  FieldId current_;
  ZoneStyle style_;
  ThemeMode mode_;
  Units units_;
  const LocalTime* local_;
  RideSnapshot snap_;
  int group_ = 0;
  int selected_ = 0;
  std::vector<FieldId> shown_;
  lv_obj_t* root_;
  std::unique_ptr<StatusBar> status_;
  Header header_;
  std::vector<lv_obj_t*> circles_, icons_;
  lv_obj_t* list_;
  std::vector<lv_obj_t*> rows_, labels_, values_;
  lv_obj_t* zone_row_;
  lv_obj_t* zone_label_;
  lv_obj_t* zone_value_;
  lv_obj_t* hint_;
};

// The zone colour page ------------------------------------------------------------------------

class ZoneStyleView {
 public:
  ZoneStyleView(PageEditor& ed, FieldId field, ZoneStyle current, ThemeMode mode, const std::string& note)
      : ed_(ed), field_(field), mode_(mode) {
    for (ZoneStyle s : {ZoneStyle::kGauge, ZoneStyle::kFill, ZoneStyle::kBar, ZoneStyle::kNumber, ZoneStyle::kOff}) {
      if (zone_style_allowed(field, s)) styles_.push_back(s);
    }
    for (std::size_t i = 0; i < styles_.size(); ++i) {
      if (styles_[i] == current) selected_ = static_cast<int>(i);
    }
    const Palette& p = palette(mode);
    const Sample sample = sample_for(field);
    const lv_color_t zc = zone_color(sample.kind, sample.zone);
    root_ = make_screen();
    lv_obj_set_style_bg_color(root_, p.bg, 0);
    header_ = make_header(root_, "Zone colour", std::string(field_name(field)), on_back, this);
    paint_header(header_, p);

    // Three tiles a row, so the sample number fits each one.
    const int n = static_cast<int>(styles_.size());
    const int tw = (kScreenW - 2 * kMargin - 2 * 6) / 3;
    constexpr int kRowStep = 72;
    for (int i = 0; i < n; ++i) {
      const ZoneStyle s = styles_[static_cast<std::size_t>(i)];
      const int x = kMargin + (i % 3) * (tw + 6);
      const int y = 60 + (i / 3) * kRowStep;
      lv_obj_t* tile = make_button(root_, x, y, tw, 52, on_tile, this);
      lv_obj_set_style_bg_color(tile, s == ZoneStyle::kFill ? zc : p.bg, 0);
      lv_obj_set_style_border_width(tile, 2, 0);
      if (s == ZoneStyle::kBar) {
        lv_obj_t* bar = plain_box(tile);
        lv_obj_set_size(bar, 5, 52);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, zc, 0);
      }
      lv_obj_t* v = make_label(tile, s == ZoneStyle::kGauge ? &hog_num_24 : &hog_num_32, sample.value);
      lv_obj_set_style_text_color(v, s == ZoneStyle::kFill ? lv_color_hex(0x0B0D10)
                                     : s == ZoneStyle::kNumber ? zc : p.text, 0);
      if (s == ZoneStyle::kGauge) {
        lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 9, -3);
        lv_obj_t* arc = plain_box(tile);
        lv_obj_set_size(arc, tw, 24);
        lv_obj_add_event_cb(arc, draw_mini_gauge, LV_EVENT_DRAW_MAIN, this);
        lv_obj_t* heart = lv_image_create(tile);
        lv_image_set_src(heart, &heart_icon_16);
        lv_obj_set_style_image_recolor_opa(heart, LV_OPA_COVER, 0);
        lv_obj_set_style_image_recolor(heart, zc, 0);
        lv_obj_align(heart, LV_ALIGN_BOTTOM_MID, -21, -7);
      } else {
        lv_obj_center(v);
      }
      lv_obj_t* name = make_label(root_, &hog_text_12, style_name(s));
      lv_obj_set_width(name, tw);
      lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_pos(name, x, y + 55);
      tiles_.push_back(tile);
      names_.push_back(name);
    }
    const int all_y = 60 + ((n + 2) / 3) * kRowStep + 2;
    all_ = make_button(root_, kMargin, all_y, kScreenW - 2 * kMargin, 40, on_all, this);
    all_label_ = make_label(all_, &hog_text_14, "");
    lv_obj_set_width(all_label_, kScreenW - 2 * kMargin - 20);
    lv_label_set_long_mode(all_label_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(all_label_, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_t* note_label = make_label(root_, &hog_text_12, note.c_str());
    lv_obj_set_width(note_label, kScreenW - 2 * kMargin);
    lv_label_set_long_mode(note_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(note_label, kMargin, all_y + 48);
    lv_obj_set_style_text_color(note_label, p.text_muted, 0);
    hint_ = make_label(root_, &hog_text_12, "Tap, or Lap moves    Start chooses");
    lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_text_color(hint_, p.text_muted, 0);
    paint();
  }
  ~ZoneStyleView() {
    if (root_ != nullptr) lv_obj_delete(root_);
  }
  ZoneStyleView(const ZoneStyleView&) = delete;
  ZoneStyleView& operator=(const ZoneStyleView&) = delete;

  lv_obj_t* root() const { return root_; }
  void next() {
    selected_ = (selected_ + 1) % (static_cast<int>(styles_.size()) + 1);
    paint();
  }
  void press() {
    if (selected_ == static_cast<int>(styles_.size())) {
      choose_all();
    } else {
      choose(styles_[static_cast<std::size_t>(selected_)]);
    }
  }

 private:
  // The style "Use on all" applies: the one highlighted, or the field's own while the row is.
  ZoneStyle pending() const {
    return styles_[static_cast<std::size_t>(std::min(selected_, static_cast<int>(styles_.size()) - 1))];
  }
  void choose(ZoneStyle s) {
    PageEditor& ed = ed_;
    ed.post([&ed, s] { ed.pick_style(s, false); });
  }
  void choose_all() {
    PageEditor& ed = ed_;
    const ZoneStyle s = last_tile_;
    ed.post([&ed, s] { ed.pick_style(s, true); });
  }
  void paint() {
    const Palette& p = palette(mode_);
    if (selected_ < static_cast<int>(styles_.size())) last_tile_ = pending();
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
      const bool on = styles_[i] == last_tile_;
      lv_obj_set_style_border_color(tiles_[i], on ? p.accent : p.divider, 0);
      lv_obj_set_style_text_color(names_[i], on ? p.text : p.text_muted, 0);
    }
    const bool all_on = selected_ == static_cast<int>(styles_.size());
    lv_obj_set_style_bg_color(all_, all_on ? p.accent : p.surface, 0);
    lv_obj_set_style_text_color(all_label_, all_on ? kWhite : p.text, 0);
    const char* which = last_tile_ == ZoneStyle::kGauge ? " on all heart rate fields" : " on all heart rate and power fields";
    const std::string text = std::string("Use ") + style_name(last_tile_) + which;
    lv_label_set_text(all_label_, text.c_str());
  }
  static void on_tile(lv_event_t* e) {
    auto* self = static_cast<ZoneStyleView*>(lv_event_get_user_data(e));
    const auto* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    for (std::size_t i = 0; i < self->tiles_.size(); ++i) {
      if (self->tiles_[i] != t) continue;
      self->selected_ = static_cast<int>(i);
      self->paint();
      self->choose(self->styles_[i]);
    }
  }
  static void on_all(lv_event_t* e) {
    auto* self = static_cast<ZoneStyleView*>(lv_event_get_user_data(e));
    self->selected_ = static_cast<int>(self->styles_.size());
    self->paint();
    self->choose_all();
  }
  static void on_back(lv_event_t* e) {
    auto* self = static_cast<ZoneStyleView*>(lv_event_get_user_data(e));
    PageEditor& ed = self->ed_;
    ed.post([&ed] { ed.back(); });
  }
  static void draw_mini_gauge(lv_event_t* e) {
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const float w = static_cast<float>(lv_area_get_width(&a));
    const float r = w * 0.42f;
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.width = 3;
    arc.center.x = a.x1 + static_cast<int32_t>(w / 2);
    arc.center.y = a.y1 + 5 + static_cast<int32_t>(r);
    arc.radius = static_cast<uint16_t>(r);
    for (int i = 0; i < 5; ++i) {
      arc.color = zone_color(ZoneKind::kHeartRate, i);
      arc.start_angle = static_cast<lv_value_precise_t>(225 + 18 * i + 1);
      arc.end_angle = static_cast<lv_value_precise_t>(225 + 18 * (i + 1) - 1);
      lv_draw_arc(lv_event_get_layer(e), &arc);
    }
  }

  PageEditor& ed_;
  FieldId field_;
  ThemeMode mode_;
  std::vector<ZoneStyle> styles_;
  int selected_ = 0;
  ZoneStyle last_tile_ = ZoneStyle::kOff;
  lv_obj_t* root_;
  Header header_;
  std::vector<lv_obj_t*> tiles_, names_;
  lv_obj_t* all_;
  lv_obj_t* all_label_;
  lv_obj_t* hint_;
};

// The layout page -----------------------------------------------------------------------------

class LayoutPickerView {
 public:
  LayoutPickerView(PageEditor& ed, const std::string& current, PageKind kind, int fields, bool can_delete,
                   ThemeMode mode)
      : ed_(ed), mode_(mode) {
    const Palette& p = palette(mode);
    root_ = make_screen();
    lv_obj_set_style_bg_color(root_, p.bg, 0);
    header_ = make_header(root_, "Layout", "now " + std::to_string(fields) + (fields == 1 ? " field" : " fields"),
                          on_back, this);
    paint_header(header_, p);
    for (const LayoutTemplate& t : layout_templates()) {
      // Data pages and the map share the picker, so a data screen can become a map and back.
      const bool same = t.kind == kind || (switchable(t.kind) && switchable(kind));
      if (!same) continue;
      keys_.emplace_back(t.key);
      if (t.key == current) selected_ = static_cast<int>(keys_.size()) - 1;
    }
    const int tw = (kScreenW - 2 * kMargin - 2 * 6) / 3;
    constexpr int kTileH = 50;
    for (std::size_t i = 0; i < keys_.size(); ++i) {
      const int c = static_cast<int>(i) % 3;
      const int r = static_cast<int>(i) / 3;
      lv_obj_t* tile = make_button(root_, kMargin + c * (tw + 6), 58 + r * (kTileH + 4), tw, kTileH, on_tile, this);
      lv_obj_set_style_bg_color(tile, p.surface, 0);
      const LayoutTemplate* t = find_template(keys_[i]);
      std::vector<FieldId> dummy(static_cast<std::size_t>(t->slot_count()), FieldId::kSpeed);
      const PageLayout pl = *make_page("", keys_[i], dummy);
      std::vector<lv_obj_t*> boxes;
      std::vector<CellRect> cells;
      if (t->kind == PageKind::kData) {
        cells = compute_cells(pl, 22, 28, 2);
      } else {
        // A route page in small: the view on top, its rows of fields 5 px tall below.
        const int rows = static_cast<int>(pl.rows.size());
        const int view_h = 28 - rows * 7;
        cells.push_back({0, 0, 22, view_h, FieldId::kSpeed});
        for (int r = 0; r < rows; ++r) {
          cells.push_back({0, view_h + 2 + r * 7, 10, 5, FieldId::kSpeed});
          cells.push_back({12, view_h + 2 + r * 7, 10, 5, FieldId::kSpeed});
        }
      }
      for (const CellRect& cell : cells) {
        lv_obj_t* b = plain_box(tile);
        lv_obj_set_pos(b, (tw - 22) / 2 + cell.x, 5 + cell.y);
        lv_obj_set_size(b, cell.w, cell.h);
        lv_obj_set_style_radius(b, 2, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        boxes.push_back(b);
      }
      // The count; the picture tells the layouts with as many fields apart.
      const int slots = t->slot_count();
      const std::string label = t->kind == PageKind::kMap ? std::string(t->name)  // "Map and 2"
                                : std::to_string(slots) + (slots == 1 ? " field" : " fields");
      lv_obj_t* name = make_label(tile, &hog_text_12, label.c_str());
      lv_obj_align(name, LV_ALIGN_BOTTOM_MID, 0, -2);
      tiles_.push_back(tile);
      names_.push_back(name);
      boxes_.push_back(std::move(boxes));
    }
    if (can_delete) {
      delete_ = make_button(root_, kMargin, kScreenH - 36, kScreenW - 2 * kMargin, 30, on_delete, this);
      delete_label_ = make_label(delete_, &hog_text_14, "Delete this screen");
      lv_obj_center(delete_label_);
    }
    paint();
  }
  ~LayoutPickerView() {
    if (root_ != nullptr) lv_obj_delete(root_);
  }
  LayoutPickerView(const LayoutPickerView&) = delete;
  LayoutPickerView& operator=(const LayoutPickerView&) = delete;

  lv_obj_t* root() const { return root_; }
  void next() {
    const int n = static_cast<int>(keys_.size()) + (delete_ != nullptr ? 1 : 0);
    selected_ = (selected_ + 1) % n;
    paint();
  }
  void press() {
    PageEditor& ed = ed_;
    if (selected_ == static_cast<int>(keys_.size())) {
      ed.post([&ed] { ed.delete_page(); });
      return;
    }
    const std::string key = keys_[static_cast<std::size_t>(selected_)];
    ed.post([&ed, key] { ed.pick_layout(key); });
  }

 private:
  void paint() {
    const Palette& p = palette(mode_);
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
      const bool on = static_cast<int>(i) == selected_;
      lv_obj_set_style_border_width(tiles_[i], on ? 2 : 0, 0);
      lv_obj_set_style_border_color(tiles_[i], p.accent, 0);
      lv_obj_set_style_text_color(names_[i], on ? p.text : p.text_muted, 0);
      for (lv_obj_t* b : boxes_[i]) lv_obj_set_style_bg_color(b, on ? p.accent : p.text_muted, 0);
    }
    if (delete_ != nullptr) {
      const bool on = selected_ == static_cast<int>(keys_.size());
      lv_obj_set_style_bg_color(delete_, on ? p.alert : p.surface, 0);
      lv_obj_set_style_text_color(delete_label_, on ? kWhite : p.alert, 0);
    }
  }
  static void on_tile(lv_event_t* e) {
    auto* self = static_cast<LayoutPickerView*>(lv_event_get_user_data(e));
    const auto* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    for (std::size_t i = 0; i < self->tiles_.size(); ++i) {
      if (self->tiles_[i] != t) continue;
      self->selected_ = static_cast<int>(i);
      self->paint();
      self->press();
    }
  }
  static void on_delete(lv_event_t* e) {
    auto* self = static_cast<LayoutPickerView*>(lv_event_get_user_data(e));
    self->selected_ = static_cast<int>(self->keys_.size());
    self->paint();
    self->press();
  }
  static void on_back(lv_event_t* e) {
    auto* self = static_cast<LayoutPickerView*>(lv_event_get_user_data(e));
    PageEditor& ed = self->ed_;
    ed.post([&ed] { ed.back(); });
  }

  PageEditor& ed_;
  ThemeMode mode_;
  std::vector<std::string> keys_;
  int selected_ = 0;
  lv_obj_t* root_;
  Header header_;
  std::vector<lv_obj_t*> tiles_, names_;
  std::vector<std::vector<lv_obj_t*>> boxes_;
  lv_obj_t* delete_ = nullptr;
  lv_obj_t* delete_label_ = nullptr;
};

// PageEditor ----------------------------------------------------------------------------------

PageEditor::PageEditor(std::vector<PageConfig> configs, int index, ThemeMode mode, Units units,
                       const LocalTime* local, const RideSnapshot& snapshot)
    : configs_(std::move(configs)), index_(index), mode_(mode), units_(units), local_(local), snap_(snapshot) {
  if (configs_.empty()) configs_ = default_page_configs();
  for (PageConfig& c : configs_) {
    if (c.styles.size() != c.fields.size()) {
      c.styles.clear();
      for (FieldId id : c.fields) c.styles.push_back(default_zone_style(id));
    }
  }
  index_ = std::clamp(index_, 0, static_cast<int>(configs_.size()) - 1);
  build();
}

PageEditor::~PageEditor() {
  if (post_queued_) lv_async_call_cancel(run_posted, this);
  // The screen showing is deleted with its view: LVGL warns but copes; the app loads another
  // screen first.
  page_view_.reset();
  picker_.reset();
  style_view_.reset();
  layout_view_.reset();
}

lv_obj_t* PageEditor::root() const {
  switch (view_) {
    case View::kPage: return page_view_->root();
    case View::kPicker: return picker_->root();
    case View::kZoneStyle: return style_view_->root();
    case View::kLayout: return layout_view_->root();
  }
  return page_view_->root();
}

void PageEditor::post(std::function<void()> f) {
  posted_.push_back(std::move(f));
  if (post_queued_) return;
  post_queued_ = true;
  lv_async_call(run_posted, this);
}

void PageEditor::run_posted(void* p) {
  auto* self = static_cast<PageEditor*>(p);
  self->post_queued_ = false;
  // Only the first: it may delete the editor, or build new screens that make the rest stale.
  if (self->posted_.empty()) return;
  const std::function<void()> f = self->posted_.front();
  self->posted_.clear();
  f();
}

void PageEditor::build() {
  // The new screen is loaded before the old one is deleted: LVGL must not be left without one.
  std::unique_ptr<EditPageView> old_page = std::move(page_view_);
  std::unique_ptr<FieldPickerView> old_picker = std::move(picker_);
  std::unique_ptr<ZoneStyleView> old_style = std::move(style_view_);
  std::unique_ptr<LayoutPickerView> old_layout = std::move(layout_view_);
  const PageConfig& c = page();
  const int slot = std::clamp(slot_, 0, static_cast<int>(c.fields.size()) - 1);
  switch (view_) {
    case View::kPage:
      page_view_ = std::make_unique<EditPageView>(*this, c, index_, static_cast<int>(configs_.size()), mode_, units_,
                                                  local_, snap_);
      break;
    case View::kPicker:
      picker_ = std::make_unique<FieldPickerView>(*this, slot, c.fields[static_cast<std::size_t>(slot)],
                                                  c.styles[static_cast<std::size_t>(slot)], mode_, units_, local_, snap_);
      break;
    case View::kZoneStyle: {
      const std::string note = "Zones come from your FTP and max heart rate: Settings > Zones.";
      style_view_ = std::make_unique<ZoneStyleView>(*this, c.fields[static_cast<std::size_t>(slot)],
                                                    c.styles[static_cast<std::size_t>(slot)], mode_, note);
      break;
    }
    case View::kLayout:
      layout_view_ = std::make_unique<LayoutPickerView>(*this, c.layout_key, c.kind,
                                                        static_cast<int>(c.fields.size()), can_delete(), mode_);
      break;
  }
  lv_screen_load(root());
}

void PageEditor::update(const RideSnapshot& s) {
  snap_ = s;
  if (view_ == View::kPage && page_view_) page_view_->update(s);
  if (view_ == View::kPicker && picker_) picker_->update(s);
}

void PageEditor::show_page(int index) {
  index_ = (index % static_cast<int>(configs_.size()) + static_cast<int>(configs_.size())) %
           static_cast<int>(configs_.size());
  view_ = View::kPage;
  build();
}

void PageEditor::next_page() { show_page(index_ + 1); }
void PageEditor::prev_page() { show_page(index_ - 1); }

void PageEditor::open_field(int slot) {
  if (slot < 0 || slot >= static_cast<int>(page().fields.size())) return;
  slot_ = slot;
  view_ = View::kPicker;
  build();
}

void PageEditor::pick_field(FieldId id) {
  PageConfig& c = page();
  const auto s = static_cast<std::size_t>(slot_);
  if (c.fields[s] != id) {
    c.fields[s] = id;
    c.styles[s] = default_zone_style(id);
    changed_ = true;
  }
  view_ = View::kPage;
  build();
}

void PageEditor::open_zone_style() {
  if (field_zone_kind(page().fields[static_cast<std::size_t>(slot_)]) == ZoneKind::kNone) return;
  view_ = View::kZoneStyle;
  build();
}

void PageEditor::pick_style(ZoneStyle style, bool everywhere) {
  PageConfig& c = page();
  const auto s = static_cast<std::size_t>(slot_);
  if (zone_style_allowed(c.fields[s], style) && c.styles[s] != style) {
    c.styles[s] = style;
    changed_ = true;
  }
  if (everywhere) {
    for (PageConfig& pc : configs_) {
      for (std::size_t i = 0; i < pc.fields.size(); ++i) {
        if (field_zone_kind(pc.fields[i]) == ZoneKind::kNone) continue;
        if (!zone_style_allowed(pc.fields[i], style) || pc.styles[i] == style) continue;
        pc.styles[i] = style;
        changed_ = true;
      }
    }
  }
  view_ = View::kPage;
  build();
}

void PageEditor::open_layout() {
  if (!can_change_layout()) return;
  view_ = View::kLayout;
  build();
}

void PageEditor::pick_layout(std::string_view key) {
  const LayoutTemplate* t = find_template(key);
  PageConfig& c = page();
  const bool kind_ok = t != nullptr && (t->kind == c.kind || (switchable(t->kind) && switchable(c.kind)));
  if (kind_ok && t->key != c.layout_key) {
    c.kind = t->kind;
    const auto n = static_cast<std::size_t>(t->slot_count());
    // The fields kept stay in order; new slots get fields not on the page yet.
    if (c.fields.size() > n) {
      c.fields.resize(n);
      c.styles.resize(n);
    }
    while (c.fields.size() < n) {
      const FieldId id = next_free(c.fields);
      c.fields.push_back(id);
      c.styles.push_back(default_zone_style(id));
    }
    c.layout_key = std::string(t->key);
    changed_ = true;
  }
  view_ = View::kPage;
  build();
}

bool PageEditor::can_hide() const {
  int visible = 0;
  for (const PageConfig& c : configs_) visible += c.visible ? 1 : 0;
  return !page().visible || visible > 1;
}

bool PageEditor::can_add() const { return static_cast<int>(configs_.size()) < kMaxPages; }
bool PageEditor::can_delete() const { return configs_.size() > 1; }
bool PageEditor::can_change_layout() const {
  // Data pages and the map have more than one layout; elevation and climb pages have one.
  return page().kind == PageKind::kData || page().kind == PageKind::kMap;
}

void PageEditor::toggle_visible() {
  if (!can_hide()) return;
  page().visible = !page().visible;
  changed_ = true;
  build();
}

void PageEditor::add_page() {
  if (!can_add()) return;
  PageConfig c;
  for (int n = static_cast<int>(configs_.size()) + 1;; ++n) {
    c.name = "PAGE " + std::to_string(n);
    const bool used = std::any_of(configs_.begin(), configs_.end(), [&](const PageConfig& o) { return o.name == c.name; });
    if (!used) break;
  }
  c.layout_key = "hero_4";
  c.fields = {FieldId::kSpeed, FieldId::kHeartRate, FieldId::kPower3s, FieldId::kDistance, FieldId::kMovingTime};
  for (FieldId id : c.fields) c.styles.push_back(default_zone_style(id));
  configs_.insert(configs_.begin() + index_ + 1, std::move(c));
  changed_ = true;
  show_page(index_ + 1);
}

void PageEditor::delete_page() {
  if (!can_delete()) return;
  configs_.erase(configs_.begin() + index_);
  // At least one page must stay visible.
  if (std::none_of(configs_.begin(), configs_.end(), [](const PageConfig& c) { return c.visible; })) {
    configs_.front().visible = true;
  }
  changed_ = true;
  show_page(std::min(index_, static_cast<int>(configs_.size()) - 1));
}

void PageEditor::back() {
  if (view_ == View::kPage) {
    done();
    return;
  }
  view_ = View::kPage;
  build();
}

void PageEditor::done() {
  if (on_done_) {
    const std::function<void()> f = on_done_;  // may delete this editor
    f();
  }
}

void PageEditor::handle(ButtonEvent e) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    back();
    return;
  }
  if (e.press != Press::kShort) return;
  const bool lap = e.key == Key::kLap;
  switch (view_) {
    case View::kPage:
      if (lap) {
        page_view_->next_focus();
      } else {
        page_view_->press_focus();
      }
      break;
    case View::kPicker:
      if (lap) {
        picker_->next();
      } else {
        pick_field(picker_->highlighted());
      }
      break;
    case View::kZoneStyle:
      if (lap) {
        style_view_->next();
      } else {
        style_view_->press();
      }
      break;
    case View::kLayout:
      if (lap) {
        layout_view_->next();
      } else {
        layout_view_->press();
      }
      break;
  }
}

// Settings > Zones ----------------------------------------------------------------------------

ZonesScreen::ZonesScreen(float ftp_w, int max_hr, const UserProfile& zones, ThemeMode mode)
    : ftp_(std::clamp(static_cast<int>(std::lround(ftp_w)), kMinFtp, kMaxFtp)),
      hr_(std::clamp(max_hr, kMinHr, kMaxHr)),
      zones_(zones),
      mode_(mode) {
  root_ = make_screen();
  back_ = plain_box(root_);
  lv_obj_set_pos(back_, 0, 20);
  lv_obj_set_size(back_, 150, 36);
  lv_obj_set_clickable(back_, true);
  lv_obj_add_event_cb(back_, on_event, LV_EVENT_CLICKED, this);
  back_icon_ = make_label(back_, &lv_font_montserrat_14, LV_SYMBOL_LEFT);
  lv_obj_align(back_icon_, LV_ALIGN_LEFT_MID, 14, 0);
  title_ = make_label(back_, &hog_text_18, "Zones");
  lv_obj_align(title_, LV_ALIGN_LEFT_MID, 34, 0);

  const char* names[2] = {"FTP", "Max HR"};
  for (int r = 0; r < 2; ++r) {
    const int y = 62 + r * 50;
    lv_obj_t* row = plain_box(root_);
    lv_obj_set_pos(row, kMargin, y);
    lv_obj_set_size(row, kScreenW - 2 * kMargin, 44);
    lv_obj_set_style_radius(row, 8, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_t* name = make_label(row, &hog_text_14, names[r]);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_t* value = make_label(row, &hog_text_14, "");
    lv_obj_set_width(value, 64);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(value, LV_ALIGN_RIGHT_MID, -38, 0);
    rows_.push_back(row);
    row_labels_.push_back(name);
    values_.push_back(value);
    for (int b = 0; b < 2; ++b) {
      lv_obj_t* btn = plain_box(row);
      lv_obj_set_size(btn, 30, 30);
      lv_obj_align(btn, LV_ALIGN_RIGHT_MID, b == 0 ? -104 : -6, 0);
      lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
      lv_obj_set_clickable(btn, true);
      lv_obj_add_event_cb(btn, on_event, LV_EVENT_CLICKED, this);
      lv_obj_add_event_cb(btn, on_event, LV_EVENT_LONG_PRESSED_REPEAT, this);
      lv_obj_t* sign = make_label(btn, &hog_text_18, b == 0 ? "-" : "+");
      lv_obj_center(sign);
      buttons_.push_back(btn);
      button_labels_.push_back(sign);
    }
  }
  for (int i = 0; i < 2; ++i) {
    lv_obj_t* n = make_label(root_, &hog_text_12, "");
    lv_obj_set_width(n, kScreenW - 2 * kMargin);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(n, kMargin, 170 + i * 58);
    notes_.push_back(n);
  }
  lv_obj_t* hint = make_label(root_, &hog_text_12, "Tap - or +, or Lap moves    Start presses");
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -10);
  notes_.push_back(hint);
  paint();
}

ZonesScreen::~ZonesScreen() {
  if (back_queued_) lv_async_call_cancel(run_back, this);
  if (root_ != nullptr) lv_obj_delete(root_);
}

void ZonesScreen::step_ftp(int steps) {
  ftp_ = std::clamp(ftp_ + steps * kFtpStep, kMinFtp, kMaxFtp);
  paint();
}

void ZonesScreen::step_hr(int steps) {
  hr_ = std::clamp(hr_ + steps, kMinHr, kMaxHr);
  paint();
}

void ZonesScreen::next() {
  selected_ = (selected_ + 1) % 4;
  paint();
}

void ZonesScreen::press() {
  const int dir = selected_ % 2 == 0 ? -1 : 1;
  if (selected_ < 2) {
    step_ftp(dir);
  } else {
    step_hr(dir);
  }
}

void ZonesScreen::paint() {
  const Palette& p = palette(mode_);
  lv_obj_set_style_bg_color(root_, p.bg, 0);
  lv_obj_set_style_text_color(back_icon_, p.text_muted, 0);
  lv_obj_set_style_text_color(title_, p.text, 0);
  lv_label_set_text(values_[0], (std::to_string(ftp_) + " W").c_str());
  lv_label_set_text(values_[1], (std::to_string(hr_) + " bpm").c_str());
  for (std::size_t r = 0; r < rows_.size(); ++r) {
    lv_obj_set_style_bg_color(rows_[r], p.surface, 0);
    lv_obj_set_style_text_color(row_labels_[r], p.text, 0);
    lv_obj_set_style_text_color(values_[r], p.text, 0);
  }
  for (std::size_t b = 0; b < buttons_.size(); ++b) {
    const bool on = static_cast<int>(b) == selected_;
    lv_obj_set_style_bg_color(buttons_[b], on ? p.accent : p.bg, 0);
    lv_obj_set_style_text_color(button_labels_[b], on ? kWhite : p.accent, 0);
  }
  // The zone bounds the values give, as the engine works them out.
  std::string power = "Power zones 1-7 start at 0";
  for (int pct : zones_.power_zone_upper_pct) power += ", " + std::to_string(ftp_ * pct / 100);
  power += " W";
  std::string heart = "Heart rate zones 1-5 start at 0";
  for (int pct : zones_.hr_zone_upper_pct) heart += ", " + std::to_string(hr_ * pct / 100);
  heart += " bpm";
  lv_label_set_text(notes_[0], power.c_str());
  lv_label_set_text(notes_[1], heart.c_str());
  for (lv_obj_t* n : notes_) lv_obj_set_style_text_color(n, p.text_muted, 0);
}

void ZonesScreen::on_event(lv_event_t* e) {
  auto* self = static_cast<ZonesScreen*>(lv_event_get_user_data(e));
  const auto* t = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  if (t == self->back_) {
    if (self->on_back_ && !self->back_queued_) {
      self->back_queued_ = true;
      lv_async_call(run_back, self);
    }
    return;
  }
  for (std::size_t b = 0; b < self->buttons_.size(); ++b) {
    if (self->buttons_[b] != t) continue;
    self->selected_ = static_cast<int>(b);
    self->press();
  }
}

void ZonesScreen::run_back(void* p) {
  auto* self = static_cast<ZonesScreen*>(p);
  self->back_queued_ = false;
  if (self->on_back_) {
    const std::function<void()> f = self->on_back_;  // may delete this screen
    f();
  }
}

}  // namespace hog
