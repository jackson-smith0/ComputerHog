#pragma once

#include <string>

namespace hog {

enum class UpdateStage {
  kIdle,
  kChecking,     // asking GitHub for the latest release
  kUpToDate,
  kAvailable,    // a newer release can be installed
  kDownloading,  // from GitHub, into the spare slot
  kListening,    // waiting for tools/ota/push.py on the computer
  kReceiving,    // the computer is sending an image
  kInstalled,    // checked and set to start next time; waiting for the restart
  kFailed,
};

// True while an image is being fetched or written: Wi-Fi must stay on and nothing else may start.
inline bool update_busy(UpdateStage s) {
  return s == UpdateStage::kChecking || s == UpdateStage::kDownloading || s == UpdateStage::kReceiving;
}

struct UpdateStatus {
  UpdateStage stage = UpdateStage::kIdle;
  std::string version;  // the release offered, or the version installed
  int percent = 0;      // while downloading or receiving
  std::string address;  // while listening: "192.168.1.23"
  std::string message;  // why it failed, or a note such as the last update rolling back
};

// Installs new firmware over Wi-Fi: from the latest GitHub release, or pushed from a computer
// on the same network. Each image goes into the slot not running, is checked (signature,
// image checksum, project name) and only then set to start. Work runs in the background;
// status() reports it.
class Updater {
 public:
  virtual ~Updater() = default;
  virtual std::string running_version() const = 0;
  // Needs Wi-Fi. Ends in kUpToDate, kAvailable or kFailed.
  virtual void check() = 0;
  // Installs what check() found. Ends in kInstalled or kFailed.
  virtual void install() = 0;
  // Starts or stops accepting an image from the computer (stopping does nothing mid-transfer).
  virtual void listen(bool on) = 0;
  // Stops a GitHub download (a push can only be stopped from the computer). Ends in kFailed.
  virtual void cancel() = 0;
  // Starts the installed firmware.
  virtual void restart() = 0;
  virtual UpdateStatus status() const = 0;
  bool busy() const { return update_busy(status().stage); }
};

}  // namespace hog
