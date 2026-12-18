// ComputerHog desktop simulator: replays a GPX ride through the ride engine and UI.
#include <SDL.h>
#include <lvgl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "core/io/gpx.hpp"
#include "core/map/map_library.hpp"
#include "core/nav/prompter.hpp"
#include "core/nav/route_library.hpp"
#include "core/net/wifi_manager.hpp"
#include "core/record/recorder.hpp"
#include "core/replay/replay.hpp"
#include "core/sensors/sensor_manager.hpp"
#include "hal/fake_ble_central.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/settings/settings_file.hpp"
#include "hal/buzzer.hpp"
#include "hal/fake_wireless.hpp"
#include "hal/input.hpp"
#include "hal/mem_storage.hpp"
#include "platform/host/dir_storage.hpp"
#include "platform/sim/headless.hpp"
#include "platform/sim/phone_bridge.hpp"
#include "platform/sim/sdl_input.hpp"
#include "ui/app.hpp"
#include "ui/config_checks.hpp"
#include "ui/layout.hpp"
#include "ui/map_layer.hpp"
#include "ui/nav_banner.hpp"
#include "ui/pages_file.hpp"
#include "ui/splash_screen.hpp"

namespace {

// A page name as part of a file name: letters, digits, '-' and '_' kept, anything else
// (a '/' in "UP/DOWN", or "../x" that would leave --out) becomes '_'.
std::string file_part(const std::string& name) {
  std::string out;
  for (const char c : name) {
    const bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    out += keep ? c : '_';
  }
  return out.empty() ? "page" : out;
}

struct Options {
  std::string replay = HOG_DEFAULT_REPLAY;
  std::string pages_file;
  std::string route;      // a course file to follow from the start
  std::string nav_replay; // with --flow: the ride used for the navigation screenshots
  bool nav_check = false;
  std::string data_dir = "hog_data";
  std::string maps_dir;  // street maps; empty means <data-dir>/maps
  double rate = 1.0;
  std::optional<hog::ThemeMode> theme;
  bool headless = false;
  bool record = false;
  bool flow = false;
  std::vector<int> at;
  std::string out = "out/screens";
  int scale = 1;
  int bridge = -1;  // phone bridge port; 0 picks a free one
};

void usage() {
  std::fprintf(stderr,
               "usage: hog_sim [--replay file.gpx] [--data-dir dir] [--pages pages.json] [--rate x]\n"
               "               [--theme light|dark] [--maps dir]\n"
               "               [--route course.gpx|tcx|fit]\n"
               "       hog_sim --headless [--at s1,s2,...] [--flow [--route r --nav-replay ride.gpx]]\n"
               "               --out dir [--scale n]\n"
               "       hog_sim --headless --record [--data-dir dir]\n"
               "       hog_sim --headless --nav-check --route course --replay ride.gpx\n"
               "       hog_sim --headless --bridge port [--data-dir dir]\n"
               "--maps dir: folder of Mapsforge .map files drawn under routes (default <data-dir>/maps)\n"
               "--bridge port: serve the phone page (open tools/phone/index.html?bridge=<the url it prints>)\n"
               "               over a local WebSocket; headless, it exits when the page disconnects\n"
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
    } else if (a == "--maps" && has_value) {
      o.maps_dir = argv[++i];
    } else if (a == "--route" && has_value) {
      o.route = argv[++i];
    } else if (a == "--nav-replay" && has_value) {
      o.nav_replay = argv[++i];
    } else if (a == "--nav-check") {
      o.nav_check = true;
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
    } else if (a == "--bridge" && has_value) {
      o.bridge = std::atoi(argv[++i]);
      if (o.bridge < 0 || o.bridge > 65535) return false;
    } else if (a == "--out" && has_value) {
      o.out = argv[++i];
    } else {
      return false;
    }
  }
  if (o.nav_check && o.route.empty()) return false;
  if (!o.nav_replay.empty() && o.route.empty()) return false;
  return !o.headless || !o.at.empty() || o.record || o.flow || o.nav_check || o.bridge >= 0;
}

std::optional<std::vector<std::uint8_t>> read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A course file, printing why it can't be used.
std::optional<hog::Course> load_route(const std::string& path) {
  const auto bytes = read_file(path);
  if (!bytes) {
    std::fprintf(stderr, "cannot open %s\n", path.c_str());
    return std::nullopt;
  }
  auto c = hog::parse_course(*bytes, std::filesystem::path(path).stem().string());
  if (!c) std::fprintf(stderr, "%s is not a route (GPX, TCX or FIT course)\n", path.c_str());
  return c;
}

