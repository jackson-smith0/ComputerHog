#pragma once

#include <lvgl.h>

#include <cstdint>
#include <string>
#include <vector>

namespace hog {

// An LVGL display with no window: renders into a 240x320 RGB565 framebuffer that can be
// saved as PNG. Call lv_init() first.
class HeadlessDisplay {
 public:
  HeadlessDisplay();
  void render();
  // scale > 1 enlarges with nearest-neighbour pixels, for crisp images in docs.
  bool save_png(const std::string& path, int scale = 1) const;

 private:
  static void flush(lv_display_t* disp, const lv_area_t* area, std::uint8_t* px);

  lv_display_t* disp_;
  std::vector<std::uint8_t> draw_buf_;
  std::vector<std::uint16_t> fb_;
};

}  // namespace hog
