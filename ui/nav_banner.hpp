#pragma once

#include <lvgl.h>

#include <memory>
#include <string>

#include "core/nav/prompter.hpp"
#include "core/ride/profile.hpp"
#include "ui/cue_icon.hpp"
#include "ui/theme.hpp"

namespace hog {

// The floating navigation banner at the top of the page area: the next turn, or an off-course,
// wrong-way, back-on-course or finish alert. Drawn above the data fields on every page.
class NavBanner {
 public:
  NavBanner(lv_obj_t* parent, int x, int y, int w);
  NavBanner(const NavBanner&) = delete;
  NavBanner& operator=(const NavBanner&) = delete;

  // Shows `p`, or hides the banner when `p.alert` is kNone or excluded by `turns`.
  void show(const NavPrompt& p, Units units, const Palette& palette, bool turns = true);
  bool visible() const;
  // What the banner says in words, e.g. "RIGHT 250 m then LEFT" or "OFF COURSE 120 m".
  const std::string& text() const { return text_; }

 private:
  lv_obj_t* root_;
  std::unique_ptr<CueIcon> icon_;
  lv_obj_t* label_;
  lv_obj_t* value_;
  lv_obj_t* unit_;
  lv_obj_t* then_;
  std::unique_ptr<CueIcon> then_icon_;
  std::string text_;
};

// Upper-case word for a cue kind, as the banner shows it: "RIGHT", "SHARP LEFT", "U-TURN".
const char* cue_word(CueKind kind);

}  // namespace hog
