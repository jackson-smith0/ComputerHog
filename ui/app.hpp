#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nav/prompter.hpp"
#include "core/nav/route_library.hpp"
#include "core/record/recorder.hpp"
#include "core/ride/ride_engine.hpp"
#include "core/net/wifi_manager.hpp"
#include "core/nav/rwgps_sync.hpp"
#include "core/sensors/sensor_manager.hpp"
#include "core/settings/settings_file.hpp"
#include "core/transfer/phone_link.hpp"
#include "core/transfer/phone_pairing.hpp"
#include "hal/backlight.hpp"
#include "hal/buzzer.hpp"
#include "hal/input.hpp"
#include "hal/updater.hpp"
#include "ui/choice_screen.hpp"
#include "ui/home_screen.hpp"
#include "ui/keyboard_screen.hpp"
#include "ui/layout.hpp"
#include "ui/page_editor.hpp"
#include "ui/route_detail_screen.hpp"
#include "ui/route_list_screen.hpp"
#include "ui/pages_file.hpp"
#include "ui/ride_screen.hpp"
#include "ui/sensors_screen.hpp"
#include "ui/settings_screen.hpp"
#include "ui/summary_screen.hpp"
#include "ui/time_edit_screen.hpp"
#include "ui/theme.hpp"

namespace hog {

enum class AppMode {
  kHome,
  kSettings,
  kRide,
  kEndPrompt,
  kDiscardConfirm,
  kSummary,
  kRouteList,    // the saved routes
  kRouteDetail,  // one of them
  kRouteStart,   // how to start it when far from it
  kRouteDelete,  // "Delete route?"
  kRouteReceived,
  kPowerConfirm,
  kRideMenu,
  kSensors,
  kSensorSearch,
  kSensorForget,
  kDateTime,
  kTimeZone,
  kSetTime,
  kWifi,         // the networks in range
  kWifiNetwork,  // join or forget one
  kPassword,     // typing its password
  kUpdates,
  kUsbDrive,
  kPageEdit,  // editing the data pages (PageEditor)
  kZones,     // Settings > Zones
  kPhone,        // Settings > Phone: pair, and the paired phones
  kPhonePair,    // the pairing code
  kPhonePaired,  // "Paired"
  kPhoneForget,  // "Forget iPhone?"
  kRwgps,         // Routes > hold Sync: Ride with GPS sign-in and sync settings
  kRwgpsPhone,    // how to send the sign-in from the phone
  kRwgpsKeyboard  // typing the relay, email or password
};

// Options of the ride menu, in order.
enum class RideMenuItem { kEditScreen, kRoutes, kSensors, kBrightness, kTheme, kClose };

// Rows of the settings list, in order.
enum class SettingsItem {
  kBrightness, kTheme, kDataScreens, kZones, kDateTime, kSensors, kWifi, kPhone, kUpdates, kUsbDrive,
  kTurnOff
};

// Rows of the date and time page, in order.
enum class DateTimeItem { kAuto, kSetTime, kZone, kClock };

// Glue between buttons, the ride engine, the recorder and the screens.
class App {
 public:
  // `recorder`, `buzzer` and `routes` may be null (no recording, sound or route list, for
  // tests and screenshots).
  App(RideEngine& engine, ThemeMode initial, LocalTime local = LocalTime{},
      std::vector<PageLayout> pages = default_pages(), Recorder* recorder = nullptr,
      Buzzer* buzzer = nullptr, RouteLibrary* routes = nullptr);
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  // Shows the home screen (Ride or Settings), where a finished or discarded ride also returns
  // to. Without it the app starts on the ride screen, as tests and screenshots expect.
  void show_home();
  // Opens the settings list (from home, or directly for tests and screenshots).
  void open_settings();
  // Opens the saved routes over the current screen (from home or the ride menu). Choosing one
  // and Navigate follows it and, when no ride is open, starts the ride.
  void open_routes();
  // The menu a swipe down from the top of a ride page opens: routes, sensors, brightness and
  // theme without leaving the ride.
  void open_ride_menu();
  // The rider's pages, hidden ones included, for editing on the device (the constructor's pages
  // are used until this is called). The ride screen shows the visible ones at once.
  void set_page_configs(std::vector<PageConfig> configs);
  const std::vector<PageConfig>& page_configs() const { return configs_; }
  // Called after the rider changed the pages on the device, to keep them in pages.json.
  void set_on_pages_changed(std::function<void(const std::vector<PageConfig>&)> f) {
    on_pages_changed_ = std::move(f);
  }
  // Edits the data pages, starting on page `config_index` of page_configs() (or the first). From
  // the ride menu ("Edit this screen"), a finger held on a page while no ride is open, or
  // Settings > Data screens. Done goes back to the screen it came from.
  void open_page_editor(int config_index = 0);
  PageEditor* page_editor() { return page_editor_.get(); }
  // Settings > Zones: FTP and max heart rate.
  void open_zones();
  ZonesScreen* zones_screen() { return zones_screen_.get(); }
  // The Bluetooth sensors (may be null: the Sensors entries then do nothing).
  void set_sensors(SensorManager* sensors) { sensors_ = sensors; }
  // The phone link (both may be null: Settings > Phone then does nothing). `unit_name` is what
  // the phone sees in its Bluetooth list ("ComputerHog 4F2A").
  void set_phone(PhonePairing* pairing, const PhoneLink* link, std::function<std::string()> unit_name);
  // Settings > Phone.
  void open_phone();
  // Opens pairing with a new code and shows it (Settings > Phone > Pair a phone or computer).
  void open_phone_pairing(Millis now);
  // A phone paired just now (PhoneLink::Result::paired): "Paired" if the code is on screen.
  void phone_paired(const std::string& name);
  // The paired sensors with their state, and "Add sensor", over the current screen. Opened
  // from the settings or the ride menu; closing goes back to the screen under it.
  // `initial` is the sensor highlighted (default: the "+" to add one).
  void open_sensors(int initial = -1);
  // Searches for sensors and lists them as they are heard; tapping one pairs it.
  void open_sensor_search();
  // The backlight (may be null) and its level, one of kBrightnessSteps, set at once.
  void set_backlight(Backlight* backlight, int brightness_pct);
  int brightness_pct() const { return brightness_pct_; }
  // The time zone, 12/24 hours, automatic time and clock adjustment from settings.json (the
  // theme and brightness come from the constructor and set_backlight). Also sets the engine.
  void set_time_settings(const DeviceSettings& d);
  // What the device itself changes, as it stands now.
  DeviceSettings device_settings() const;
  // Called after the rider changes a setting on the device (or the clock adjustment is learnt
  // from GNSS time), to keep it in settings.json.
  void set_on_settings_changed(std::function<void(const DeviceSettings&)> f) {
    on_settings_changed_ = std::move(f);
  }
  // Wi-Fi and firmware updates, for the Wi-Fi and Updates settings. Either may be null (the
  // rows then say "Not available").
  void set_wireless(WifiManager* wifi, Updater* updater) {
    wifi_ = wifi;
    updater_ = updater;
  }
  // Ride with GPS route sync (null: no sync row). `run` does work on a background task (tests
  // may run it at once); the work only touches `sync`, which the App polls.
  void set_route_sync(RwgpsSync* sync, std::function<void(std::function<void()>)> run) {
    rwgps_ = sync;
    run_background_ = std::move(run);
  }
  // The Ride with GPS page (holding the sync row opens it).
  void open_rwgps();
  // Wi-Fi gets this long to join a saved network before a sync or sign-in gives up.
  static constexpr Millis kSyncJoinMs = 20000;
  // Opens the Wi-Fi networks page or the Updates page (from settings, or directly for tests).
  void open_wifi();
  void open_updates();
  KeyboardScreen* keyboard_screen() { return keyboard_.get(); }
  // Types into the password page and presses its tick key, as a rider would (for tests).
  void type_password(const std::string& text);
  // Opens the date and time page (from Settings, or directly for tests and screenshots).
  void open_date_time();
  const LocalTime& local_time() const { return local_; }
  const TimeEditScreen* time_edit_screen() const { return time_edit_.get(); }
  // USB drive mode (Settings > USB drive), for copying maps: `enter` hands the storage to a
  // computer over USB and returns false if it could not; `leave` takes it back (the unit
  // restarts). Without them the row says the mode is not available here.
  void set_usb_drive(std::function<bool()> enter, std::function<void()> leave) {
    usb_enter_ = std::move(enter);
    usb_leave_ = std::move(leave);
  }
  // True once the rider confirmed switching off (a ride open was saved first).
  bool power_off_requested() const { return power_off_requested_; }
  // Display sleep: a short Power press turns the backlight off. The next button press or a tap
  // on the glass wakes it and does nothing else, except a Power hold, which still asks to turn
  // off. With no ride running, the display also sleeps after kSleepAfterMs without input; a
  // display a tap woke during a ride does too (rain or a glove brushing it lights it a minute
  // at most), until a button is pressed.
  bool asleep() const { return asleep_; }
  void sleep_display();
  void wake_display();
  static constexpr Millis kSleepAfterMs = 60000;
  // How long a turn or off-course cue lights a sleeping display.
  static constexpr Millis kCueWakeMs = 15000;