// Covers the window in black on LVGL's top layer while the backlight is off, so a sleeping
// display goes dark in the simulator as on the device. Other levels leave the window as it is.
class SimBacklight : public hog::Backlight {
 public:
  void set_pct(int pct) override {
    if (cover_ == nullptr) {
      cover_ = lv_obj_create(lv_layer_top());
      lv_obj_remove_style_all(cover_);
      lv_obj_set_size(cover_, LV_PCT(100), LV_PCT(100));
      lv_obj_set_style_bg_color(cover_, lv_color_black(), 0);
      lv_obj_set_clickable(cover_, false);
    }
    lv_obj_set_style_bg_opa(cover_, pct <= 0 ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  }

 private:
  lv_obj_t* cover_ = nullptr;
};

// The simulator's beeper prints what each sound means.
class ConsoleBuzzer : public hog::Buzzer {
 public:
  void play(hog::Sound s) override {
    std::printf("[beep: %s]\n", hog::sound_name(s));
    std::fflush(stdout);
  }
};

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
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
hog::PagesLoad load_pages_file(const std::string& path) {
  hog::PagesLoad load;
  load.pages = hog::default_pages();
  load.used_defaults = true;
  if (path.empty() || !std::filesystem::exists(path)) return load;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    std::fprintf(stderr, "cannot open %s: using the default pages\n", path.c_str());
    return load;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  load = hog::parse_pages_json(ss.str());
  for (const std::string& e : load.errors) std::fprintf(stderr, "%s: %s\n", path.c_str(), e.c_str());
  return load;
}

std::vector<hog::PageLayout> load_pages(const std::string& path) { return load_pages_file(path).pages; }

// A phone link radio for the screenshots: a phone that connects and pairs when told to.
class ScriptedPhoneRadio : public hog::PhoneRadio {
 public:
  void pair_with(std::uint32_t code, const std::string& name) {
    hog::PhoneRadioEvent c;
    c.kind = hog::PhoneRadioEvent::Kind::kConnected;
    c.mtu = 247;
    events_.push_back(c);
    hog::PhoneRadioEvent p;
    p.kind = hog::PhoneRadioEvent::Kind::kControl;
    p.data = {0x0A};
    for (int i = 0; i < 4; ++i) p.data.push_back(static_cast<std::uint8_t>(code >> (8 * i)));
    p.data.insert(p.data.end(), 16, 0x5A);
    p.data.push_back(static_cast<std::uint8_t>(name.size()));
    p.data.insert(p.data.end(), name.begin(), name.end());
    events_.push_back(p);
  }
  void set_advertising(Advertise) override {}
  void poll(std::vector<hog::PhoneRadioEvent>& out) override {
    for (auto& e : events_) out.push_back(std::move(e));
    events_.clear();
  }
  void notify(bool, std::span<const std::uint8_t>) override {}
  std::size_t queued() const override { return 0; }

