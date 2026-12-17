#include "ui/splash_screen.hpp"

#include "ui/fonts/fonts.hpp"
#include "ui/images/images.hpp"

namespace hog {
namespace {

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kPictureTop = 8;
constexpr int kNameTop = 172;
constexpr int kVersionBottom = 18;

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, text);
  return l;
}

}  // namespace

int SplashScreen::frame_count() { return static_cast<int>(splash_frame_count); }

int SplashScreen::loop_ms() { return static_cast<int>(splash_frame_count * splash_frame_ms); }

SplashScreen::SplashScreen(ThemeMode mode, const std::string& version) {
  const Palette& p = palette(mode);
  root_ = lv_obj_create(nullptr);
  lv_obj_remove_style_all(root_);
  lv_obj_set_scrollable(root_, false);
  lv_obj_set_size(root_, kScreenW, kScreenH);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(root_, p.bg, 0);

  picture_ = lv_image_create(root_);
  lv_image_set_src(picture_, splash_frames[0]);
  lv_obj_align(picture_, LV_ALIGN_TOP_MID, 0, kPictureTop);

  // "Computer" in the text colour and "Hog" in orange, as on the home screen.
  lv_obj_t* name = lv_obj_create(root_);
  lv_obj_remove_style_all(name);
  lv_obj_set_size(name, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(name, LV_FLEX_FLOW_ROW);
  make_label(name, &hog_title_38, p.text, "Computer");
  make_label(name, &hog_title_38, p.accent, "Hog");
  lv_obj_align(name, LV_ALIGN_TOP_MID, 0, kNameTop);

  lv_obj_t* v = make_label(root_, &hog_text_12, p.text_muted, version.c_str());
  lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -kVersionBottom);
}

SplashScreen::~SplashScreen() {
  if (timer_ != nullptr) lv_timer_delete(timer_);
  lv_obj_delete(root_);
}

void SplashScreen::play() {
  if (timer_ == nullptr) timer_ = lv_timer_create(&SplashScreen::on_timer, splash_frame_ms, this);
}

void SplashScreen::show_frame(int n) {
  if (timer_ != nullptr) {
    lv_timer_delete(timer_);
    timer_ = nullptr;
  }
  frame_ = ((n % frame_count()) + frame_count()) % frame_count();
  lv_image_set_src(picture_, splash_frames[frame_]);
}

void SplashScreen::on_timer(lv_timer_t* t) {
  auto* self = static_cast<SplashScreen*>(lv_timer_get_user_data(t));
  if (++self->frame_ >= frame_count()) {
    self->frame_ = 0;
    ++self->loops_;
  }
  lv_image_set_src(self->picture_, splash_frames[self->frame_]);
}

}  // namespace hog