  // A long Power press asks to switch off, from any screen; holding it again on that question
  // confirms. Everything else goes to the screen showing.
  void handle(ButtonEvent e, Millis now);
  // Call once per second after RideEngine::tick: records, expires the lap banner, redraws.
  void tick(Millis now);
  void refresh();

  RideScreen& ride_screen() { return screen_; }
  const HomeScreen* home_screen() const { return home_.get(); }
  const SettingsScreen* settings_screen() const { return settings_.get(); }
  const SettingsScreen* date_time_screen() const { return date_time_.get(); }
  ThemeMode theme() const { return theme_; }
  AppMode mode() const { return mode_; }
  std::string summary_title() const { return summary_ ? summary_->title() : std::string(); }
  // The file name of the ride on the summary, empty if it was not saved.
  const std::string& summary_ride() const { return summary_ride_; }
  std::string summary_note() const { return summary_ ? summary_->note() : std::string(); }
  // The phone page uploaded `n` rides to Strava: "SYNCED n rides" for 3 s, and the summary,
  // if up, says the ride is on Strava. Nothing happens for 0.
  void rides_synced(const std::vector<std::string>& names, Millis now);
  // settings.json or pages.json arrived from the phone; it is used from the next start.
  void config_received(const std::string& file, Millis now);
  // A pages.json from the phone, already saved: used at once, so an edit on the unit afterwards
  // starts from it. An editor left open is closed without saving. Ignored if it has no pages.
  void pages_received(std::vector<PageConfig> configs, Millis now);
  // The question or list on screen, if any.
  const ChoiceScreen* choice_screen() const { return choice_.get(); }
  // The Sensors page, while it is up.
  const SensorsScreen* sensors_screen() const { return sensors_screen_.get(); }
  // A route file just arrived (from the phone): asks "Navigate" or "Later", with "Later"
  // highlighted. Waits while another question is up. During a ride it is shown at once (it
  // keeps recording underneath) and closed as "Later" after 10 s; there short Start and Lap
  // still pause and lap (and close it), tapping chooses and a long Start navigates.
  void route_received(const std::string& path);
  // Routes listed at most (seven LVGL objects each); the one being followed is always among
  // them, first.
  static constexpr std::size_t kMaxPickerRoutes = 40;
  const RouteListScreen* route_list() const { return route_list_.get(); }
  const RouteDetailScreen* route_detail_screen() const { return route_detail_.get(); }
  // Where a lead-in is taking the rider (the route's start or its nearest point), if any.
  const std::optional<LatLon>& lead_target() const { return lead_to_; }
  const std::string& active_route_path() const { return active_route_path_; }
  const std::string& active_route_name() const { return active_route_name_; }
  // Names a route given to the engine directly (not from the route list), for the picker.
  void set_active_route_name(std::string name) { active_route_name_ = std::move(name); }