 private:
  std::vector<hog::PhoneRadioEvent> events_;
};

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
hog::PagesLoad rider_pages(const Options& o) {
  if (!o.pages_file.empty()) return load_pages_file(o.pages_file);
  return load_pages_file((std::filesystem::path(o.data_dir) / "pages.json").string());
}

// The simulator acts out Settings > USB drive: the unit's storage is just a folder here, so
// entering only prints where maps go and Done comes back.
void simulate_usb_drive(hog::App& app, const std::string& maps_dir) {
  app.set_usb_drive(
      [maps_dir] {
        std::printf("USB drive: on the unit the eMMC shows up on the computer; here, copy maps to %s\n",
                    maps_dir.c_str());
        return true;
      },
      [] { std::printf("USB drive: done (the unit restarts)\n"); });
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
  // Each saved ride goes into the index from the bytes already in memory, so the phone's next
  // LIST does not have to read it back.
  hog::RideIndex index{storage};
  recorder.set_on_saved([&index](std::string_view path, std::span<const std::uint8_t> file) {
    index.add(hog::describe_ride_bytes(path, file));
  });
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
  std::vector<std::string> files = storage.list("rides");
  std::erase_if(files, [](const std::string& f) { return !hog::is_ride_file_name(f); });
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
            o.out + "/" + file_part(pages[p].name) + "-" + theme_name(m) + "-" + std::to_string(target) + "s.png";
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
    hog::FakeWifiRadio wifi_radio;
    hog::WifiManager wifi{wifi_radio, &storage};
    hog::FakeUpdater updater;
    app.set_wireless(&wifi, &updater);
    simulate_usb_drive(app, "maps");
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
    auto shot = [&](const char* name) {
      display.render();
      const std::string path = o.out + "/" + name + "-" + theme_name(m) + ".png";
      const bool ok = display.save_png(path, o.scale);
      if (!ok) std::fprintf(stderr, "failed to write %s\n", path.c_str());
      return ok;
    };
    {
      // The startup screen, on its first frame, then back to what the app shows.
      lv_obj_t* before = lv_screen_active();
      hog::SplashScreen splash{m, updater.running_version()};
      splash.show_frame(0);
      lv_screen_load(splash.root());
      if (!shot("SPLASH")) return 1;
      lv_screen_load(before);
    }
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
    // The menu a swipe down from the top opens, then a long Lap closes it.
    app.open_ride_menu();
    if (!shot("MENU")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kLong}, t);
    // Editing the first page: the page with its fields outlined, the metric picker for heart
    // rate, its zone colours and the layouts.
    app.open_page_editor(0);
    if (!shot("EDIT")) return 1;
    app.page_editor()->open_field(2);
    if (!shot("PICKER")) return 1;
    app.page_editor()->open_zone_style();
    if (!shot("ZONESTYLE")) return 1;
    app.page_editor()->back();
    app.page_editor()->open_layout();
    if (!shot("LAYOUTS")) return 1;
    app.page_editor()->back();
    app.page_editor()->done();
    app.handle({hog::Key::kStart, hog::Press::kLong}, t);
    if (!shot("END")) return 1;
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);
    if (!shot("SUMMARY")) return 1;
    // The phone page uploads the ride, then Lap scrolls to the laps.
    app.rides_synced({app.summary_ride()}, t);
    if (!shot("SYNCED")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kShort}, t);
    if (!shot("LAPS")) return 1;
    // Home, the settings and the question a long Power press asks.
    app.show_home();
    if (!shot("HOME")) return 1;
    app.open_settings();
    // Wi-Fi: the networks found, typing the password for one, then joined; and Updates
    // offering a newer release.
    app.open_wifi();
    wifi_radio.step();
    app.tick(t);
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // Hog Barn
    app.keyboard_screen()->set_text("oinkoink");
    if (!shot("PASSWORD")) return 1;
    app.type_password("oinkoink");
    wifi_radio.step();
    app.tick(t);
    if (!shot("WIFI")) return 1;
    app.open_updates();
    updater.set_status({hog::UpdateStage::kAvailable, "v0.5.0", 0, "", ""});
    app.tick(t);
    if (!shot("UPDATES")) return 1;
    // Settings > Phone: the code to type on the phone page, "Paired" once the phone sent it,
    // the Phone page with it connected, and "Forget iPhone?".
    hog::PhonePairing phones{&storage, [] { return 482913u; }};
    ScriptedPhoneRadio phone_radio;
    hog::RouteLibrary phone_routes{storage};
    hog::RideIndex phone_index{storage};
    hog::PhoneLink phone{phone_radio, storage, phone_routes, phone_index, hog::device_config_checks(), &phones};
    app.set_phone(&phones, &phone, [] { return std::string("ComputerHog 4F2A"); });
    app.open_settings();
    app.open_phone();
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // Pair a phone or computer
    if (!shot("PAIRCODE")) return 1;
    phone_radio.pair_with(482913, "iPhone");
    if (const auto r = phone.poll(t); r.paired) app.phone_paired(*r.paired);
    if (!shot("PAIRED")) return 1;
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // OK
    app.tick(t);
    if (!shot("PHONE")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kShort}, t);
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // iPhone
    if (!shot("FORGETPHONE")) return 1;
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);  // Keep
    // Settings, joined to Wi-Fi: its icon is in the status bar.
    app.open_settings();
    app.tick(t);
    if (!shot("SETTINGS")) return 1;
    // The date and time page and the page that sets the clock by hand, in New York time.
    hog::DeviceSettings ds = app.device_settings();
    ds.time_zone = "America/New_York";
    ds.clock_24h = false;
    app.set_time_settings(ds);
    app.open_date_time();
    if (!shot("DATETIME")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kShort}, t);
    app.handle({hog::Key::kStart, hog::Press::kShort}, t);
    if (!shot("SETTIME")) return 1;
    app.open_settings();
    app.handle({hog::Key::kPower, hog::Press::kLong}, t);
    if (!shot("TURNOFF")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kLong}, t);  // Cancel
    app.open_zones();
    if (!shot("ZONES")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kLong}, t);  // back

    // Settings > Sensors: searching finds the three made-up sensors, the strap and the power
    // meter are paired and connect, the speed sensor is paired but away.
    hog::FakeBleCentral radio;
    hog::SensorManager sensors{radio, nullptr, engine};
    app.set_sensors(&sensors);
    hog::Millis bt = t;
    auto settle = [&](int polls) {
      for (int i = 0; i < polls; ++i) {
        bt += 200;
        sensors.poll(bt);
      }
      app.tick(bt);
    };
    app.open_sensors();
    app.open_sensor_search();
    settle(3);
    app.handle({hog::Key::kLap, hog::Press::kShort}, bt);  // from Cancel round to the strap
    if (!shot("ADDSENSOR")) return 1;
    for (std::size_t d = 0; d < 3; ++d) sensors.pair(radio.devices()[d].address);
    radio.set_in_range(2, false);
    settle(20);
    app.open_sensors();
    app.handle({hog::Key::kLap, hog::Press::kShort}, bt);  // from the "+" round to the strap
    if (!shot("SENSORS")) return 1;
    app.set_sensors(nullptr);
  }
  std::printf("wrote 38 flow screenshots to %s\n", o.out.c_str());
  return 0;
}

