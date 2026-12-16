#include "core/settings/settings_file.hpp"

#include "core/util/local_time.hpp"

#include <cJSON.h>

#include <cmath>
#include <cstdio>
#include <memory>
#include <span>

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

constexpr float kResumeFactor = 1.5f;  // resume above 1.5x the pause speed

std::string num(double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%g", v);
  return buf;
}

std::string list(std::span<const int> v) {
  std::string out;
  for (std::size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + std::to_string(v[i]);
  return out;
}

class Reader {
 public:
  Reader(const cJSON* root, std::vector<std::string>& errors) : root_(root), errors_(errors) {}

  // A number within [lo, hi]; returns false (and reports) when present but bad.
  bool number(const char* key, double lo, double hi, double def, double& out) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root_, key);
    if (!item) return false;
    if (!cJSON_IsNumber(item)) {
      errors_.push_back(std::string(key) + ": expected a number, using " + num(def));
      return false;
    }
    const double v = item->valuedouble;
    if (!(v >= lo && v <= hi)) {
      errors_.push_back(std::string(key) + ": " + num(v) + " is outside " + num(lo) + " to " +
                        num(hi) + ", using " + num(def));
      return false;
    }
    out = v;
    return true;
  }

  // As number(), and also a whole number (stored as an int: 180.9 must not become 180).
  bool whole(const char* key, double lo, double hi, double def, double& out) {
    double v = 0;
    if (!number(key, lo, hi, def, v)) return false;
    if (v != std::floor(v)) {
      errors_.push_back(std::string(key) + ": " + num(v) + " is not a whole number, using " + num(def));
      return false;
    }
    out = v;
    return true;
  }

  bool choice(const char* key, const char* a, const char* b, bool def_is_b, bool& is_b) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root_, key);
    if (!item) return false;
    const char* s = cJSON_IsString(item) ? item->valuestring : nullptr;
    if (s && std::string_view(s) == a) {
      is_b = false;
      return true;
    }
    if (s && std::string_view(s) == b) {
      is_b = true;
      return true;
    }
    errors_.push_back(std::string(key) + ": expected \"" + a + "\" or \"" + b + "\", using " +
                      (def_is_b ? b : a));
    return false;
  }

  bool boolean(const char* key, bool def, bool& out) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root_, key);
    if (!item) return false;
    if (!cJSON_IsBool(item)) {
      errors_.push_back(std::string(key) + ": expected true or false, using " + (def ? "true" : "false"));
      return false;
    }
    out = cJSON_IsTrue(item);
    return true;
  }

  // Strictly rising integers within [lo, hi], exactly out.size() of them.
  bool rising(const char* key, int lo, int hi, std::span<int> out) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root_, key);
    if (!item) return false;
    std::vector<int> vals;
    bool ok = cJSON_IsArray(item) && cJSON_GetArraySize(item) == static_cast<int>(out.size());
    const cJSON* e = nullptr;
    if (ok) {
      cJSON_ArrayForEach(e, item) {
        if (!cJSON_IsNumber(e) || e->valuedouble != std::floor(e->valuedouble) ||
            e->valuedouble < lo || e->valuedouble > hi ||
            (!vals.empty() && e->valuedouble <= vals.back())) {
          ok = false;
          break;
        }
        vals.push_back(static_cast<int>(e->valuedouble));
      }
    }
    if (!ok) {
      errors_.push_back(std::string(key) + ": expected " + std::to_string(out.size()) +
                        " rising numbers from " + std::to_string(lo) + " to " + std::to_string(hi) +
                        ", using " + list(out));
      return false;
    }
    std::copy(vals.begin(), vals.end(), out.begin());
    return true;
  }

 private:
  const cJSON* root_;
  std::vector<std::string>& errors_;
};

constexpr const char* kKeys[] = {"version", "units", "theme", "utc_offset_min", "ftp_w", "max_hr",
                                 "hr_zones_pct", "power_zones_pct", "wheel_mm", "auto_pause",
                                 "auto_pause_kmh", "brightness_pct", "time_zone", "clock_24h",
                                 "time_auto", "clock_adjust_s"};

}  // namespace

