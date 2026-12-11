// ComputerHog desktop simulator: replays a GPX ride through the ride engine and UI.
#include <SDL.h>
#include <lvgl.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/io/gpx.hpp"
#include "core/replay/replay.hpp"
#include "core/ride/ride_engine.hpp"
#include "hal/input.hpp"
#include "platform/sim/headless.hpp"
#include "platform/sim/sdl_input.hpp"
#include "ui/app.hpp"
#include "ui/layout.hpp"
#include "ui/pages_file.hpp"

namespace {

struct Options {
  std::string replay = HOG_DEFAULT_REPLAY;
  std::string pages_file;
  double rate = 1.0;
  hog::ThemeMode theme = hog::ThemeMode::kLight;
  bool headless = false;
  std::vector<int> at;
  std::string out = "out/screens";
  int scale = 1;
};

void usage() {
  std::fprintf(stderr,
               "usage: hog_sim [--replay file.gpx] [--pages pages.json] [--rate x] [--theme light|dark]\n"
               "               [--headless --at s1,s2,... --out dir [--scale n]]\n"
               "keys: 1 = Power, 2 = Lap, 3 = Start (hold for long press), Esc quits\n");
}

bool parse_args(int argc, char** argv, Options& o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const bool has_value = i + 1 < argc;
    if (a == "--replay" && has_value) {
      o.replay = argv[++i];
    } else if (a == "--pages" && has_value) {
      o.pages_file = argv[++i];
    } else if (a == "--rate" && has_value) {
      o.rate = std::atof(argv[++i]);
      if (o.rate <= 0) return false;
    } else if (a == "--theme" && has_value) {
      const std::string t = argv[++i];
      if (t == "light") {
        o.theme = hog::ThemeMode::kLight;
      } else if (t == "dark") {
        o.theme = hog::ThemeMode::kDark;
      } else {
        return false;
      }
    } else if (a == "--headless") {
      o.headless = true;
    } else if (a == "--at" && has_value) {
      std::stringstream ss(argv[++i]);
      std::string item;
      while (std::getline(ss, item, ',')) {
        if (item.empty()) return false;
        o.at.push_back(std::atoi(item.c_str()));
      }
    } else if (a == "--scale" && has_value) {
      o.scale = std::atoi(argv[++i]);
      if (o.scale < 1 || o.scale > 8) return false;
    } else if (a == "--out" && has_value) {
      o.out = argv[++i];
    } else {
      return false;
    }
  }
  return !o.headless || !o.at.empty();
}

bool load_track(const std::string& path, std::vector<hog::TrackPoint>& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    std::fprintf(stderr, "cannot open %s\n", path.c_str());
    return false;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  out = hog::parse_gpx_track(ss.str());
  if (out.empty()) {
    std::fprintf(stderr, "no track points with timestamps in %s\n", path.c_str());
    return false;
  }
  return true;
}

// Reads the rider's pages, printing any problems; falls back to the default pages.
std::vector<hog::PageLayout> load_pages(const std::string& path) {
  if (path.empty()) return hog::default_pages();
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    std::fprintf(stderr, "cannot open %s: using the default pages\n", path.c_str());
    return hog::default_pages();
  }
  std::stringstream ss;
  ss << in.rdbuf();
  hog::PagesLoad load = hog::parse_pages_json(ss.str());
  for (const std::string& e : load.errors) std::fprintf(stderr, "%s: %s\n", path.c_str(), e.c_str());
  return std::move(load.pages);
}

const char* theme_name(hog::ThemeMode m) { return m == hog::ThemeMode::kLight ? "light" : "dark"; }

int run_headless(const Options& o, std::vector<hog::TrackPoint> track) {
  lv_init();
  hog::HeadlessDisplay display;
  hog::RideEngine engine{hog::UserProfile{}};
  hog::Replay replay{std::move(track)};
  const auto pages = load_pages(o.pages_file);
  hog::App app{engine, o.theme, 0, pages};

  std::error_code ec;
  std::filesystem::create_directories(o.out, ec);
  if (ec) {
    std::fprintf(stderr, "cannot create %s\n", o.out.c_str());
    return 1;
  }

  std::vector<int> at = o.at;
  std::sort(at.begin(), at.end());
  engine.start(0);
  int second = 0;
  for (int target : at) {
    for (; second <= target; ++second) {
      const hog::Millis t = static_cast<hog::Millis>(second) * 1000;
      replay.advance_to(t, engine);
      engine.tick(t);
    }
    for (hog::ThemeMode m : {hog::ThemeMode::kLight, hog::ThemeMode::kDark}) {
      app.ride_screen().set_theme(m);
      for (std::size_t p = 0; p < pages.size(); ++p) {
        while (app.ride_screen().page_index() != static_cast<int>(p)) app.ride_screen().next_page();
        app.refresh();
        display.render();
        const std::string path =
            o.out + "/" + pages[p].name + "-" + theme_name(m) + "-" + std::to_string(target) + "s.png";
        if (!display.save_png(path, o.scale)) {
          std::fprintf(stderr, "failed to write %s\n", path.c_str());
          return 1;
        }
      }
    }
  }
  std::printf("wrote %zu screenshots to %s\n", at.size() * pages.size() * 2, o.out.c_str());
  return 0;
}

int run_interactive(const Options& o, std::vector<hog::TrackPoint> track) {
  lv_init();
  lv_display_t* disp = lv_sdl_window_create(240, 320);
  lv_sdl_window_set_zoom(disp, 2);
  lv_sdl_window_set_title(disp, "ComputerHog");
  lv_sdl_mouse_create();
  hog::sdl_input_install();

  hog::RideEngine engine{hog::UserProfile{}};
  hog::Replay replay{std::move(track)};
  hog::App app{engine, o.theme, 0, load_pages(o.pages_file)};
  app.ride_screen().set_theme(o.theme);
  hog::ButtonDecoder buttons;

  const Uint32 wall_start = SDL_GetTicks();
  hog::Millis next_tick = 0;
  while (!hog::sdl_input_quit_requested()) {
    const hog::Millis wall = SDL_GetTicks() - wall_start;
    const auto sim = static_cast<hog::Millis>(static_cast<double>(wall) * o.rate);

    while (auto edge = hog::sdl_input_next()) {
      if (auto ev = buttons.update(edge->key, edge->down, wall)) app.handle(*ev, sim);
    }
    if (auto ev = buttons.poll(wall)) app.handle(*ev, sim);

    bool ticked = false;
    while (next_tick <= sim) {
      replay.advance_to(next_tick, engine);
      engine.tick(next_tick);
      next_tick += 1000;
      ticked = true;
    }
    if (ticked) app.refresh();

    const std::uint32_t idle = lv_timer_handler();
    SDL_Delay(std::min<std::uint32_t>(idle, 10));
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  Options o;
  if (!parse_args(argc, argv, o)) {
    usage();
    return 2;
  }
  std::vector<hog::TrackPoint> track;
  if (!load_track(o.replay, track)) return 1;
  return o.headless ? run_headless(o, std::move(track)) : run_interactive(o, std::move(track));
}
