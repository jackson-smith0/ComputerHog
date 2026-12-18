// Settings > Phone: pairing the phone page with a code shown on the unit, and the paired phones.
#include <cstdio>

#include "ui/app.hpp"

namespace hog {
namespace {

constexpr const char* kPhoneHint = "Tap, or Lap moves    hold Lap closes";
constexpr const char* kChooseHint = "Tap, or Lap moves    Start chooses";

// "482 913"
std::string spaced_code(std::uint32_t code) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%03u %03u", static_cast<unsigned>(code / 1000 % 1000),
                static_cast<unsigned>(code % 1000));
  return buf;
}

}  // namespace

void App::set_phone(PhonePairing* pairing, const PhoneLink* link, std::function<std::string()> unit_name) {
  pairing_ = pairing;
  phone_link_ = link;
  unit_name_ = std::move(unit_name);
}

bool App::phone_mode() const {
  return mode_ == AppMode::kPhone || mode_ == AppMode::kPhonePair || mode_ == AppMode::kPhonePaired ||
         mode_ == AppMode::kPhoneForget;
}

std::string App::phone_value() const {
  if (pairing_ == nullptr) return "Not available";
  if (phone_link_ != nullptr) {
    if (auto p = phone_link_->phone()) return *p;
  }
  const std::size_t n = pairing_->phones().size();
  if (n == 0) return "Not paired";
  if (n == 1) return pairing_->phones().front().name;
  return std::to_string(n) + " paired";
}

void App::open_phone() {
  if (pairing_ == nullptr) return;
  if (settings_) base_ = Base::kSettings;
  mode_ = AppMode::kPhone;
  show_phone_page(true);
}

void App::show_phone_page(bool force) {
  const std::optional<std::string> connected = phone_link_ != nullptr ? phone_link_->phone() : std::nullopt;
  if (!force && mode_ == AppMode::kPhone && phone_seen_ == pairing_->revision() && phone_connected_ == connected) {
    return;
  }
  phone_seen_ = pairing_->revision();
  phone_connected_ = connected;
  std::vector<ChoiceOption> options{{"Pair a phone or computer", "Shows a code to type on the phone page"}};
  for (const PairedPhone& p : pairing_->phones()) {
    options.push_back({p.name, connected && *connected == p.name ? "Connected" : "Paired"});
  }
  options.push_back({"Close", ""});
  int selected = 0;
  if (choice_ && mode_ == AppMode::kPhone && !force) {
    selected = std::min(choice_->selected(), static_cast<int>(options.size()) - 1);
  }
  load_choice(std::make_unique<ChoiceScreen>("Phone", "Routes, rides and settings", std::move(options),
                                             -1, theme_, kPhoneHint, selected),
              AppMode::kPhone);
}

void App::open_phone_pairing(Millis now) {
  if (pairing_ == nullptr) return;
  if (settings_) base_ = Base::kSettings;
  if (!pairing_->is_open()) pairing_->open(now);
  phone_seen_ = pairing_->revision();
  auto next = std::make_unique<ChoiceScreen>("Pair a phone", "Code works for 2 minutes",
                                             std::vector<ChoiceOption>{{"Cancel", ""}}, -1, theme_,
                                             "Start or Lap cancels");
  const std::string name = unit_name_ ? unit_name_() : std::string();
  next->set_body(spaced_code(pairing_->code()),
                 "On the phone page tap Connect, pick " + (name.empty() ? std::string("ComputerHog") : name) +
                     ", then type this code.");
  load_choice(std::move(next), AppMode::kPhonePair);
}

void App::phone_paired(const std::string& name) {
  if (mode_ != AppMode::kPhonePair) return;
  auto next = std::make_unique<ChoiceScreen>("Paired", "", std::vector<ChoiceOption>{{"OK", ""}}, -1, theme_,
                                             "Start closes");
  next->set_body("", name + " can now send routes and get rides, even mid ride.");
  load_choice(std::move(next), AppMode::kPhonePaired);
  refresh();
}

void App::handle_phone(ButtonEvent e, Millis now) {
  if (e.key == Key::kLap && e.press == Press::kLong) {
    // Back one step: from the code, "Paired" or "Forget?" to the Phone page, from there out.
    if (mode_ == AppMode::kPhone) {
      close_choice();
    } else {
      if (pairing_ != nullptr) pairing_->close();
      open_phone();
    }
    return;
  }
  if (e.press != Press::kShort) return;
  // The code page has only Cancel: either button cancels.
  if (mode_ == AppMode::kPhonePair || (e.key == Key::kStart)) {
    choose_phone(mode_ == AppMode::kPhonePair ? 0 : choice_->selected(), now);
    return;
  }
  choice_->next();
}

void App::choose_phone(int pick, Millis now) {
  switch (mode_) {
    case AppMode::kPhone: {
      const int phones = static_cast<int>(pairing_->phones().size());
      if (pick == 0) {
        open_phone_pairing(now);
      } else if (pick >= 1 && pick <= phones) {
        phone_forget_ = pick - 1;
        const std::string& name = pairing_->phones()[static_cast<std::size_t>(phone_forget_)].name;
        auto next = std::make_unique<ChoiceScreen>(
            "Forget " + name + "?", "", std::vector<ChoiceOption>{{"Keep", ""}, {"Forget", "Remove this phone"}}, 1,
            theme_, kChooseHint);
        next->set_body("", "It will need a new code to connect again.");
        load_choice(std::move(next), AppMode::kPhoneForget);
      } else {
        close_choice();
      }
      break;
    }
    case AppMode::kPhonePair:
      pairing_->close();
      open_phone();
      break;
    case AppMode::kPhonePaired:
      open_phone();
      break;
    case AppMode::kPhoneForget:
      if (pick == 1 && phone_forget_ >= 0) pairing_->forget(static_cast<std::size_t>(phone_forget_));
      phone_forget_ = -1;
      open_phone();
      break;
    default:
      break;
  }
}

void App::phone_upkeep() {
  if (pairing_ == nullptr) return;
  // Pairing is open only while its code is on screen.
  if (pairing_->is_open() && mode_ != AppMode::kPhonePair) pairing_->close();
  if (mode_ == AppMode::kPhonePair && phone_seen_ != pairing_->revision()) {
    // The code ran out (back to the Phone page) or three wrong tries made a new one.
    if (pairing_->is_open()) {
      open_phone_pairing(last_now_);
    } else {
      open_phone();
    }
  }
  if (mode_ == AppMode::kPhone) show_phone_page(false);
}

}  // namespace hog