 private:
  // The screen under a question or list, shown again when it closes.
  enum class Base { kRide, kHome, kSettings, kSummary, kDateTime };

  void handle_ride(ButtonEvent e, Millis now);
  void handle_page_edit(ButtonEvent e, Millis now);
  void close_page_editor();
  void close_zones();
  std::string data_screens_value() const;
  std::string zones_value() const;
  void handle_home(ButtonEvent e, Millis now);
  void handle_settings(ButtonEvent e, Millis now);
  void handle_choice(ButtonEvent e, Millis now);
  void choose(int pick, Millis now);
  void choose_home(int option, Millis now);
  void choose_setting(int row, Millis now);
  void load_choice(std::unique_ptr<ChoiceScreen> next, AppMode mode);
  void show_base();
  void close_choice();
  void after_ride();
  void go_home();
  void open_power_confirm();
  void open_usb_drive();
  void turn_off(Millis now);
  bool ride_open() const;
  void set_theme(ThemeMode mode);
  void step_brightness();
  void handle_date_time(ButtonEvent e, Millis now);
  void choose_date_time(int row, Millis now);
  void handle_set_time(ButtonEvent e, Millis now);
  void open_time_zones();
  void open_set_time();
  void close_set_time(bool save);
  void back_to_settings();
  void learn_clock_adjust();
  void sleep_when_idle(Millis now);
  void refresh_date_time_values();
  void settings_changed();
  void toggle_theme();
  std::string ride_detail() const;
  void open_end_prompt();
  void open_discard_confirm();
  void play(Sound s);  // on the buzzer, when there is one
  void save(Millis now);
  void discard(Millis now);
  void back_to_ride();
  // Shows the big pause or resume alert when the ride state changes on the ride screen.
  void watch_state(Millis now);
  // The saved routes, with row `initial` highlighted (or the first).
  void open_route_list(int initial = 0);
  void open_route_detail(int index);
  void open_route_start(double off_m);
  void open_route_delete();
  void handle_route_screens(ButtonEvent e, Millis now);
  void choose_route_list(int row);
  void choose_route_detail(int button, Millis now);
  // How to start the route on the details page.
  enum class StartWay { kToStart, kToNearest, kJustStart };
  void begin_route(StartWay way, Millis now);
  // Shows the lead-in on the banner, and ends it near its target. True while it lasts.
  bool lead_in(Millis now);
  void delete_route();
  bool sensor_mode() const;
  void open_sensor_forget(int index);
  void choose_sensor(int pick);
  // "2 of 3 connected", "None paired", for the settings and the ride menu.
  std::string sensors_value(bool short_form) const;
  // Draws the sensor screen again when what it shows changed (once a second, from tick()).
  void follow_sensors();
  void open_route_received(const std::string& path);
  void handle_route_choice(ButtonEvent e, Millis now);
  void stop_navigation();
  bool follow(const std::string& path);
  void handle_wireless(ButtonEvent e, Millis now);
  void choose_wifi(int pick);
  void choose_wifi_network(int pick);
  void choose_update(int pick);
  void open_wifi_network(const std::string& ssid);
  void open_password(const std::string& ssid);
  void close_password(bool join, const std::string& password);
  // Draws the Wi-Fi or Updates page again when what it shows has changed.
  void show_wireless_page(bool force);
  std::vector<ChoiceOption> wifi_options(std::string& subtitle) const;
  std::vector<ChoiceOption> update_options(std::string& subtitle) const;
  std::string wifi_value() const;
  // Wi-Fi is on only from opening the Wi-Fi or Updates page until leaving the settings, or
  // while an update is being written.
  void wireless_upkeep();
  bool on_wireless_page() const;
  bool phone_mode() const;
  void handle_phone(ButtonEvent e, Millis now);
  void choose_phone(int pick, Millis now);
  std::string phone_value() const;
  // Draws the Phone page again if what it shows changed (`force`: always).
  void show_phone_page(bool force);
  void phone_upkeep();
  enum class RwgpsWork { kNone, kSync, kLogin };
  // Starts a sync or sign-in: Wi-Fi joins a saved network first (kSyncJoinMs at most).
  void start_rwgps(RwgpsWork what, Millis now);
  // Runs waiting work once Wi-Fi has joined, and follows the result.
  void rwgps_upkeep(Millis now);
  RouteSyncRow rwgps_row() const;
  // "today 7:02 AM", "yesterday 6:40 PM", "Dec 12".
  std::string when_text(std::int64_t utc_s) const;
  void choose_rwgps(int pick, Millis now);
  void open_rwgps_phone();
  void open_rwgps_keyboard(int step, const std::string& problem = "");
  void close_rwgps_keyboard(bool ok, const std::string& text, Millis now);
  void handle_rwgps(ButtonEvent e, Millis now);

