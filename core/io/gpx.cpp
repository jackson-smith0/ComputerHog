#include "core/io/gpx.hpp"

#include "core/io/xml_util.hpp"

#include <tinyxml2.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace hog {
namespace {

// Days since 1970-01-01 for a proleptic Gregorian date (H. Hinnant's days_from_civil).
std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

bool read_digits(std::string_view s, std::size_t pos, std::size_t n, int& out) {
  if (pos + n > s.size()) return false;
  int v = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const char c = s[pos + i];
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
  }
  out = v;
  return true;
}

std::string_view local_name(const tinyxml2::XMLElement* e) { return xml_local_name(e); }
std::optional<double> text_number(const tinyxml2::XMLElement* e) { return xml_number(e); }

// A whole sensor value (heart rate, cadence, power) from element text. Out-of-range, nan or
// infinite text gives nothing: casting such a double to int is undefined behaviour.
std::optional<int> text_int(const tinyxml2::XMLElement* e, double max) {
  const auto v = xml_number(e);
  if (!v || !std::isfinite(*v) || *v < 0 || *v > max) return std::nullopt;
  return static_cast<int>(*v);
}

void read_extensions(const tinyxml2::XMLElement* e, TrackPoint& p) {
  for (auto* c = e->FirstChildElement(); c != nullptr; c = c->NextSiblingElement()) {
    const auto name = local_name(c);
    if (name == "hr") {
      if (auto v = text_int(c, 255)) p.hr = *v;
    } else if (name == "cad") {
      if (auto v = text_int(c, 255)) p.cad = *v;
    } else if (name == "atemp") {
      if (auto v = text_number(c); v && std::abs(*v) < 1000) p.temp_c = static_cast<float>(*v);
    } else if (name == "power") {
      if (auto v = text_int(c, 4000)) p.power = *v;
    } else {
      read_extensions(c, p);
    }
  }
}

}  // namespace

std::optional<double> parse_iso8601_utc(std::string_view s) {
  int y, mo, d, h, mi, sec;
  if (!read_digits(s, 0, 4, y) || s.size() < 20 || s[4] != '-' || !read_digits(s, 5, 2, mo) ||
      s[7] != '-' || !read_digits(s, 8, 2, d) || s[10] != 'T' || !read_digits(s, 11, 2, h) ||
      s[13] != ':' || !read_digits(s, 14, 2, mi) || s[16] != ':' || !read_digits(s, 17, 2, sec)) {
    return std::nullopt;
  }
  if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60) return std::nullopt;
  std::size_t pos = 19;
  double frac = 0;
  if (s[pos] == '.') {
    ++pos;
    double scale = 0.1;
    const std::size_t start = pos;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
      frac += (s[pos] - '0') * scale;
      scale /= 10;
      ++pos;
    }
    if (pos == start) return std::nullopt;
  }
  if (pos + 1 != s.size() || s[pos] != 'Z') return std::nullopt;
  const std::int64_t days =
      days_from_civil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d));
  return static_cast<double>(days * 86400 + h * 3600 + mi * 60 + sec) + frac;
}

std::vector<TrackPoint> parse_gpx_track(std::string_view xml) {
  std::vector<TrackPoint> out;
  tinyxml2::XMLDocument doc;
  if (doc.Parse(xml.data(), xml.size()) != tinyxml2::XML_SUCCESS) return out;
  const auto* gpx = doc.RootElement();
  if (gpx == nullptr || local_name(gpx) != "gpx") return out;
  for (auto* trk = gpx->FirstChildElement("trk"); trk; trk = trk->NextSiblingElement("trk")) {
    for (auto* seg = trk->FirstChildElement("trkseg"); seg;
         seg = seg->NextSiblingElement("trkseg")) {
      for (auto* pt = seg->FirstChildElement("trkpt"); pt;
           pt = pt->NextSiblingElement("trkpt")) {
        TrackPoint p;
        if (pt->QueryDoubleAttribute("lat", &p.pos.lat_deg) != tinyxml2::XML_SUCCESS ||
            pt->QueryDoubleAttribute("lon", &p.pos.lon_deg) != tinyxml2::XML_SUCCESS) {
          continue;
        }
        const auto* time = pt->FirstChildElement("time");
        if (time == nullptr || time->GetText() == nullptr) continue;
        auto t = parse_iso8601_utc(time->GetText());
        if (!t) continue;
        p.utc_s = *t;
        if (const auto* ele = pt->FirstChildElement("ele")) {
          if (auto v = text_number(ele); v && std::abs(*v) < 100000) p.ele_m = static_cast<float>(*v);
        }
        if (const auto* ext = pt->FirstChildElement("extensions")) read_extensions(ext, p);
        out.push_back(p);
      }
    }
  }
  return out;
}

}  // namespace hog
