// GPX and TCX course readers.
#include <algorithm>
#include <cctype>
#include <string>

#include "core/io/xml_scan.hpp"
#include "core/nav/course.hpp"

namespace hog {
namespace {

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

using Path = std::vector<std::string_view>;

// The element `back` levels up from the innermost one ("" past the root).
std::string_view up(const Path& p, std::size_t back) { return back < p.size() ? p[p.size() - 1 - back] : std::string_view(); }

std::optional<double> attr_number(const XmlTag& t, std::string_view name) {
  const auto v = t.attr(name);
  return v ? xml_finite_number(*v) : std::nullopt;
}

// Pre-sizes the point list from how often `tag` appears, so a big file is not copied while
// the list grows. Each point appears as a start and an end tag. The count is not checked
// against the document yet (the name could fill a comment), so the reserve is capped: by what
// the file could hold at 40 bytes a point (`<trkpt lat="45.5" lon="-122.6"/>` is 34), and at
// 20000 points. A longer route still reads; its list just grows.
std::size_t estimate(std::string_view xml, std::string_view tag) {
  constexpr std::size_t kMinPointBytes = 40;
  constexpr std::size_t kMaxReserve = 20000;
  std::size_t n = 0;
  for (auto at = xml.find(tag); at != std::string_view::npos; at = xml.find(tag, at + tag.size())) ++n;
  return std::min({n / 2 + 1, xml.size() / kMinPointBytes + 1, kMaxReserve});
}

// A point being read: lat/lon, elevation.
struct PendingPoint {
  std::optional<double> lat, lon;
  std::optional<double> ele;
};

void push_point(std::vector<CoursePoint>& out, const PendingPoint& pp) {
  if (!pp.lat || !pp.lon) return;
  CoursePoint p;
  p.pos = {*pp.lat, *pp.lon};
  if (pp.ele) p.ele_m = static_cast<float>(*pp.ele);
  out.push_back(p);
}

struct PendingCue {
  std::optional<double> lat, lon;
  std::string type, name, note;
};

class GpxReader : public XmlHandler {
 public:
  explicit GpxReader(std::string_view xml) {
    trk_.reserve(estimate(xml, "trkpt"));
  }

  void start(const Path& p, const XmlTag& t) override {
    text_.clear();
    if (p.size() == 1) {
      ok_ = p[0] == "gpx";
      return;
    }
    const std::string_view e = p.back();
    if ((e == "trkpt" && up(p, 1) == "trkseg" && up(p, 2) == "trk") || (e == "rtept" && up(p, 1) == "rte")) {
      pt_ = PendingPoint{attr_number(t, "lat"), attr_number(t, "lon"), std::nullopt};
    } else if (e == "wpt" && p.size() == 2) {
      cue_ = PendingCue{attr_number(t, "lat"), attr_number(t, "lon"), {}, {}, {}};
    }
  }

  void text(const Path&, std::string_view raw, bool cdata) override {
    text_ += cdata ? std::string(raw) : xml_unescape(raw);
  }

  void end(const Path& p) override {
    const std::string_view e = p.back();
    const std::string_view parent = up(p, 1);
    if (e == "ele" && (parent == "trkpt" || parent == "rtept")) {
      pt_.ele = xml_finite_number(text_);
    } else if (e == "trkpt" && parent == "trkseg") {
      push_point(trk_, pt_);
    } else if (e == "rtept" && parent == "rte") {
      if (trk_.empty()) push_point(rte_, pt_);
    } else if (e == "name" && parent == "trk" && trk_name_.empty()) {
      trk_name_ = trimmed(text_);
    } else if (e == "name" && parent == "rte" && rte_name_.empty()) {
      rte_name_ = trimmed(text_);
    } else if (e == "name" && parent == "metadata" && meta_name_.empty()) {
      meta_name_ = trimmed(text_);
    } else if (parent == "wpt" && p.size() == 3) {
      if (e == "type") cue_.type = trimmed(text_);
      if (e == "name") cue_.name = trimmed(text_);
      if (e == "desc") cue_.note = trimmed(text_);
    } else if (e == "wpt" && p.size() == 2) {
      cues_.push_back(std::move(cue_));
      cue_ = {};
    }
    text_.clear();
  }