// Rides the replay along --route and prints each navigation event. Passes when every cue was
// announced in order at least 200 m before it, off course and wrong way were each raised once
// and cleared, and the finish was reached.
int run_nav_check(const Options& o, std::vector<hog::TrackPoint> track) {
  auto course = load_route(o.route);
  if (!course) return 1;
  hog::RideEngine engine{hog::UserProfile{}};
  engine.set_route(std::move(*course));
  const std::vector<hog::Cue> cues = engine.navigator()->course().cues;  // with computed turns
  hog::Replay replay{std::move(track)};
  hog::Prompter prompter;
  engine.start(0);

  std::vector<std::optional<double>> announced(cues.size());
  int order_errors = 0, off_raised = 0, off_cleared = 0, wrong_raised = 0, wrong_cleared = 0;
  bool was_off = false, was_wrong = false, finished = false;
  std::size_t last_index = 0;
  for (hog::Millis t = 0;; t += 1000) {
    replay.advance_to(t, engine);
    engine.tick(t);
    const hog::RideSnapshot& s = engine.snapshot();
    prompter.update(s, t);
    const hog::NavPrompt& p = prompter.prompt();
    const double along = s.route_along_m;
    if (p.alert == hog::NavAlert::kTurn && s.turn_distance_m) {
      const double at = along + *s.turn_distance_m;
      std::size_t best = 0;
      for (std::size_t i = 1; i < cues.size(); ++i) {
        if (std::fabs(cues[i].dist_m - at) < std::fabs(cues[best].dist_m - at)) best = i;
      }
      if (!cues.empty() && !announced[best]) {
        announced[best] = along;
        std::printf("%s%s at %.0f m announced at %.0f m\n",
                    cues[best].kind == hog::CueKind::kFinish ? "" : "turn ",
                    lower(hog::cue_word(cues[best].kind)).c_str(), cues[best].dist_m, along);
        if (best < last_index) ++order_errors;
        last_index = best;
      }
    }
    if (s.off_course != was_off) {
      std::printf("%s at %.0f m (%.0f m from the route)\n", s.off_course ? "off course" : "back on course",
                  along, s.off_route_m);
      (s.off_course ? off_raised : off_cleared)++;
      was_off = s.off_course;
    }
    if (s.wrong_way != was_wrong) {
      std::printf("%s at %.0f m\n", s.wrong_way ? "wrong way" : "right way again", along);
      (s.wrong_way ? wrong_raised : wrong_cleared)++;
      was_wrong = s.wrong_way;
    }
    if (s.route_finished && !finished) {
      std::printf("finished at %.0f m\n", along);
      finished = true;
    }
    if (replay.finished()) break;
  }

  int problems = order_errors;
  for (std::size_t i = 0; i < cues.size(); ++i) {
    if (cues[i].kind == hog::CueKind::kFinish) continue;
    if (!announced[i]) {
      std::printf("PROBLEM: %s at %.0f m was never announced\n", hog::cue_word(cues[i].kind), cues[i].dist_m);
      ++problems;
    } else if (cues[i].dist_m - *announced[i] < 200) {
      std::printf("PROBLEM: %s at %.0f m was announced only %.0f m before it\n", hog::cue_word(cues[i].kind),
                  cues[i].dist_m, cues[i].dist_m - *announced[i]);
      ++problems;
    }
  }
  if (order_errors) std::printf("PROBLEM: turns were announced out of order\n");
  if (off_raised != 1 || off_cleared != 1) {
    std::printf("PROBLEM: off course raised %d and cleared %d times (want 1 and 1)\n", off_raised, off_cleared);
    ++problems;
  }
  if (wrong_raised != 1 || wrong_cleared != 1) {
    std::printf("PROBLEM: wrong way raised %d and cleared %d times (want 1 and 1)\n", wrong_raised, wrong_cleared);
    ++problems;
  }
  if (!finished) {
    std::printf("PROBLEM: the finish was never reached\n");
    ++problems;
  }
  return problems == 0 ? 0 : 1;
}

