#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "hal/updater.hpp"
#include "hal/wifi_radio.hpp"

namespace hog {

// A Wi-Fi radio for the simulator and tests. Scans finish and joins succeed (or fail) on the
// next step(); `passwords` holds the right password for each secured network.
class FakeWifiRadio : public WifiRadio {
 public:
  std::vector<WifiAp> in_range{{"Hog Barn", -48, true}, {"Cafe Velo", -67, false}, {"Neighbours 5G", -80, true}};
  std::map<std::string, std::string> passwords{{"Hog Barn", "oinkoink"}, {"Neighbours 5G", "secret99"}};
  std::string ip = "192.168.1.42";
  bool powered = false;
  int scans = 0;

  void set_power(bool on) override;
  void start_scan() override;
  std::optional<std::vector<WifiAp>> take_scan() override;
  void connect(const std::string& ssid, const std::string& password) override;
  void disconnect() override;
  WifiLink link() const override { return link_; }
  // Finishes the scan and the join started.
  void step();

 private:
  bool scan_running_ = false;
  bool scan_ready_ = false;
  std::string password_;
  WifiLink link_;
};

// An updater for the simulator and tests: each step() moves one stage on.
class FakeUpdater : public Updater {
 public:
  std::string running = "v0.4.0";
  std::string latest = "v0.5.0";
  bool fail_download = false;
  bool restarted = false;

  std::string running_version() const override { return running; }
  void check() override;
  void install() override;
  void listen(bool on) override;
  void restart() override { restarted = true; }
  void cancel() override;
  UpdateStatus status() const override { return status_; }
  // Moves a check or download on: a check answers, a download goes 50 % at a time.
  void step();
  // Sets what status() reports, for screenshots.
  void set_status(UpdateStatus s) { status_ = std::move(s); }

 private:
  UpdateStatus status_;
};

}  // namespace hog
