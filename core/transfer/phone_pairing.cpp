#include "core/transfer/phone_pairing.hpp"

#include <cJSON.h>

#include <algorithm>
#include <memory>

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

constexpr char kHex[] = "0123456789abcdef";

std::string to_hex(const std::array<std::uint8_t, 16>& key) {
  std::string s;
  for (std::uint8_t b : key) {
    s.push_back(kHex[b >> 4]);
    s.push_back(kHex[b & 15]);
  }
  return s;
}

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool from_hex(std::string_view s, std::array<std::uint8_t, 16>& key) {
  if (s.size() != 32) return false;
  for (std::size_t i = 0; i < 16; ++i) {
    const int hi = hex_digit(s[2 * i]);
    const int lo = hex_digit(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    key[i] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  return true;
}

// Printable text only, cut at a UTF-8 character boundary to fit, "Phone" if nothing is left.
std::string clean_name(std::string_view in) {
  std::string s;
  for (char c : in) {
    const auto u = static_cast<unsigned char>(c);
    if (u >= 0x20 && u != 0x7F) s.push_back(c);
  }
  const auto first = s.find_first_not_of(' ');
  if (first == std::string::npos) return "Phone";
  s.erase(0, first);
  if (s.size() > PhonePairing::kMaxNameBytes) {
    std::size_t n = PhonePairing::kMaxNameBytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    s.resize(n);
  }
  s.erase(s.find_last_not_of(' ') + 1);
  return s;
}

bool same_key(std::span<const std::uint8_t> a, const std::array<std::uint8_t, 16>& b) {
  if (a.size() != b.size()) return false;
  std::uint8_t diff = 0;  // every byte compared, whatever the first difference
  for (std::size_t i = 0; i < b.size(); ++i) diff = static_cast<std::uint8_t>(diff | (a[i] ^ b[i]));
  return diff == 0;
}

}  // namespace

PhonesLoad parse_phones_json(std::string_view json) {
  PhonesLoad load;
  if (json.find_first_not_of(" \t\r\n") == std::string_view::npos) return load;
  Json root{cJSON_ParseWithLength(json.data(), json.size())};
  if (!root || !cJSON_IsObject(root.get())) {
    load.errors.push_back("not valid JSON: no phones loaded");
    return load;
  }
  const cJSON* version = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
  if (!cJSON_IsNumber(version) || version->valuedouble != 1) {
    load.errors.push_back("version: expected 1: no phones loaded");
    return load;
  }
  const cJSON* list = cJSON_GetObjectItemCaseSensitive(root.get(), "phones");
  if (!cJSON_IsArray(list)) {
    load.errors.push_back("phones: expected a list");
    return load;
  }
  int i = 0;
  const cJSON* item = nullptr;
  cJSON_ArrayForEach(item, list) {
    const std::string where = "phones[" + std::to_string(i++) + "]: ";
    const cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
    const cJSON* key = cJSON_GetObjectItemCaseSensitive(item, "key");
    PairedPhone p;
    if (!cJSON_IsString(key) || !from_hex(key->valuestring, p.key)) {
      load.errors.push_back(where + "key: expected 32 hex digits, skipped");
      continue;
    }
    if (load.phones.size() >= PhonePairing::kMaxPhones) {
      load.errors.push_back(where + "more than 4 phones, skipped");
      continue;
    }
    p.name = clean_name(cJSON_IsString(name) ? name->valuestring : "");
    load.phones.push_back(std::move(p));
  }
  return load;
}

std::string write_phones_json(const std::vector<PairedPhone>& phones) {
  Json root{cJSON_CreateObject()};
  cJSON_AddNumberToObject(root.get(), "version", 1);
  cJSON* list = cJSON_AddArrayToObject(root.get(), "phones");
  for (const PairedPhone& p : phones) {
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", p.name.c_str());
    cJSON_AddStringToObject(o, "key", to_hex(p.key).c_str());
    cJSON_AddItemToArray(list, o);
  }
  char* text = cJSON_Print(root.get());
  std::string out = text ? text : "";
  cJSON_free(text);
  return out + "\n";
}

PhonePairing::PhonePairing(Storage* storage, std::function<std::uint32_t()> random)
    : storage_(storage), random_(std::move(random)) {}

std::vector<std::string> PhonePairing::load() {
  phones_.clear();
  ++revision_;
  if (storage_ == nullptr) return {};
  const auto bytes = storage_->read(kFile);
  if (!bytes) return {};
  PhonesLoad l = parse_phones_json(
      std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
  phones_ = std::move(l.phones);
  return std::move(l.errors);
}

void PhonePairing::save() {
  ++revision_;
  if (storage_ == nullptr) return;
  const std::string text = write_phones_json(phones_);
  storage_->write_atomic(kFile, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

void PhonePairing::forget(std::size_t i) {
  if (i >= phones_.size()) return;
  phones_.erase(phones_.begin() + static_cast<std::ptrdiff_t>(i));
  save();
}

void PhonePairing::new_code() {
  // 2^32 is not a multiple of a million; the bias this leaves (under 0.03%) does not matter.
  code_ = random_() % 1000000u;
  tries_ = kTries;
  ++codes_;
  ++revision_;
}

void PhonePairing::open(Millis now) {
  open_ = true;
  until_ = now + kCodeMs;
  codes_ = 0;
  new_code();
}

void PhonePairing::close() {
  if (!open_) return;
  open_ = false;
  ++revision_;
}

bool PhonePairing::tick(Millis now) {
  if (!open_ || now < until_) return false;
  close();
  return true;
}

std::optional<std::size_t> PhonePairing::find(std::span<const std::uint8_t> key) const {
  for (std::size_t i = 0; i < phones_.size(); ++i) {
    if (same_key(key, phones_[i].key)) return i;
  }
  return std::nullopt;
}

PhonePairing::Pair PhonePairing::pair(std::uint32_t code, std::span<const std::uint8_t> key,
                                      std::string_view name) {
  Pair r;
  if (!open_ || key.size() != 16) return r;
  if (code != code_) {
    if (--tries_ <= 0 && codes_ >= kCodes) {
      close();
      r.result = PairResult::kClosed;
    } else if (tries_ <= 0) {
      new_code();
      r.result = PairResult::kNewCode;
    } else {
      r.result = PairResult::kWrongCode;
      r.tries_left = tries_;
    }
    return r;
  }
  PairedPhone p;
  std::copy(key.begin(), key.end(), p.key.begin());
  p.name = clean_name(name);
  if (const auto old = find(key)) phones_.erase(phones_.begin() + static_cast<std::ptrdiff_t>(*old));
  if (phones_.size() >= kMaxPhones) phones_.erase(phones_.begin());
  phones_.push_back(std::move(p));
  open_ = false;
  save();
  r.result = PairResult::kPaired;
  r.index = phones_.size() - 1;
  return r;
}

}  // namespace hog