SettingsLoad parse_settings_json(std::string_view json) {
  SettingsLoad load;
  if (json.find_first_not_of(" \t\r\n") == std::string_view::npos) return load;
  Json root{cJSON_ParseWithLength(json.data(), json.size())};
  if (!root || !cJSON_IsObject(root.get())) {
    load.errors.push_back("not a settings file (invalid JSON): using defaults");
    return load;
  }
  const cJSON* version = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
  if (!cJSON_IsNumber(version) || version->valuedouble != 1) {
    load.errors.push_back("unsupported version (expected 1): using defaults");
    return load;
  }

  Settings& s = load.settings;
  UserProfile& p = s.profile;
  Reader r(root.get(), load.errors);
  bool b = false;
  double v = 0;
  if (r.choice("units", "metric", "imperial", false, b)) p.units = b ? Units::kImperial : Units::kMetric;
  if (r.choice("theme", "light", "dark", false, b)) s.dark_theme = b;
  if (r.whole("utc_offset_min", -720, 840, 0, v)) s.utc_offset_min = static_cast<int>(v);
  if (r.whole("brightness_pct", 10, 100, kDefaultBrightnessPct, v)) {
    s.brightness_pct = static_cast<int>(v);
  }
  if (const cJSON* tz = cJSON_GetObjectItemCaseSensitive(root.get(), "time_zone")) {
    if (cJSON_IsString(tz) && find_time_zone(tz->valuestring) != nullptr) {
      s.time_zone = tz->valuestring;
    } else {
      load.errors.push_back("time_zone: not a zone this device knows, using utc_offset_min");
    }
  }
  if (r.boolean("clock_24h", true, b)) s.clock_24h = b;
  if (r.boolean("time_auto", true, b)) s.time_auto = b;
  if (r.whole("clock_adjust_s", static_cast<double>(-kMaxClockAdjustS),
              static_cast<double>(kMaxClockAdjustS), 0, v)) {
    s.clock_adjust_s = static_cast<std::int64_t>(v);
  }
  if (r.number("ftp_w", 50, 600, p.ftp_w, v)) p.ftp_w = static_cast<float>(v);
  if (r.whole("max_hr", 100, 230, p.max_hr, v)) p.max_hr = static_cast<int>(v);
  r.rising("hr_zones_pct", 30, 100, p.hr_zone_upper_pct);
  r.rising("power_zones_pct", 30, 250, p.power_zone_upper_pct);
  if (r.number("wheel_mm", 1000, 2500, p.wheel_circumference_m * 1000.0, v)) {
    p.wheel_circumference_m = static_cast<float>(v / 1000.0);
  }
  if (r.boolean("auto_pause", p.auto_pause.enabled, b)) p.auto_pause.enabled = b;
  const double kmh = std::round(p.auto_pause.pause_below_mps * 3.6 * 10) / 10;
  if (r.number("auto_pause_kmh", 1, 15, kmh, v)) {
    p.auto_pause.pause_below_mps = static_cast<float>(v / 3.6);
    p.auto_pause.resume_above_mps = p.auto_pause.pause_below_mps * kResumeFactor;
  }

  const cJSON* item = nullptr;
  cJSON_ArrayForEach(item, root.get()) {
    bool known = false;
    for (const char* k : kKeys) known = known || std::string_view(k) == item->string;
    if (!known) {
      load.errors.push_back(std::string("unknown setting \"") + item->string + "\" ignored");
      load.unknown_keys.emplace_back(item->string);
    }
  }
  return load;
}