// Copies `bytes` into the route library under `file`, renaming the route inside XML files.
void add_route(hog::Storage& st, const std::string& file, std::vector<std::uint8_t> bytes,
               const std::string& from_name, const std::string& to_name) {
  std::string text(bytes.begin(), bytes.end());
  if (const auto at = text.find(">" + from_name + "<"); at != std::string::npos) {
    text.replace(at + 1, from_name.size(), to_name);
    bytes.assign(text.begin(), text.end());
  }
  st.write_atomic(std::string(hog::RouteLibrary::kDir) + "/" + file, bytes);
}

// Screenshots of navigation in both themes: the received prompt, the map, the turn banner over
// a data page, off course, the elevation and climb pages and the route list.
// The simulator has no network: every request fails (the screenshots set the sync's status).
struct NoHttp : hog::HttpClient {
  hog::HttpResponse send(const hog::HttpRequest&) override { return {false, 0, "", "No network here"}; }
};

int run_nav_flow(const Options& o, hog::HeadlessDisplay& display) {
  const auto route_bytes = read_file(o.route);
  std::vector<hog::TrackPoint> ride;
  if (!route_bytes || !load_track(o.nav_replay.empty() ? o.replay : o.nav_replay, ride)) return 1;
  const std::filesystem::path dir = std::filesystem::path(o.route).parent_path();
  const std::string ext = std::filesystem::path(o.route).extension().string();
  using F = hog::FieldId;
  std::vector<hog::PageLayout> pages = hog::default_pages();
  pages.push_back(*hog::make_page("PROFILE", "elevation_2", {F::kDistRemaining, F::kAscentRemaining}));
  pages.push_back(*hog::make_page("HILL", "climb_2", {F::kClimbRemaining, F::kClimbAscentLeft}));

  for (hog::ThemeMode m : {hog::ThemeMode::kLight, hog::ThemeMode::kDark}) {
    hog::MemStorage storage;
    const std::string main_file = "Saturday_hills" + ext;
    add_route(storage, main_file, *route_bytes, "ComputerHog test route", "Saturday hills");
    if (auto b = read_file((dir / "nav_loop.gpx").string())) add_route(storage, "Riverside_loop.gpx", *b, "Test loop", "Riverside loop");
    if (auto b = read_file((dir / "nav_flat_noele.gpx").string())) add_route(storage, "Canal_path.gpx", *b, "Flat no elevation", "Canal path");
    add_route(storage, "Old_export.gpx", {'<', 'g', 'p', 'x', '>'}, "", "");
    hog::RouteLibrary library{storage};
    hog::RideEngine engine{hog::UserProfile{}};
    hog::Replay replay{ride};
    hog::App app{engine, m, 0, pages, nullptr, nullptr, &library};
    auto shot = [&](const char* name) {
      app.refresh();
      display.render();
      const std::string path = o.out + "/" + name + "-" + theme_name(m) + ".png";
      const bool ok = display.save_png(path, o.scale);
      if (!ok) std::fprintf(stderr, "failed to write %s\n", path.c_str());
      return ok;
    };
    auto go_to = [&](hog::PageKind kind, int index) {
      for (int i = 0; i < 16; ++i) {
        hog::RideScreen& rs = app.ride_screen();
        if (rs.page_kind() == kind && (index < 0 || rs.page_index() == index)) return;
        rs.next_page();
      }
    };

    // Before any route: the MAP page shows the streets around the rider.
    for (hog::Millis t = 0; t <= 20000; t += 1000) {
      replay.advance_to(t, engine);
      engine.tick(t);
      app.tick(t);
    }
    go_to(hog::PageKind::kMap, -1);
    if (!shot("FREEMAP")) return 1;
    go_to(hog::PageKind::kData, 0);

    app.route_received(std::string(hog::RouteLibrary::kDir) + "/" + main_file);
    if (!shot("RECEIVED")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kShort}, 0);    // from "Later" round to "Navigate"
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // Navigate
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // start the ride
    if (!engine.navigator()) {
      std::fprintf(stderr, "the received route was not followed\n");
      return 1;
    }
    bool turn_done = false, off_done = false, climb_done = false;
    std::optional<hog::Millis> off_since;
    for (hog::Millis t = 0; !replay.finished(); t += 1000) {
      replay.advance_to(t, engine);
      engine.tick(t);
      app.tick(t);
      const hog::RideSnapshot& s = engine.snapshot();
      if (!turn_done && s.next_cue && s.turn_distance_m && *s.turn_distance_m <= 200) {
        go_to(hog::PageKind::kMap, -1);
        if (!shot("MAP")) return 1;
        // The same MAP page with four fields.
        std::vector<hog::PageConfig> four = app.page_configs();
        const std::vector<hog::PageConfig> two = four;
        for (hog::PageConfig& c : four) {
          if (c.kind != hog::PageKind::kMap) continue;
          c.layout_key = "map_4";
          c.fields = {F::kSpeed, F::kHeartRate, F::kPower3s, F::kTurnDistance};
          c.styles.clear();
          for (F f : c.fields) c.styles.push_back(hog::default_zone_style(f));
        }
        app.set_page_configs(four);
        go_to(hog::PageKind::kMap, -1);
        if (!shot("MAP4")) return 1;
        app.set_page_configs(two);
        go_to(hog::PageKind::kData, 0);  // RIDE, with the turn floating over it
        if (!shot("TURN")) return 1;
        turn_done = true;
      }
      if (s.off_course && !off_since) off_since = t;
      if (!off_done && off_since && t >= *off_since + 3000) {
        go_to(hog::PageKind::kData, 0);
        if (!shot("OFFCOURSE")) return 1;
        off_done = true;
      }
      const hog::Climb* climb = engine.navigator()->current_or_next_climb();
      if (!climb_done && climb && s.route_along_m >= (climb->start_m + climb->end_m) / 2 && !s.off_course) {
        go_to(hog::PageKind::kElevation, -1);
        if (!shot("ELEVATION")) return 1;
        go_to(hog::PageKind::kClimb, -1);
        if (!shot("CLIMB")) return 1;
        go_to(hog::PageKind::kData, 0);
        climb_done = true;
      }
      if (turn_done && off_done && climb_done) break;
    }
    if (!(turn_done && off_done && climb_done)) {
      std::fprintf(stderr, "the navigation ride never reached a turn, off course and a climb\n");
      return 1;
    }
    // Signed in to Ride with GPS 13 minutes ago (no Wi-Fi here, so nothing syncs by itself).
    NoHttp no_http;
    hog::RwgpsSync rwgps{no_http, storage, library};
    hog::RwgpsAccount account;
    account.relay = "https://computerhog-relay.example.workers.dev";
    account.token = "sim";
    account.user_name = "Jackson";
    account.last_sync_utc = engine.snapshot().utc_s.value_or(0) - 13 * 60;
    rwgps.save_account(account);
    app.set_route_sync(&rwgps, [](std::function<void()>) {});
    app.open_routes();
    if (!shot("ROUTES")) return 1;
    // The next route's details, how to start it from here, and the question Delete asks.
    app.handle({hog::Key::kLap, hog::Press::kShort}, 0);  // past the sync row
    app.handle({hog::Key::kLap, hog::Press::kShort}, 0);
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);
    if (!shot("ROUTE")) return 1;
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // Navigate
    if (app.mode() != hog::AppMode::kRouteStart) {
      std::fprintf(stderr, "the second route is too close to ask how to start it\n");
      return 1;
    }
    if (!shot("STARTWAY")) return 1;
    app.handle({hog::Key::kLap, hog::Press::kLong}, 0);  // back to the details
    app.handle({hog::Key::kLap, hog::Press::kShort}, 0);
    app.handle({hog::Key::kStart, hog::Press::kShort}, 0);  // Delete
    if (!shot("DELROUTE")) return 1;
    // A Ride with GPS sync on its way, and the Ride with GPS page (hold the sync row).
    hog::RwgpsStatus syncing;
    syncing.stage = hog::RwgpsStatus::Stage::kSyncing;
    syncing.done = 2;
    syncing.total = 12;
    syncing.current = "Cape Ann coastal";
    rwgps.show(syncing);
    app.open_routes();
    if (!shot("SYNCING")) return 1;
    rwgps.show(hog::RwgpsStatus{});
    app.open_rwgps();
    if (!shot("RWGPS")) return 1;
  }
  std::printf("wrote 28 navigation screenshots to %s\n", o.out.c_str());
  return 0;
}