  RideEngine& engine_;
  ThemeMode theme_;
  LocalTime local_;
  Recorder* recorder_;
  Buzzer* buzzer_;
  Prompter prompter_;
  RouteLibrary* routes_;
  SensorManager* sensors_ = nullptr;
  std::uint32_t sensors_seen_ = 0;  // SensorManager::revision() when the screen was drawn
  std::vector<BleAddress> search_shown_;  // the found sensors listed, in order
  int forget_index_ = -1;
  std::vector<RouteEntry> list_entries_;  // the rows of the route list, in order
  int list_index_ = 0;                    // the row whose details are open
  std::unique_ptr<RouteListScreen> route_list_;
  std::unique_ptr<RouteDetailScreen> route_detail_;
  std::optional<LatLon> lead_to_;
  bool lead_to_start_ = true;  // to the start, else to the nearest point
  std::string received_path_;
  std::optional<std::string> pending_received_;
  std::string active_route_name_;
  std::string active_route_path_;  // empty when the route did not come from the list
  RideScreen screen_;
  std::unique_ptr<HomeScreen> home_;
  std::unique_ptr<SettingsScreen> settings_;
  bool home_enabled_ = false;
  WifiManager* wifi_ = nullptr;
  Updater* updater_ = nullptr;
  std::unique_ptr<KeyboardScreen> keyboard_;
  std::string wifi_target_;              // the network on the join/forget page or the keyboard
  std::vector<std::string> wifi_rows_;   // the network on each row of the Wi-Fi page
  std::string shown_subtitle_;           // what the Wi-Fi or Updates page shows now
  std::vector<ChoiceOption> shown_options_;
  // A choice on Updates made while Wi-Fi was still joining, done once it has joined.
  enum class PendingUpdate { kNone, kCheck, kListen };
  PendingUpdate pending_update_ = PendingUpdate::kNone;
  Base base_ = Base::kRide;
  AppMode mode_ = AppMode::kRide;
  Backlight* backlight_ = nullptr;
  int brightness_pct_ = kDefaultBrightnessPct;
  std::function<void(const DeviceSettings&)> on_settings_changed_;
  std::unique_ptr<SettingsScreen> date_time_;
  std::unique_ptr<TimeEditScreen> time_edit_;
  bool time_auto_ = true;
  std::int64_t clock_adjust_s_ = 0;
  std::function<bool()> usb_enter_;
  std::function<void()> usb_leave_;
  bool power_off_requested_ = false;
  bool zones_set_ = false;  // the rider set FTP or max heart rate on the device
  bool asleep_ = false;
  // While asleep: a clear object over everything on the top layer that takes every touch, so a
  // tap only wakes the display (wake_on_touch).
  lv_obj_t* wake_catcher_ = nullptr;
  bool touch_woke_ = false;  // woken by a tap, and no button pressed since
  static void wake_on_touch(lv_event_t* e);
  std::optional<Millis> cue_wake_until_;
  std::optional<Millis> last_input_;  // the last button press (touches are counted by LVGL)
  Millis last_now_ = 0;  // for taps, which come without a time
  std::unique_ptr<ChoiceScreen> choice_;
  std::vector<PageConfig> configs_;
  std::function<void(const std::vector<PageConfig>&)> on_pages_changed_;
  std::unique_ptr<PageEditor> page_editor_;
  std::unique_ptr<ZonesScreen> zones_screen_;
  std::unique_ptr<SensorsScreen> sensors_screen_;
  std::unique_ptr<SummaryScreen> summary_;
  std::string summary_ride_;  // the file name (no folder) of the ride on the summary, if saved
  std::optional<Millis> banner_until_;
  std::optional<RideTimer::State> seen_state_;
  std::optional<Millis> alert_until_;
  static constexpr Millis kReceivedTimeoutMs = 10000;
  // The ride menu and "Turn off?" close by themselves after this long without input.
  static constexpr Millis kIdleCloseMs = 10000;
  // Mid-ride the sensor screens close by themselves after this long without input.
  static constexpr Millis kSensorIdleCloseMs = 30000;
  Millis choice_input_at_ = 0;
  PhonePairing* pairing_ = nullptr;
  const PhoneLink* phone_link_ = nullptr;
  std::function<std::string()> unit_name_;
  std::uint32_t phone_seen_ = 0;               // PhonePairing::revision() when the page was drawn
  std::optional<std::string> phone_connected_;  // the phone connected when the page was drawn
  int phone_forget_ = -1;
  std::optional<Millis> received_since_;
  RwgpsSync* rwgps_ = nullptr;
  std::function<void(std::function<void()>)> run_background_;
  std::optional<RwgpsAccount> rwgps_account_;  // as last read
  RwgpsWork rwgps_waiting_ = RwgpsWork::kNone;  // waiting for Wi-Fi
  Millis rwgps_since_ = 0;
  bool rwgps_auto_ = false;  // the waiting sync started by itself on opening Routes
  RwgpsStatus::Stage rwgps_seen_ = RwgpsStatus::Stage::kIdle;
  std::atomic<bool> rwgps_cancel_{false};
  int rwgps_step_ = 0;  // on the keyboard: 0 relay, 1 email, 2 password
  std::string rwgps_relay_, rwgps_email_, rwgps_password_;
  std::string rwgps_note_;  // why the last sign-in failed, on the Ride with GPS page
};

}  // namespace hog
