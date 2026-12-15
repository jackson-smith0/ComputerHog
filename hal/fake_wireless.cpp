#include "hal/fake_wireless.hpp"

namespace hog {

void FakeWifiRadio::set_power(bool on) {
  powered = on;
  scan_running_ = false;
  scan_ready_ = false;
  link_ = WifiLink{on ? WifiLinkState::kIdle : WifiLinkState::kOff, "", "", WifiFailure::kNone};
}

void FakeWifiRadio::start_scan() {
  if (!powered) return;
  ++scans;
  scan_running_ = true;
}

std::optional<std::vector<WifiAp>> FakeWifiRadio::take_scan() {
  if (!scan_ready_) return std::nullopt;
  scan_ready_ = false;
  return in_range;
}

void FakeWifiRadio::connect(const std::string& ssid, const std::string& password) {
  if (!powered) return;
  link_ = WifiLink{WifiLinkState::kConnecting, ssid, "", WifiFailure::kNone};
  password_ = password;
}

void FakeWifiRadio::disconnect() {
  if (powered) link_ = WifiLink{WifiLinkState::kIdle, "", "", WifiFailure::kNone};
}

void FakeWifiRadio::step() {
  if (scan_running_) {
    scan_running_ = false;
    scan_ready_ = true;
  }
  if (link_.state != WifiLinkState::kConnecting) return;
  bool found = false;
  bool secured = true;
  for (const WifiAp& ap : in_range) {
    if (ap.ssid == link_.ssid) {
      found = true;
      secured = ap.secured;
    }
  }
  if (!found) {
    link_.state = WifiLinkState::kFailed;
    link_.failure = WifiFailure::kNotFound;
    return;
  }
  const auto pw = passwords.find(link_.ssid);
  if (secured && (pw == passwords.end() || pw->second != password_)) {
    link_.state = WifiLinkState::kFailed;
    link_.failure = WifiFailure::kWrongPassword;
    return;
  }
  link_.state = WifiLinkState::kConnected;
  link_.ip = ip;
}

void FakeUpdater::check() { status_ = UpdateStatus{UpdateStage::kChecking, "", 0, "", ""}; }

void FakeUpdater::install() {
  if (status_.stage != UpdateStage::kAvailable) return;
  status_.stage = UpdateStage::kDownloading;
  status_.percent = 0;
}

void FakeUpdater::listen(bool on) {
  if (on) {
    status_ = UpdateStatus{UpdateStage::kListening, "", 0, "192.168.1.42", ""};
  } else if (status_.stage == UpdateStage::kListening) {
    status_ = UpdateStatus{};
  }
}

void FakeUpdater::cancel() {
  if (status_.stage == UpdateStage::kDownloading) {
    status_ = UpdateStatus{UpdateStage::kFailed, "", 0, "", "Download stopped for the ride"};
  }
}

void FakeUpdater::step() {
  switch (status_.stage) {
    case UpdateStage::kChecking:
      status_.version = latest;
      status_.stage = latest != running ? UpdateStage::kAvailable : UpdateStage::kUpToDate;
      break;
    case UpdateStage::kDownloading:
      if (fail_download) {
        status_.stage = UpdateStage::kFailed;
        status_.message = "Download stopped";
        break;
      }
      status_.percent += 50;
      if (status_.percent >= 100) status_.stage = UpdateStage::kInstalled;
      break;
    default:
      break;
  }
}

}  // namespace hog