// Starts the phone bridge and prints where the page should connect. Null if the port is taken.
std::unique_ptr<hog::PhoneBridge> start_bridge(const Options& o, hog::Storage& st, hog::RouteLibrary& lib,
                                               hog::RideIndex& index, hog::PhonePairing* pairing) {
  auto bridge = std::make_unique<hog::PhoneBridge>(st, lib, index, hog::device_config_checks(), pairing);
  if (!bridge->listen(static_cast<std::uint16_t>(o.bridge))) {
    std::fprintf(stderr, "could not listen on port %d\n", o.bridge);
    return nullptr;
  }
  // The page link carries the bridge's random token: only a page opened with it can connect.
  std::printf("bridge listening on %s\n", bridge->url().c_str());
  std::printf("open tools/phone/index.html?bridge=%s in Chrome on this computer\n", bridge->url().c_str());
  std::fflush(stdout);
  return bridge;
}

void report(const hog::PhoneBridge::Result& r) {
  if (r.received) std::printf("received %s\n", r.received->c_str());
  if (r.paired) std::printf("paired with %s\n", r.paired->c_str());
  for (const std::string& name : r.synced) std::printf("%s marked synced\n", name.c_str());
  std::fflush(stdout);
}

// Headless: serves one page until it disconnects.
int run_bridge(const Options& o) {
  hog::DirStorage storage{o.data_dir};
  hog::RouteLibrary routes{storage};
  hog::RideIndex index{storage};
  // No pairing: the bridge is a local tool, and its address carries a secret token.
  auto bridge = start_bridge(o, storage, routes, index, nullptr);
  if (!bridge) return 1;
  bool served = false;
  const auto start = std::chrono::steady_clock::now();
  for (;;) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    const hog::PhoneBridge::Result r = bridge->poll(100, ms.count());
    served = served || bridge->link().connected();
    report(r);
    if (served && !bridge->link().connected()) return 0;
  }
}

