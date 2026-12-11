#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nav/prompter.hpp"
#include "core/record/recorder.hpp"
#include "core/ride/ride_engine.hpp"
#include "hal/buzzer.hpp"
#include "hal/input.hpp"
#include "ui/choice_screen.hpp"
#include "ui/layout.hpp"
#include "ui/ride_screen.hpp"
#include "ui/summary_screen.hpp"
#include "ui/theme.hpp"

namespace hog {

enum class AppMode { kRide, kEndPrompt, kDiscardConfirm, kSummary };

// Glue between buttons, the ride engine, the recorder and the screens.
class App {
 public:
  // `recorder` and `buzzer` may be null (no recording or sound, for tests and screenshots).
  App(RideEngine& engine, ThemeMode initial, int utc_offset_min = 0,
      std::vector<PageLayout> pages = default_pages(), Recorder* recorder = nullptr,
      Buzzer* buzzer = nullptr);
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  void handle(ButtonEvent e, Millis now);
  // Call once per second after RideEngine::tick: records, expires the lap banner, redraws.
  void tick(Millis now);
  void refresh();

  RideScreen& ride_screen() { return screen_; }
  ThemeMode theme() const { return theme_; }
  AppMode mode() const { return mode_; }
  std::string summary_title() const { return summary_ ? summary_->title() : std::string(); }

 private:
  void handle_ride(ButtonEvent e, Millis now);
  void handle_choice(ButtonEvent e, Millis now);
  void open_end_prompt();
  void open_discard_confirm();
  void save(Millis now);
  void discard(Millis now);
  void back_to_ride();

  RideEngine& engine_;
  ThemeMode theme_;
  int utc_offset_min_;
  Recorder* recorder_;
  Buzzer* buzzer_;
  Prompter prompter_;
  RideScreen screen_;
  AppMode mode_ = AppMode::kRide;
  std::unique_ptr<ChoiceScreen> choice_;
  std::unique_ptr<SummaryScreen> summary_;
  std::optional<Millis> banner_until_;
};

}  // namespace hog
