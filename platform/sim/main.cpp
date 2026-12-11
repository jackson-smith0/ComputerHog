// ComputerHog desktop simulator: replays a GPX ride through the ride engine and UI.
#include <SDL.h>
#include <lvgl.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/io/gpx.hpp"
#include "core/record/recorder.hpp"
#include "core/replay/replay.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/settings/settings_file.hpp"
#include "hal/input.hpp"
#include "hal/mem_storage.hpp"
#include "platform/host/dir_storage.hpp"
#include "platform/sim/headless.hpp"
#include "platform/sim/sdl_input.hpp"
#include "ui/app.hpp"
#include "ui/layout.hpp"
#include "ui/pages_file.hpp"

namespace {

struct Options {
  std::string replay = HOG_DEFAULT_REPLAY;
  std::string pages_file;
  std::string data_dir = "hog_data";
  double rate = 1.0;
  std::optional<hog::ThemeMode> theme;
  bool headless = false;
  bool record = false;
  bool flow = false;
  std::vector<int> at;
  std::string out = "out/screens";
  int scale = 1;
};

void usage() {
  std::fprintf(stderr,
               "usage: hog_sim [--replay file.gpx] [--data-dir dir] [--pages pages.json] [--rate x]\n"
               "               [--theme light|dark]\n"
               "       hog_sim --headless [--at s1,s2,...] [--flow] --out dir [--scale n]\n"
               "       hog_sim --headless --record [--data-dir dir]\n"
               "keys: 1 = Power, 2 = Lap, 3 = Start (hold for long press), Esc quits\n");
}

bool parse_args(int argc, char** argv, Options& o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const bool has_value = i + 1 < argc;
    if (a == "--replay" && has_value) {
      o.replay = argv[++i];
    } else if (a == "--data-dir" && has_value) {
      o.data_dir = argv[++i];
    } else if (a == "--record") {
      o.record = true;
    } else if (a == "--flow") {
      o.flow = true;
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
  return !o.headless || !o.at.empty() || o.record || o.flow;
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
  if (path.empty() || !std::filesystem::exists(path)) return hog::default_pages();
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

std::optional<std::int64_t> host_utc() { return static_cast<std::int64_t>(std::time(nullptr)); }

// Settings from <data-dir>/settings.json, printing any problems.
hog::Settings load_settings(hog::Storage& st, const std::string& dir) {
  const auto bytes = st.read("settings.json");
  const std::string text = bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
  hog::SettingsLoad load = hog::parse_settings_json(text);
  for (const std::string& e : load.errors) {
    std::fprintf(stderr, "%s/settings.json: %s\n", dir.c_str(), e.c_str());
  }
  return load.settings;
}

// The rider's pages: --pages if given, else <data-dir>/pages.json if present.
std::vector<hog::PageLayout> rider_pages(const Options& o) {
  if (!o.pages_file.empty()) return load_pages(o.pages_file);
  return load_pages((std::filesystem::path(o.data_dir) / "pages.json").string());
}

// Rides the whole replay, pressing Lap every 10 minutes, then saves it.
int run_record(const Options& o, std::vector<hog::TrackPoint> track) {
  lv_init();
  hog::HeadlessDisplay display;
  hog::DirStorage storage{o.data_dir};
  const hog::Settings settings = load_settings(storage, o.data_dir);
  hog::RideEngine engine{settings.profile};
  hog::Replay replay{std::move(track)};
  hog::Recorder recorder{storage, host_utc};
  if (auto p = recorder.recover()) std::printf("recovered an unfinished ride: %s/%s\n", o.data_dir.c_str(), p->c_str());
  hog::App app{engine, hog::ThemeMode::kLight, settings.utc_offset_min, hog::default_pages(), &recorder};
  app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
  hog::Millis t = 0;
  for (;; t += 1000) {
    replay.advance_to(t, engine);
    engine.tick(t);
    if (replay.finished()) break;
    if (t > 0 && t % 600000 == 0) app.handle({hog::Key::kLap, hog::Press::kShort}, t);
    app.tick(t);
  }
  app.tick(t);
  app.handle({hog::Key::kStart, hog::Press::kLong}, t);
  app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // Save ride
  const auto files = storage.list("rides");
  if (app.summary_title() != "Ride saved" || files.empty()) {
    std::fprintf(stderr, "ride was not saved\n");
    return 1;
  }
  std::printf("saved %zu laps to %s/rides/%s\n", engine.laps().size(), o.data_dir.c_str(),
              files.back().c_str());
  return 0;
}

const char* theme_name(hog::ThemeMode m) { return m == hog::ThemeMode::kLight ? "light" : "dark"; }

int run_pages(const Options& o, std::vector<hog::TrackPoint> track, hog::HeadlessDisplay& display) {
  hog::RideEngine engine{hog::UserProfile{}};
  hog::Replay replay{std::move(track)};
  const auto pages = load_pages(o.pages_file);
  hog::App app{engine, o.theme.value_or(hog::ThemeMode::kLight), 0, pages};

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

// Screenshots of the lap banner, the save prompt and the ride summary, in both themes.
int run_flow(const Options& o, const std::vector<hog::TrackPoint>& track, hog::HeadlessDisplay& display) {
  for (hog::ThemeMode m : {hog::ThemeMode::kLight, hog::ThemeMode::kDark}) {
    hog::MemStorage storage;
    hog::Recorder recorder{storage, nullptr};
    hog::RideEngine engine{hog::UserProfile{}};
    hog::Replay replay{track};
    hog::App app{engine, m, 0, hog::default_pages(), &recorder};
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
    auto shot = [&](const char* name) {
      display.render();
      const std::string path = o.out + "/" + name + "-" + theme_name(m) + ".png";
      const bool ok = display.save_png(path, o.scale);
      if (!ok) std::fprintf(stderr, "failed to write %s\n", path.c_str());
      return ok;
    };
    // Laps at 5 and 10 minutes; the banner is captured 2 s after the second one.
    const hog::Millis end = 900000;
    for (hog::Millis t = 0; t <= end; t += 1000) {
      replay.advance_to(t, engine);
      engine.tick(t);
      if (t == 300000 || t == 600000) app.handle({hog::Key::kLap, hog::Press::kShort}, t);
      app.tick(t);
      if (t == 602000 && !shot("LAP")) return 1;
    }
    const hog::Millis t = end;
    app.handle({hog::Key::kStart, hog::Press::kLong}, t);
    if (!shot("END")) return 1;
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);
    if (!shot("SUMMARY")) return 1;
    app.handle({hog::Key::kPower, hog::Press::kShort}, t);
    if (!shot("LAPS")) return 1;
  }
  std::printf("wrote 8 flow screenshots to %s\n", o.out.c_str());
  return 0;
}

int run_headless(const Options& o, std::vector<hog::TrackPoint> track) {
  if (o.record) return run_record(o, std::move(track));
  lv_init();
  hog::HeadlessDisplay display;
  std::error_code ec;
  std::filesystem::create_directories(o.out, ec);
  if (!o.at.empty()) {
    const int rc = run_pages(o, track, display);
    if (rc != 0) return rc;
  }
  return o.flow ? run_flow(o, track, display) : 0;
}

int run_interactive(const Options& o, std::vector<hog::TrackPoint> track) {
  lv_init();
  lv_display_t* disp = lv_sdl_window_create(240, 320);
  lv_sdl_window_set_zoom(disp, 2);
  lv_sdl_window_set_title(disp, "ComputerHog");
  lv_sdl_mouse_create();
  hog::sdl_input_install();

  hog::DirStorage storage{o.data_dir};
  hog::Settings settings = load_settings(storage, o.data_dir);
  hog::Recorder recorder{storage, host_utc};
  if (auto p = recorder.recover()) std::printf("recovered an unfinished ride: %s/%s\n", o.data_dir.c_str(), p->c_str());
  const hog::ThemeMode theme =
      o.theme.value_or(settings.dark_theme ? hog::ThemeMode::kDark : hog::ThemeMode::kLight);
  hog::RideEngine engine{settings.profile};
  hog::Replay replay{std::move(track)};
  hog::App app{engine, theme, settings.utc_offset_min, rider_pages(o), &recorder};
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

    while (next_tick <= sim) {
      replay.advance_to(next_tick, engine);
      engine.tick(next_tick);
      app.tick(next_tick);
      next_tick += 1000;
    }

    const std::uint32_t idle = lv_timer_handler();
    SDL_Delay(std::min<std::uint32_t>(idle, 10));
  }
  // Keep the theme the rider chose with a long press of Lap.
  const bool dark = app.theme() == hog::ThemeMode::kDark;
  if (dark != settings.dark_theme) {
    const auto bytes = storage.read("settings.json");
    const std::string original = bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
    if (const auto text = hog::set_theme_in_settings_json(original, dark)) {
      storage.write_atomic("settings.json", std::vector<std::uint8_t>(text->begin(), text->end()));
    } else {
      std::fprintf(stderr, "%s/settings.json: not saving the theme over a file that has errors\n",
                   o.data_dir.c_str());
    }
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
