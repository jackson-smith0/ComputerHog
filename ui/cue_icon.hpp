#pragma once

#include <lvgl.h>

#include <array>

#include "core/nav/course.hpp"

namespace hog {

// A turn arrow or point symbol drawn with lines in a square box, so it needs no icon font.
// Line points live in this object, so it is neither copyable nor movable.
class CueIcon {
 public:
  CueIcon(lv_obj_t* parent, int size);
  CueIcon(const CueIcon&) = delete;
  CueIcon& operator=(const CueIcon&) = delete;

  lv_obj_t* root() const { return root_; }
  void set_kind(CueKind kind, lv_color_t color);
  // A straight arrow turned `deg` clockwise from straight up: the way back to the route.
  void set_pointer(float deg, lv_color_t color);

 private:
  static constexpr int kMaxPts = 8;
  using Pts = std::array<lv_point_precise_t, kMaxPts>;

  void set_shaft(const Pts& pts, int n, bool head, lv_color_t color);
  void set_symbol(const char* letter, lv_color_t color);

  int size_;
  lv_obj_t* root_;
  lv_obj_t* shaft_;
  lv_obj_t* head_;
  lv_obj_t* ring_;
  lv_obj_t* letter_;
  Pts shaft_pts_{};
  std::array<lv_point_precise_t, 3> head_pts_{};
};

}  // namespace hog
