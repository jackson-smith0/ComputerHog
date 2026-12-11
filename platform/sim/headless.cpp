#include "platform/sim/headless.hpp"

#include <cstring>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace hog {
namespace {

constexpr int kW = 240;
constexpr int kH = 320;

}  // namespace

HeadlessDisplay::HeadlessDisplay() : draw_buf_(kW * kH * 2), fb_(kW * kH, 0) {
  disp_ = lv_display_create(kW, kH);
  lv_display_set_color_format(disp_, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(disp_, draw_buf_.data(), nullptr,
                         static_cast<std::uint32_t>(draw_buf_.size()),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(disp_, flush);
  lv_display_set_user_data(disp_, this);
}

void HeadlessDisplay::flush(lv_display_t* disp, const lv_area_t* area, std::uint8_t* px) {
  auto* self = static_cast<HeadlessDisplay*>(lv_display_get_user_data(disp));
  // FULL render mode: px holds the whole screen, stride kW pixels.
  const auto* src = reinterpret_cast<const std::uint16_t*>(px);
  for (int y = area->y1; y <= area->y2; ++y) {
    std::memcpy(&self->fb_[y * kW + area->x1], &src[y * kW + area->x1],
                static_cast<std::size_t>(area->x2 - area->x1 + 1) * 2);
  }
  lv_display_flush_ready(disp);
}

void HeadlessDisplay::render() {
  lv_obj_invalidate(lv_display_get_screen_active(disp_));
  lv_refr_now(disp_);
}

bool HeadlessDisplay::save_png(const std::string& path) const {
  std::vector<std::uint8_t> rgb(kW * kH * 3);
  for (int i = 0; i < kW * kH; ++i) {
    const std::uint16_t c = fb_[i];
    const unsigned r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
    rgb[i * 3 + 0] = static_cast<std::uint8_t>((r * 527 + 23) >> 6);
    rgb[i * 3 + 1] = static_cast<std::uint8_t>((g * 259 + 33) >> 6);
    rgb[i * 3 + 2] = static_cast<std::uint8_t>((b * 527 + 23) >> 6);
  }
  return stbi_write_png(path.c_str(), kW, kH, 3, rgb.data(), kW * 3) != 0;
}

}  // namespace hog