  bool ok() const { return ok_; }
  Course take(std::vector<FileCue>& raw) {
    Course c;
    c.pts = trk_.empty() ? std::move(rte_) : std::move(trk_);
    c.name = !trk_name_.empty() ? trk_name_ : !rte_name_.empty() ? rte_name_ : meta_name_;
    for (auto& q : cues_) {
      const auto kind = kind_from_type(q.type);
      if (!q.lat || !q.lon || !kind) continue;
      raw.push_back({LatLon{*q.lat, *q.lon}, *kind, q.name.empty() ? q.note : q.name});
    }
    return c;
  }

 private:
  static std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
  }

  bool ok_ = false;
  std::string text_;
  PendingPoint pt_;
  PendingCue cue_;
  std::vector<CoursePoint> trk_, rte_;
  std::vector<PendingCue> cues_;
  std::string trk_name_, rte_name_, meta_name_;
};

class TcxReader : public XmlHandler {
 public:
  explicit TcxReader(std::string_view xml) { pts_.reserve(estimate(xml, "Trackpoint")); }

  void start(const Path& p, const XmlTag&) override {
    text_.clear();
    if (p.size() == 1) {
      ok_ = p[0] == "TrainingCenterDatabase";
      return;
    }
    const std::string_view e = p.back();
    if (e == "Course" && up(p, 1) == "Courses") {
      ++courses_;
    } else if (in_course(p) && e == "Trackpoint" && up(p, 1) == "Track") {
      pt_ = {};
    } else if (in_course(p) && e == "CoursePoint" && up(p, 1) == "Course") {
      cue_ = {};
    }
  }

  void text(const Path&, std::string_view raw, bool cdata) override {
    text_ += cdata ? std::string(raw) : xml_unescape(raw);
  }

  void end(const Path& p) override {
    if (!in_course(p)) {
      text_.clear();
      return;
    }
    const std::string_view e = p.back();
    const std::string_view parent = up(p, 1);
    const std::string_view owner = up(p, 2);  // Trackpoint or CoursePoint for position values
    if (owner == "Trackpoint" && parent == "Position") {
      if (e == "LatitudeDegrees") pt_.lat = xml_finite_number(text_);
      if (e == "LongitudeDegrees") pt_.lon = xml_finite_number(text_);
    } else if (owner == "CoursePoint" && parent == "Position") {
      if (e == "LatitudeDegrees") cue_.lat = xml_finite_number(text_);
      if (e == "LongitudeDegrees") cue_.lon = xml_finite_number(text_);
    } else if (parent == "Trackpoint" && e == "AltitudeMeters") {
      pt_.ele = xml_finite_number(text_);
    } else if (e == "Trackpoint" && parent == "Track") {
      push_point(pts_, pt_);
    } else if (parent == "CoursePoint") {
      if (e == "PointType") cue_.type = text_;
      if (e == "Notes") cue_.note = text_;
      if (e == "Name") cue_.name = text_;
    } else if (e == "CoursePoint" && parent == "Course") {
      cues_.push_back(std::move(cue_));
      cue_ = {};
    } else if (e == "Name" && parent == "Course" && name_.empty()) {
      name_ = text_;
    }
    text_.clear();
  }

  bool ok() const { return ok_ && courses_ > 0; }
  Course take(std::vector<FileCue>& raw) {
    Course c;
    c.pts = std::move(pts_);
    c.name = name_;
    for (auto& q : cues_) {
      const auto kind = kind_from_type(q.type);
      if (!q.lat || !q.lon || !kind) continue;
      raw.push_back({LatLon{*q.lat, *q.lon}, *kind, q.note.empty() ? q.name : q.note});
    }
    return c;
  }

 private:
  // Inside the first Course of the file.
  bool in_course(const Path& p) const {
    return courses_ == 1 && p.size() >= 3 && p[1] == "Courses" && p[2] == "Course";
  }

  bool ok_ = false;
  int courses_ = 0;
  std::string text_;
  PendingPoint pt_;
  PendingCue cue_;
  std::vector<CoursePoint> pts_;
  std::vector<PendingCue> cues_;
  std::string name_;
};

template <class Reader>
std::optional<Course> read_course(std::string_view xml) {
  Reader r(xml);
  if (!xml_scan(xml, r) || !r.ok()) return std::nullopt;
  std::vector<FileCue> raw;
  Course c = r.take(raw);
  finalize_course(c);
  if (c.pts.size() < 2) return std::nullopt;
  place_file_cues(c, raw);
  return c;
}

}  // namespace

std::optional<Course> parse_course_gpx(std::string_view xml) { return read_course<GpxReader>(xml); }
std::optional<Course> parse_course_tcx(std::string_view xml) { return read_course<TcxReader>(xml); }

}  // namespace hog
