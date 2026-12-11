// GPX and TCX course readers.
#include <tinyxml2.h>

#include <cctype>
#include <string>

#include "core/io/xml_util.hpp"
#include "core/nav/course.hpp"

namespace hog {
namespace {

using tinyxml2::XMLElement;

constexpr double kCueSnapM = 30;  // file cues further than this from the route are ignored

std::optional<CueKind> kind_from_type(std::string_view type) {
  std::string t;
  for (const char ch : type) {
    if (std::isalnum(static_cast<unsigned char>(ch))) t += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  if (t.empty()) return std::nullopt;
  struct Name {
    const char* key;
    CueKind kind;
  };
  static constexpr Name kNames[] = {
      {"left", CueKind::kLeft},           {"right", CueKind::kRight},
      {"slightleft", CueKind::kSlightLeft}, {"slightright", CueKind::kSlightRight},
      {"sharpleft", CueKind::kSharpLeft},   {"sharpright", CueKind::kSharpRight},
      {"uturn", CueKind::kUTurn},           {"straight", CueKind::kStraight},
      {"summit", CueKind::kSummit},         {"food", CueKind::kFood},
      {"water", CueKind::kWater},           {"danger", CueKind::kDanger},
      {"finish", CueKind::kFinish},         {"generic", CueKind::kGeneric}};
  for (const auto& n : kNames) {
    if (t == n.key) return n.kind;
  }
  return CueKind::kGeneric;
}

std::optional<LatLon> attr_pos(const XMLElement* e) {
  LatLon p{0, 0};
  if (e->QueryDoubleAttribute("lat", &p.lat_deg) != tinyxml2::XML_SUCCESS ||
      e->QueryDoubleAttribute("lon", &p.lon_deg) != tinyxml2::XML_SUCCESS) {
    return std::nullopt;
  }
  return p;
}

std::optional<LatLon> tcx_pos(const XMLElement* e) {
  const XMLElement* pos = xml_child(e, "Position");
  const auto lat = xml_number(xml_child(pos, "LatitudeDegrees"));
  const auto lon = xml_number(xml_child(pos, "LongitudeDegrees"));
  if (!lat || !lon) return std::nullopt;
  return LatLon{*lat, *lon};
}

struct RawCue {
  LatLon pos;
  CueKind kind;
  std::string note;
};

// Snaps file cues onto the finished course. Files list cues in route order, so each cue is
// placed at or after the previous one; that keeps out-and-back routes right.
void place_cues(Course& c, const std::vector<RawCue>& raw) {
  double min_along = 0;
  for (const auto& r : raw) {
    const RouteHit h = nearest_on_course(c, r.pos, min_along);
    if (h.off_m > kCueSnapM) continue;
    min_along = h.along_m;
    c.cues.push_back({h.along_m, refine_cue_kind(r.kind, r.note), r.note});
  }
  c.cues_from_file = !c.cues.empty();
  finalize_course(c);
}

bool parse_doc(tinyxml2::XMLDocument& doc, std::string_view xml) {
  return doc.Parse(xml.data(), xml.size()) == tinyxml2::XML_SUCCESS && doc.RootElement() != nullptr;
}

}  // namespace

std::optional<Course> parse_course_gpx(std::string_view xml) {
  tinyxml2::XMLDocument doc;
  if (!parse_doc(doc, xml)) return std::nullopt;
  const XMLElement* gpx = doc.RootElement();
  if (xml_local_name(gpx) != "gpx") return std::nullopt;
  Course c;
  auto add_point = [&](const XMLElement* pt) {
    const auto pos = attr_pos(pt);
    if (!pos) return;
    CoursePoint p;
    p.pos = *pos;
    if (const auto e = xml_number(xml_child(pt, "ele"))) p.ele_m = static_cast<float>(*e);
    c.pts.push_back(p);
  };
  for (auto* trk = xml_child(gpx, "trk"); trk; trk = xml_next(trk, "trk")) {
    if (c.name.empty()) c.name = std::string(xml_text(xml_child(trk, "name")));
    for (auto* seg = xml_child(trk, "trkseg"); seg; seg = xml_next(seg, "trkseg")) {
      for (auto* pt = xml_child(seg, "trkpt"); pt; pt = xml_next(pt, "trkpt")) add_point(pt);
    }
  }
  if (c.pts.empty()) {
    for (auto* rte = xml_child(gpx, "rte"); rte; rte = xml_next(rte, "rte")) {
      if (c.name.empty()) c.name = std::string(xml_text(xml_child(rte, "name")));
      for (auto* pt = xml_child(rte, "rtept"); pt; pt = xml_next(pt, "rtept")) add_point(pt);
    }
  }
  if (c.name.empty()) c.name = std::string(xml_text(xml_child(xml_child(gpx, "metadata"), "name")));
  finalize_course(c);
  if (c.pts.size() < 2) return std::nullopt;

  std::vector<RawCue> raw;
  for (auto* w = xml_child(gpx, "wpt"); w; w = xml_next(w, "wpt")) {
    const auto pos = attr_pos(w);
    const auto kind = kind_from_type(xml_text(xml_child(w, "type")));
    if (!pos || !kind) continue;
    std::string note(xml_text(xml_child(w, "name")));
    if (note.empty()) note = std::string(xml_text(xml_child(w, "desc")));
    raw.push_back({*pos, *kind, std::move(note)});
  }
  place_cues(c, raw);
  return c;
}

std::optional<Course> parse_course_tcx(std::string_view xml) {
  tinyxml2::XMLDocument doc;
  if (!parse_doc(doc, xml)) return std::nullopt;
  const XMLElement* root = doc.RootElement();
  if (xml_local_name(root) != "TrainingCenterDatabase") return std::nullopt;
  const XMLElement* course = xml_child(xml_child(root, "Courses"), "Course");
  if (course == nullptr) return std::nullopt;
  Course c;
  c.name = std::string(xml_text(xml_child(course, "Name")));
  for (auto* trk = xml_child(course, "Track"); trk; trk = xml_next(trk, "Track")) {
    for (auto* tp = xml_child(trk, "Trackpoint"); tp; tp = xml_next(tp, "Trackpoint")) {
      const auto pos = tcx_pos(tp);
      if (!pos) continue;
      CoursePoint p;
      p.pos = *pos;
      if (const auto e = xml_number(xml_child(tp, "AltitudeMeters"))) p.ele_m = static_cast<float>(*e);
      c.pts.push_back(p);
    }
  }
  finalize_course(c);
  if (c.pts.size() < 2) return std::nullopt;

  std::vector<RawCue> raw;
  for (auto* cp = xml_child(course, "CoursePoint"); cp; cp = xml_next(cp, "CoursePoint")) {
    const auto pos = tcx_pos(cp);
    const auto kind = kind_from_type(xml_text(xml_child(cp, "PointType")));
    if (!pos || !kind) continue;
    std::string note(xml_text(xml_child(cp, "Notes")));
    if (note.empty()) note = std::string(xml_text(xml_child(cp, "Name")));
    raw.push_back({*pos, *kind, std::move(note)});
  }
  place_cues(c, raw);
  return c;
}

}  // namespace hog
