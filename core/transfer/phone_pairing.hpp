#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/util/time.hpp"
#include "hal/storage.hpp"

namespace hog {

// A phone or computer allowed to use the phone link. Its key is 16 random bytes the phone page
// made when it paired and sends in HELLO each time it connects.
struct PairedPhone {
  std::string name;  // what the page called itself, for example "iPhone"
  std::array<std::uint8_t, 16> key{};
};

struct PhonesLoad {
  std::vector<PairedPhone> phones;
  std::vector<std::string> errors;
};
// Reads phones.json. Empty text (no file yet) gives no phones and no errors.
PhonesLoad parse_phones_json(std::string_view json);
std::string write_phones_json(const std::vector<PairedPhone>& phones);

// Which phones may use the phone link, and pairing a new one with a 6 digit code shown on the
// unit (docs/phone-transfer-protocol.md, Pairing). The phones live in phones.json.
class PhonePairing {
 public:
  static constexpr const char* kFile = "phones.json";
  static constexpr std::size_t kMaxPhones = 4;
  static constexpr Millis kCodeMs = 120000;
  static constexpr int kTries = 3;
  // Codes shown per pairing: after kTries wrong tries on the last one, pairing closes.
  static constexpr int kCodes = 3;
  static constexpr std::size_t kMaxNameBytes = 24;

  // `random` gives 32 random bits (the radio's own generator on the unit). `storage` may be
  // null: phones are then kept until restart only.
  PhonePairing(Storage* storage, std::function<std::uint32_t()> random);

  // Reads phones.json; problems are returned (one line each) and those entries skipped.
  std::vector<std::string> load();

  const std::vector<PairedPhone>& phones() const { return phones_; }
  // Removes phones()[i] and saves.
  void forget(std::size_t i);

  // Opens pairing with a new code for kCodeMs from `now`.
  void open(Millis now);
  void close();
  bool is_open() const { return open_; }
  // The code while pairing is open, 0 to 999999.
  std::uint32_t code() const { return code_; }
  Millis open_until() const { return until_; }
  // Closes pairing once its time is up. True if it closed.
  bool tick(Millis now);

  // HELLO: the paired phone with this key, if any.
  std::optional<std::size_t> find(std::span<const std::uint8_t> key) const;

  enum class PairResult { kPaired, kNotOpen, kWrongCode, kNewCode, kClosed };
  struct Pair {
    PairResult result = PairResult::kNotOpen;
    int tries_left = 0;     // kWrongCode
    std::size_t index = 0;  // kPaired: the phone in phones()
  };
  // PAIR: checks the code and, if right, remembers the phone (replacing one with the same key,
  // or the oldest when kMaxPhones are paired) and closes pairing. The kTries-th wrong code
  // shows a new one (kNewCode), valid until the same deadline as the first; after kCodes codes
  // pairing closes (kClosed), so at most kCodes * kTries guesses are ever checked.
  // Expiry is left to tick(), which the owner calls with its clock.
  Pair pair(std::uint32_t code, std::span<const std::uint8_t> key, std::string_view name);

  // Bumped whenever phones() or the pairing state changes, for screens to redraw.
  std::uint32_t revision() const { return revision_; }

 private:
  void new_code();
  void save();

  Storage* storage_;
  std::function<std::uint32_t()> random_;
  std::vector<PairedPhone> phones_;
  bool open_ = false;
  std::uint32_t code_ = 0;
  Millis until_ = 0;
  int tries_ = 0;
  int codes_ = 0;  // shown since open()
  std::uint32_t revision_ = 0;
};

}  // namespace hog
