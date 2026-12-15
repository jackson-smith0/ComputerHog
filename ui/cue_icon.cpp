#include "ui/cue_icon.hpp"

#include <cmath>

#include "ui/fonts/fonts.hpp"

namespace hog {
namespace {

// Shapes are drawn in a 56x56 box with y pointing down and scaled to the icon size.
constexpr float kBox = 56;
constexpr float kPi = 3.14159265358979f;

struct Shape {
  int n;
  std::array<lv_point_precise_t, 8> pts;
  bool head;
};

Shape shape_for(CueKind kind) {
  using K = CueKind;
  switch (kind) {
    case K::kRight: return {3, {{{22, 50}, {22, 24}, {48, 24}}}, true};
    case K::kLeft: return {3, {{{34, 50}, {34, 24}, {8, 24}}}, true};
    case K::kSlightRight: return {3, {{{22, 50}, {22, 30}, {44, 10}}}, true};
    case K::kSlightLeft: return {3, {{{34, 50}, {34, 30}, {12, 10}}}, true};
    case K::kSharpRight: return {3, {{{18, 50}, {18, 12}, {44, 38}}}, true};
    case K::kSharpLeft: return {3, {{{38, 50}, {38, 12}, {12, 38}}}, true};
    case K::kUTurn:
      return {7, {{{38, 50}, {38, 24}, {36, 15}, {28, 10}, {20, 15}, {18, 24}, {18, 42}}}, true};
    case K::kStraight: return {2, {{{28, 50}, {28, 8}}}, true};
    case K::kFinish:  // a flag: pole, then the flag back to the pole
      return {4, {{{16, 50}, {16, 8}, {44, 16}, {16, 26}}}, false};
    case K::kSummit:
      return {4, {{{6, 46}, {28, 12}, {50, 46}, {6, 46}}}, false};
    case K::kFood:
    case K::kWater:
    case K::kDanger:
    case K::kGeneric:
      break;
  }
  return {0, {}, false};
}

const char* letter_for(CueKind kind) {
  switch (kind) {
    case CueKind::kFood: return "F";
    case CueKind::kWater: return "W";
    case CueKind::kDanger: return "!";
    default: return "i";
  }
}

}  // namespace

CueIcon::CueIcon(lv_obj_t* parent, int size) : size_(size) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_clickable(root_, false);
  lv_obj_set_size(root_, size, size);

  const int width = size >= 40 ? 6 : 4;
  shaft_ = lv_line_create(root_);
  head_ = lv_line_create(root_);
  for (lv_obj_t* l : {shaft_, head_}) {
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
  }

  ring_ = lv_obj_create(root_);
  lv_obj_remove_style_all(ring_);
  lv_obj_set_clickable(ring_, false);
  lv_obj_set_size(ring_, size - 8, size - 8);
  lv_obj_center(ring_);
  lv_obj_set_style_radius(ring_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(ring_, width - 1, 0);
  letter_ = lv_label_create(ring_);
  lv_obj_set_style_text_font(letter_, &hog_text_18, 0);
  lv_obj_center(letter_);
  lv_obj_set_hidden(ring_, true);
}

void CueIcon::set_shaft(const Pts& pts, int n, bool head, lv_color_t color) {
  const float k = static_cast<float>(size_) / kBox;
  for (int i = 0; i < n; ++i) {
    shaft_pts_[i].x = pts[i].x * k;
    shaft_pts_[i].y = pts[i].y * k;
  }
  lv_line_set_points(shaft_, shaft_pts_.data(), static_cast<std::uint32_t>(n));
  lv_obj_set_style_line_color(shaft_, color, 0);
  lv_obj_set_hidden(shaft_, n < 2);
  lv_obj_set_hidden(ring_, true);

  lv_obj_set_hidden(head_, !head || n < 2);
  if (!head || n < 2) return;
  const lv_point_precise_t tip = shaft_pts_[n - 1];
  const lv_point_precise_t prev = shaft_pts_[n - 2];
  float dx = static_cast<float>(tip.x - prev.x);
  float dy = static_cast<float>(tip.y - prev.y);
  const float len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0) return;
  dx /= len;
  dy /= len;
  const float back = 13 * k;
  const float side = 11 * k;
  const float bx = static_cast<float>(tip.x) - dx * back;
  const float by = static_cast<float>(tip.y) - dy * back;
  head_pts_[0] = {static_cast<lv_value_precise_t>(bx - dy * side), static_cast<lv_value_precise_t>(by + dx * side)};
  head_pts_[1] = tip;
  head_pts_[2] = {static_cast<lv_value_precise_t>(bx + dy * side), static_cast<lv_value_precise_t>(by - dx * side)};
  lv_line_set_points(head_, head_pts_.data(), 3);
  lv_obj_set_style_line_color(head_, color, 0);
}

void CueIcon::set_symbol(const char* letter, lv_color_t color) {
  lv_obj_set_hidden(shaft_, true);
  lv_obj_set_hidden(head_, true);
  lv_obj_set_hidden(ring_, false);
  lv_obj_set_style_border_color(ring_, color, 0);
  lv_obj_set_style_text_color(letter_, color, 0);
  lv_label_set_text(letter_, letter);
}

void CueIcon::set_kind(CueKind kind, lv_color_t color) {
  const Shape sh = shape_for(kind);
  if (sh.n == 0) {
    set_symbol(letter_for(kind), color);
    return;
  }
  set_shaft(sh.pts, sh.n, sh.head, color);
}

void CueIcon::set_pointer(float deg, lv_color_t color) {
  const float a = deg * kPi / 180.0f;
  const float c = std::cos(a);
  const float s = std::sin(a);
  auto rot = [&](float x, float y) {
    const float rx = x - kBox / 2;
    const float ry = y - kBox / 2;
    return lv_point_precise_t{static_cast<lv_value_precise_t>(kBox / 2 + rx * c - ry * s),
                              static_cast<lv_value_precise_t>(kBox / 2 + rx * s + ry * c)};
  };
  Pts pts{};
  pts[0] = rot(28, 50);
  pts[1] = rot(28, 8);
  set_shaft(pts, 2, true, color);
}

}  // namespace hog