std::string write_settings_json(const Settings& s) {
  const UserProfile& p = s.profile;
  Json root{cJSON_CreateObject()};
  cJSON_AddNumberToObject(root.get(), "version", 1);
  cJSON_AddStringToObject(root.get(), "units", p.units == Units::kImperial ? "imperial" : "metric");
  cJSON_AddStringToObject(root.get(), "theme", s.dark_theme ? "dark" : "light");
  cJSON_AddNumberToObject(root.get(), "brightness_pct", s.brightness_pct);
  cJSON_AddNumberToObject(root.get(), "utc_offset_min", s.utc_offset_min);
  if (!s.time_zone.empty()) cJSON_AddStringToObject(root.get(), "time_zone", s.time_zone.c_str());
  cJSON_AddBoolToObject(root.get(), "clock_24h", s.clock_24h);
  cJSON_AddBoolToObject(root.get(), "time_auto", s.time_auto);
  cJSON_AddNumberToObject(root.get(), "clock_adjust_s", static_cast<double>(s.clock_adjust_s));
  cJSON_AddNumberToObject(root.get(), "ftp_w", std::round(p.ftp_w));
  cJSON_AddNumberToObject(root.get(), "max_hr", p.max_hr);
  cJSON_AddItemToObject(root.get(), "hr_zones_pct",
                        cJSON_CreateIntArray(p.hr_zone_upper_pct.data(), 4));
  cJSON_AddItemToObject(root.get(), "power_zones_pct",
                        cJSON_CreateIntArray(p.power_zone_upper_pct.data(), 6));
  cJSON_AddNumberToObject(root.get(), "wheel_mm", std::round(p.wheel_circumference_m * 1000.0));
  cJSON_AddBoolToObject(root.get(), "auto_pause", p.auto_pause.enabled);
  cJSON_AddNumberToObject(root.get(), "auto_pause_kmh",
                          std::round(p.auto_pause.pause_below_mps * 3.6 * 10) / 10);
  char* text = cJSON_Print(root.get());
  std::string out = text ? text : "";
  cJSON_free(text);
  return out + "\n";
}

namespace {

// Sets `key` to `value`, replacing any key spelled exactly so. Case-sensitive like the replace:
// cJSON_HasObjectItem ignores case, so a "Theme" key made the replace fail and leaked `value`.
void put(cJSON* root, const char* key, cJSON* value) {
  if (cJSON_GetObjectItemCaseSensitive(root, key) != nullptr) {
    cJSON_ReplaceItemInObjectCaseSensitive(root, key, value);
  } else {
    cJSON_AddItemToObject(root, key, value);
  }
}

}  // namespace

DeviceSettings device_settings_of(const Settings& s) {
  return {s.dark_theme, s.brightness_pct, s.time_zone, s.clock_24h, s.time_auto, s.clock_adjust_s, {}, {}};
}

std::optional<std::string> set_device_settings_in_json(std::string_view original,
                                                       const DeviceSettings& d) {
  if (original.find_first_not_of(" \t\r\n") == std::string_view::npos) {
    Settings s;
    s.dark_theme = d.dark_theme;
    s.brightness_pct = d.brightness_pct;
    s.time_zone = d.time_zone;
    s.clock_24h = d.clock_24h;
    s.time_auto = d.time_auto;
    s.clock_adjust_s = d.clock_adjust_s;
    if (d.ftp_w) s.profile.ftp_w = *d.ftp_w;
    if (d.max_hr) s.profile.max_hr = *d.max_hr;
    return write_settings_json(s);
  }
  Json root{cJSON_ParseWithLength(original.data(), original.size())};
  if (!root || !cJSON_IsObject(root.get())) return std::nullopt;
  const cJSON* version = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
  if (!cJSON_IsNumber(version) || version->valuedouble != 1) return std::nullopt;
  put(root.get(), "theme", cJSON_CreateString(d.dark_theme ? "dark" : "light"));
  put(root.get(), "brightness_pct", cJSON_CreateNumber(d.brightness_pct));
  if (d.time_zone.empty()) {
    cJSON_DeleteItemFromObjectCaseSensitive(root.get(), "time_zone");
  } else {
    put(root.get(), "time_zone", cJSON_CreateString(d.time_zone.c_str()));
  }
  put(root.get(), "clock_24h", cJSON_CreateBool(d.clock_24h));
  put(root.get(), "time_auto", cJSON_CreateBool(d.time_auto));
  put(root.get(), "clock_adjust_s", cJSON_CreateNumber(static_cast<double>(d.clock_adjust_s)));
  if (d.ftp_w) put(root.get(), "ftp_w", cJSON_CreateNumber(std::round(*d.ftp_w)));
  if (d.max_hr) put(root.get(), "max_hr", cJSON_CreateNumber(*d.max_hr));
  char* text = cJSON_Print(root.get());
  if (!text) return std::nullopt;
  std::string out = text;
  cJSON_free(text);
  return out + "\n";
}

}  // namespace hog