int run_headless(const Options& o, std::vector<hog::TrackPoint> track) {
  if (o.bridge >= 0) return run_bridge(o);
  if (o.nav_check) return run_nav_check(o, std::move(track));
  if (o.record) return run_record(o, std::move(track));
  lv_init();
  hog::HeadlessDisplay display;
  std::error_code ec;
  std::filesystem::create_directories(o.out, ec);
  if (!o.at.empty()) {
    const int rc = run_pages(o, track, display);
    if (rc != 0) return rc;
  }
  if (!o.flow) return 0;
  const int rc = run_flow(o, track, display);
  return rc != 0 || o.route.empty() ? rc : run_nav_flow(o, display);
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
  // Each saved ride goes into the index from the bytes already in memory, so the phone's next
  // LIST does not have to read it back.
  hog::RideIndex index{storage};
  recorder.set_on_saved([&index](std::string_view path, std::span<const std::uint8_t> file) {
    index.add(hog::describe_ride_bytes(path, file));
  });
  if (auto p = recorder.recover()) std::printf("recovered an unfinished ride: %s/%s\n", o.data_dir.c_str(), p->c_str());
  const hog::ThemeMode theme =
      o.theme.value_or(settings.dark_theme ? hog::ThemeMode::kDark : hog::ThemeMode::kLight);
  hog::RideEngine engine{settings.profile};
  std::string route_name;
  if (!o.route.empty()) {
    auto course = load_route(o.route);
    if (!course) return 1;
    std::printf("following %s\n", course->name.c_str());
    route_name = course->name;
    engine.set_route(std::move(*course));
  }
  hog::Replay replay{std::move(track)};
  ConsoleBuzzer buzzer;
  hog::RouteLibrary routes{storage};
  hog::PagesLoad pages = rider_pages(o);
  hog::App app{engine, theme, settings.utc_offset_min, pages.pages, &recorder, &buzzer, &routes};
  if (!pages.configs.empty()) app.set_page_configs(pages.configs);
  // Pages edited on the screen go to <data-dir>/pages.json, as on the device.
  app.set_on_pages_changed([&](const std::vector<hog::PageConfig>& configs) {
    const std::string text = hog::write_pages_json(configs);
    storage.write_atomic("pages.json", std::vector<std::uint8_t>(text.begin(), text.end()));
    std::printf("pages saved to %s/pages.json\n", o.data_dir.c_str());
    std::fflush(stdout);
  });
  app.set_active_route_name(route_name);
  SimBacklight backlight;
  app.set_backlight(&backlight, settings.brightness_pct);
  simulate_usb_drive(app, o.maps_dir.empty() ? (std::filesystem::path(o.data_dir) / hog::MapLibrary::kDir).string()
                                             : o.maps_dir);
  // Three made-up sensors are around to pair (Settings > Sensors), kept in sensors.json. The
  // replay still feeds heart rate and power: the fake sensors only connect.
  hog::FakeBleCentral radio;
  hog::SensorManager sensors{radio, &storage, engine};
  for (const std::string& e : sensors.load()) {
    std::fprintf(stderr, "%s/sensors.json: %s\n", o.data_dir.c_str(), e.c_str());
  }
  app.set_sensors(&sensors);
  app.set_time_settings(hog::device_settings_of(settings));
  // Keep what the rider changes in Settings.
  app.set_on_settings_changed([&](const hog::DeviceSettings& d) {
    std::printf("theme %s, brightness %d%%, zone %s, %s, time %s, adjust %lld s\n",
                d.dark_theme ? "dark" : "light", d.brightness_pct,
                d.time_zone.empty() ? "(utc_offset_min)" : d.time_zone.c_str(),
                d.clock_24h ? "24h" : "12h", d.time_auto ? "auto" : "manual",
                static_cast<long long>(d.clock_adjust_s));
    std::fflush(stdout);
    const auto bytes = storage.read("settings.json");
    const std::string original = bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
    if (const auto text = hog::set_device_settings_in_json(original, d)) {
      storage.write_atomic("settings.json", std::vector<std::uint8_t>(text->begin(), text->end()));
    } else {
      std::fprintf(stderr, "%s/settings.json: not saving the display over a file that has errors\n",
                   o.data_dir.c_str());
    }
  });
  // Pretend Wi-Fi and updates: networks to join (the password for "Hog Barn" is oinkoink) and a
  // newer release to install.
  hog::FakeWifiRadio wifi_radio;
  hog::WifiManager wifi{wifi_radio, &storage};
  hog::FakeUpdater updater;
  updater.running = "v0.4.0-sim";
  app.set_wireless(&wifi, &updater);
  app.show_home();
  hog::ButtonDecoder buttons;
  // Phones paired with the simulator (Settings > Phone), kept in its data folder.
  std::random_device entropy;
  hog::PhonePairing phones{&storage, [&entropy] { return static_cast<std::uint32_t>(entropy()); }};
  for (const std::string& e : phones.load()) std::fprintf(stderr, "phones.json: %s\n", e.c_str());
  std::unique_ptr<hog::PhoneBridge> bridge;
  if (o.bridge >= 0) {
    bridge = start_bridge(o, storage, routes, index, &phones);
    if (!bridge) return 1;
  }
  app.set_phone(&phones, bridge ? &bridge->link() : nullptr, [] { return std::string("ComputerHog SIM"); });

  const Uint32 wall_start = SDL_GetTicks();
  hog::Millis next_tick = 0;
  while (!hog::sdl_input_quit_requested() && !app.power_off_requested()) {
    const hog::Millis wall = SDL_GetTicks() - wall_start;
    const auto sim = static_cast<hog::Millis>(static_cast<double>(wall) * o.rate);

    while (auto edge = hog::sdl_input_next()) {
      if (auto ev = buttons.update(edge->key, edge->down, wall)) app.handle(*ev, sim);
    }
    if (auto ev = buttons.poll(wall)) app.handle(*ev, sim);
    if (bridge) {
      const hog::PhoneBridge::Result r = bridge->poll(0, sim);
      report(r);
      if (r.paired) app.phone_paired(*r.paired);
      if (r.received) {
        if (*r.received == "pages.json") {
          app.pages_received(load_pages_file((std::filesystem::path(o.data_dir) / "pages.json").string()).configs, sim);
        } else if (*r.received == "settings.json" || *r.received == hog::RwgpsSync::kAccountFile) {
          app.config_received(*r.received, sim);
        } else {
          app.route_received(*r.received);
        }
      }
      app.rides_synced(r.synced, sim);
    }

    sensors.poll(sim);
    while (next_tick <= sim) {
      replay.advance_to(next_tick, engine);
      engine.tick(next_tick);
      wifi_radio.step();
      updater.step();
      app.tick(next_tick);
      next_tick += 1000;
    }

    const std::uint32_t idle = lv_timer_handler();
    SDL_Delay(std::min<std::uint32_t>(idle, 10));
  }
  if (app.power_off_requested()) std::printf("switched off\n");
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
  // Street maps: every .map file in the folder, drawn under the route on the map pages.
  static hog::MapLibrary maps;
  const std::string maps_dir =
      o.maps_dir.empty() ? (std::filesystem::path(o.data_dir) / hog::MapLibrary::kDir).string() : o.maps_dir;
  if (maps.open_dir(maps_dir) > 0) hog::set_map_source(&maps);
  return o.headless ? run_headless(o, std::move(track)) : run_interactive(o, std::move(track));
}
