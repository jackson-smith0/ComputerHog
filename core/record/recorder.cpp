#include "core/record/recorder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string_view>

#include "core/record/fit_scan.hpp"
#include "core/util/climb_totals.hpp"

namespace hog {
namespace {

using State = RideTimer::State;

// --- current.state: one "key=value" per line; missing keys mean "no value" ---

class StateWriter {
 public:
  void put(const char* k, double v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s=%.6f\n", k, v);
    text_ += buf;
  }
  template <typename T>
  void put(const char* k, const std::optional<T>& v) {
    if (v) put(k, static_cast<double>(*v));
  }
  std::vector<std::uint8_t> bytes() const { return {text_.begin(), text_.end()}; }

 private:
  std::string text_;
};

class StateReader {
 public:
  explicit StateReader(const std::vector<std::uint8_t>& b) {
    std::string_view s(reinterpret_cast<const char*>(b.data()), b.size());
    while (!s.empty()) {
      const auto nl = s.find('\n');
      const std::string_view line = s.substr(0, nl);
      const auto eq = line.find('=');
      if (eq != std::string_view::npos) {
        const std::string value(line.substr(eq + 1));
        char* end = nullptr;
        const double v = std::strtod(value.c_str(), &end);
        if (end != value.c_str()) vals_[std::string(line.substr(0, eq))] = v;
      }
      if (nl == std::string_view::npos) break;
      s.remove_prefix(nl + 1);
    }
  }
  bool has(const char* k) const { return vals_.count(k) > 0; }
  double get(const char* k, double def = 0) const {
    auto it = vals_.find(k);
    return it == vals_.end() ? def : it->second;
  }
  std::optional<int> opt_int(const char* k) const {
    if (!has(k)) return std::nullopt;
    return static_cast<int>(std::lround(get(k)));
  }
  std::optional<float> opt_float(const char* k) const {
    if (!has(k)) return std::nullopt;
    return static_cast<float>(get(k));
  }

 private:
  std::map<std::string, double, std::less<>> vals_;
};

void put_lap(StateWriter& w, const LapSummary& l) {
  w.put("lap.index", static_cast<double>(l.index));
  w.put("lap.start_elapsed_ms", static_cast<double>(l.start_elapsed_ms));
  w.put("lap.elapsed_ms", static_cast<double>(l.elapsed_ms));
  w.put("lap.timer_ms", static_cast<double>(l.timer_ms));
  w.put("lap.distance_m", l.distance_m);
  w.put("lap.avg_speed", l.avg_speed_mps);
  w.put("lap.max_speed", l.max_speed_mps);
  w.put("lap.avg_hr", l.avg_hr);
  w.put("lap.max_hr", l.max_hr);
  w.put("lap.avg_cadence", l.avg_cadence);
  w.put("lap.avg_power", l.avg_power);
  w.put("lap.max_power", l.max_power);
  w.put("lap.ascent", static_cast<double>(l.ascent_m));
  w.put("lap.descent", static_cast<double>(l.descent_m));
}

LapSummary get_lap(const StateReader& r) {
  LapSummary l;
  l.index = static_cast<int>(r.get("lap.index"));
  l.start_elapsed_ms = static_cast<Millis>(r.get("lap.start_elapsed_ms"));
  l.elapsed_ms = static_cast<Millis>(r.get("lap.elapsed_ms"));
  l.timer_ms = static_cast<Millis>(r.get("lap.timer_ms"));
  l.distance_m = r.get("lap.distance_m");
  l.avg_speed_mps = r.opt_float("lap.avg_speed");
  l.max_speed_mps = r.opt_float("lap.max_speed");
  l.avg_hr = r.opt_int("lap.avg_hr");
  l.max_hr = r.opt_int("lap.max_hr");
  l.avg_cadence = r.opt_int("lap.avg_cadence");
  l.avg_power = r.opt_int("lap.avg_power");
  l.max_power = r.opt_int("lap.max_power");
  l.ascent_m = static_cast<float>(r.get("lap.ascent"));
  l.descent_m = static_cast<float>(r.get("lap.descent"));
  l.session_end = true;
  return l;
}

void put_totals(StateWriter& w, const RideSnapshot& s) {
  w.put("elapsed_ms", static_cast<double>(s.elapsed_ms));
  w.put("moving_ms", static_cast<double>(s.moving_ms));
  w.put("distance_m", s.distance_m);
  w.put("avg_speed", s.avg_speed_mps);
  w.put("max_speed", s.max_speed_mps);
  w.put("avg_hr", s.avg_heart_rate);
  w.put("max_hr", s.max_heart_rate);
  w.put("avg_cadence", s.avg_cadence);
  w.put("avg_power", s.avg_power);
  w.put("max_power", s.max_power);
  w.put("np", s.normalized_power);
  w.put("tss", s.tss);
  w.put("if", s.intensity_factor);
  w.put("kj", s.kilojoules);
  w.put("ascent", static_cast<double>(s.ascent_m));
  w.put("descent", static_cast<double>(s.descent_m));
}

RideSnapshot get_totals(const StateReader& r) {
  RideSnapshot s;
  s.elapsed_ms = static_cast<Millis>(r.get("elapsed_ms"));
  s.moving_ms = static_cast<Millis>(r.get("moving_ms"));
  s.distance_m = r.get("distance_m");
  s.avg_speed_mps = r.opt_float("avg_speed");
  s.max_speed_mps = r.opt_float("max_speed");
  s.avg_heart_rate = r.opt_int("avg_hr");
  s.max_heart_rate = r.opt_int("max_hr");
  s.avg_cadence = r.opt_int("avg_cadence");
  s.avg_power = r.opt_int("avg_power");
  s.max_power = r.opt_int("max_power");
  s.normalized_power = r.opt_int("np");
  s.tss = r.opt_float("tss");
  s.intensity_factor = r.opt_float("if");
  s.kilojoules = r.get("kj");
  s.ascent_m = static_cast<float>(r.get("ascent"));
  s.descent_m = static_cast<float>(r.get("descent"));
  return s;
}

// Totals rebuilt from the records alone, for recovery without a state file.
struct Derived {
  RideSnapshot totals;
  LapSummary last_lap;
  std::int64_t start_unix_s = 0;
};

Derived derive(const FitScan& scan) {
  Derived d;
  const auto& recs = scan.records;
  d.start_unix_s = scan.first_timer_start_unix_s.value_or(recs.front().unix_s);
  auto summarize = [](const std::vector<FitRecord>& rs, std::size_t from, double base_distance,
                      RideSnapshot& t) {
    double hr_sum = 0, cad_sum = 0, pw_sum = 0, joules = 0;
    int hr_n = 0, cad_n = 0, pw_n = 0;
    std::vector<float> alts;
    for (std::size_t i = from; i < rs.size(); ++i) {
      const FitRecord& r = rs[i];
      if (r.hr) {
        hr_sum += *r.hr;
        ++hr_n;
        t.max_heart_rate = std::max(t.max_heart_rate.value_or(0), *r.hr);
      }
      if (r.cadence) {
        cad_sum += *r.cadence;
        ++cad_n;
      }
      if (r.power) {
        pw_sum += *r.power;
        joules += *r.power;
        ++pw_n;
        t.max_power = std::max(t.max_power.value_or(0), *r.power);
      }
      if (r.speed_mps) t.max_speed_mps = std::max(t.max_speed_mps.value_or(0.f), *r.speed_mps);
      if (r.alt_m) alts.push_back(*r.alt_m);
    }
    const ClimbTotals climb = climb_totals(alts);
    t.ascent_m = climb.ascent_m;
    t.descent_m = climb.descent_m;
    // One record per running second: the timer ran for the 1 s steps between them, counted
    // from the record before `from` (the previous lap's last), so never longer than elapsed.
    const std::size_t steps = rs.size() - from - (from == 0 ? 1 : 0);
    t.moving_ms = static_cast<Millis>(steps) * 1000;
    t.distance_m = from < rs.size() ? rs.back().distance_m - base_distance : 0;
    if (steps > 0) t.avg_speed_mps = static_cast<float>(t.distance_m / static_cast<double>(steps));
    if (hr_n) t.avg_heart_rate = static_cast<int>(std::lround(hr_sum / hr_n));
    if (cad_n) t.avg_cadence = static_cast<int>(std::lround(cad_sum / cad_n));
    if (pw_n) t.avg_power = static_cast<int>(std::lround(pw_sum / pw_n));
    t.kilojoules = joules / 1000.0;
  };
  summarize(recs, 0, 0, d.totals);
  d.totals.elapsed_ms = (recs.back().unix_s - d.start_unix_s) * 1000;
  d.totals.moving_ms = std::min(d.totals.moving_ms, d.totals.elapsed_ms);

  // The open lap: the records after the last lap message. When that lap message was the last
  // thing written, the open lap has no records and starts at the last one.
  const std::size_t from = std::min(scan.records_before_last_lap, recs.size());
  const double base = from > 0 ? recs[from - 1].distance_m : 0;
  RideSnapshot lap;
  summarize(recs, from, base, lap);
  LapSummary& l = d.last_lap;
  l.index = scan.laps;
  l.start_elapsed_ms = (recs[std::min(from, recs.size() - 1)].unix_s - d.start_unix_s) * 1000;
  l.elapsed_ms = d.totals.elapsed_ms - l.start_elapsed_ms;
  lap.moving_ms = std::min(lap.moving_ms, l.elapsed_ms);
  l.timer_ms = lap.moving_ms;
  l.distance_m = lap.distance_m;
  l.avg_speed_mps = lap.avg_speed_mps;
  l.max_speed_mps = lap.max_speed_mps;
  l.avg_hr = lap.avg_heart_rate;
  l.max_hr = lap.max_heart_rate;
  l.avg_cadence = lap.avg_cadence;
  l.avg_power = lap.avg_power;
  l.max_power = lap.max_power;
  l.ascent_m = lap.ascent_m;
  l.descent_m = lap.descent_m;
  l.session_end = true;
  return d;
}

}  // namespace

std::string fit_file_name(std::int64_t unix_s) {
  const CivilTime c = civil_from_unix(unix_s);
  char buf[40];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d-%02d%02d%02d.fit", c.year, c.month, c.day, c.hour,
                c.minute, c.second);
  return buf;
}

Recorder::Recorder(Storage& storage, UtcClock host_utc) : st_(storage), clock_(host_utc) {}

void Recorder::reset() {
  open_ = false;
  enc_ = FitEncoder{};
  anchor_ = 0;
  laps_written_ = 0;
  prev_ = State::kIdle;
  last_record_s_ = -1;
  last_sync_ = 0;
  fit_bytes_ = 0;
  pending_.clear();
}

void Recorder::open(const RideSnapshot& s) {
  // A file left by an earlier crash or failed save must not be overwritten. If it cannot be
  // closed now, keep it under another name.
  if (st_.exists(kCurrentFit) && !recover() && st_.exists(kCurrentFit)) set_aside();
  reset();
  std::optional<std::int64_t> utc = s.utc_s;
  if (!utc && clock_) utc = clock_();
  anchor_ = utc.value_or(kFitEpochUnix) - s.elapsed_ms / 1000;
  open_ = true;
  st_.remove(kCurrentState);
  st_.remove(kCurrentFit);
  st_.remove(kSaving);
  pending_ = enc_.header(0);
  append_pending();
  enc_.file_id(anchor_);
  enc_.timer_event(anchor_, true, false);
  prev_ = State::kRunning;
}

void Recorder::write_new_laps(const RideEngine& e, bool include_session_end) {
  const auto& laps = e.laps();
  while (laps_written_ < laps.size()) {
    const LapSummary& l = laps[laps_written_];
    if (l.session_end && !include_session_end) break;
    const std::int64_t start = unix_at(l.start_elapsed_ms);
    enc_.lap(l, start, start + l.elapsed_ms / 1000);
    ++laps_written_;
  }
}

void Recorder::on_tick(const RideEngine& e, Millis now) {
  const RideSnapshot& s = e.snapshot();
  if (s.state == State::kIdle || s.state == State::kStopped) return;
  if (!open_) {
    open(s);
    last_sync_ = now;
  }
  const std::int64_t t = unix_at(s.elapsed_ms);
  const bool was_running = prev_ == State::kRunning;
  const bool running = s.state == State::kRunning;
  if (was_running && !running) enc_.timer_event(t, false, s.state == State::kAutoPaused);
  if (!was_running && running) enc_.timer_event(t, true, prev_ == State::kAutoPaused);
  prev_ = s.state;

  if (running && t > last_record_s_) {
    FitRecord r;
    r.unix_s = t;
    if (s.gps_fix && e.last_fix()) r.pos = e.last_fix()->pos;
    r.alt_m = s.altitude_m;
    r.speed_mps = s.speed_mps;
    r.temperature_c = s.temperature_c;
    r.distance_m = s.distance_m;
    r.hr = s.heart_rate;
    if (s.cadence_rpm) r.cadence = static_cast<int>(std::lround(*s.cadence_rpm));
    r.power = s.power_instant;
    enc_.record(r);
    last_record_s_ = t;
  }
  write_new_laps(e, false);
  if (now - last_sync_ >= 10000) {
    flush(e);
    last_sync_ = now;
  }
}

void Recorder::set_aside() {
  std::string base;
  for (int n = 1;; ++n) {
    base = "rides/unrecovered-" + std::to_string(n);
    if (!st_.exists(base + ".fit")) break;
  }
  st_.rename(kCurrentFit, base + ".fit");
  if (st_.exists(kCurrentState)) st_.rename(kCurrentState, base + ".state");
}

bool Recorder::append_pending() {
  if (pending_.empty()) return true;
  if (!st_.append(kCurrentFit, pending_)) {
    // Drop any part that was written so the retry starts on a message boundary.
    st_.truncate(kCurrentFit, fit_bytes_);
    return false;
  }
  fit_bytes_ += pending_.size();
  pending_.clear();
  return true;
}

void Recorder::flush(const RideEngine& e) {
  const auto bytes = enc_.take();
  pending_.insert(pending_.end(), bytes.begin(), bytes.end());
  // The state file must only describe bytes that are really in current.fit. A failed append
  // leaves the file as the state file says; a failed sync leaves more bytes than it says, and
  // recovery would cut them off: without a state file it rebuilds from the records instead.
  if (!append_pending()) return;
  if (!st_.sync(kCurrentFit)) {
    st_.remove(kCurrentState);
    return;
  }
  StateWriter w;
  w.put("fit_bytes", static_cast<double>(fit_bytes_));
  w.put("anchor", static_cast<double>(anchor_));
  w.put("laps_written", static_cast<double>(laps_written_));
  put_totals(w, e.snapshot());
  LapSummary open_lap = e.current_lap();
  open_lap.index = static_cast<int>(laps_written_);
  put_lap(w, open_lap);
  // A state file that failed to update describes fewer bytes than current.fit holds, and
  // recovery would cut the file back to them. Without one, recovery rebuilds from the records.
  if (!st_.write_atomic(kCurrentState, w.bytes())) st_.remove(kCurrentState);
}

std::optional<std::string> Recorder::close_file(std::vector<std::uint8_t> file,
                                                std::int64_t start_unix_s) {
  fit_finish(file);
  const std::string base = fit_file_name(start_unix_s);
  std::string name = "rides/" + base;
  for (int n = 2; st_.exists(name); ++n) {
    name = "rides/" + base.substr(0, base.size() - 4) + "-" + std::to_string(n) + ".fit";
  }
  const bool marked = st_.write_atomic(kSaving, std::vector<std::uint8_t>(name.begin(), name.end()));
  if (!st_.write_atomic(name, file)) {
    if (marked) st_.remove(kSaving);
    return std::nullopt;
  }
  st_.remove(kCurrentFit);
  st_.remove(kCurrentState);
  st_.remove(kSaving);
  if (on_saved_) on_saved_(name, file);
  return name;
}

std::optional<std::string> Recorder::finish(const RideEngine& e, Millis now) {
  (void)now;
  if (!open_) return std::nullopt;
  const RideSnapshot& s = e.snapshot();
  // Journal everything up to the stop first, so a failed save below can still be recovered.
  flush(e);
  const std::int64_t end = unix_at(s.elapsed_ms);
  if (prev_ == State::kRunning) enc_.timer_event(end, false, false);
  write_new_laps(e, true);
  FitSession session;
  session.start_unix_s = anchor_;
  session.end_unix_s = end;
  session.elapsed_ms = s.elapsed_ms;
  session.timer_ms = s.moving_ms;
  session.totals = s;
  enc_.session(session, static_cast<int>(laps_written_));
  enc_.activity(end, s.moving_ms);
  const auto tail = enc_.take();
  auto file = st_.read(kCurrentFit);
  std::optional<std::string> saved;
  if (file && file->size() >= fit_bytes_) {
    file->resize(fit_bytes_);
    file->insert(file->end(), pending_.begin(), pending_.end());
    file->insert(file->end(), tail.begin(), tail.end());
    saved = close_file(std::move(*file), anchor_);
  }
  reset();
  return saved;
}

void Recorder::discard() {
  st_.remove(kCurrentFit);
  st_.remove(kCurrentState);
  st_.remove(kSaving);
  reset();
}

std::optional<std::string> Recorder::recover() {
  // Saved already, but power was cut before the clean-up finished.
  if (const auto marker = st_.read(kSaving)) {
    const std::string name(marker->begin(), marker->end());
    const auto saved = name.empty() ? std::nullopt : st_.read(name);
    st_.remove(kSaving);
    // current.fit already gone: the ride was saved and reported then; only finish the clean-up.
    if (!st_.exists(kCurrentFit)) {
      st_.remove(kCurrentState);
      return std::nullopt;
    }
    // The named file must be this ride's, complete. A marker left by a failed remove could name
    // an older ride. The saved file is current.fit's messages with the ride's end added, so its
    // messages must start with every whole message of current.fit (time_created alone can't
    // tell two rides apart that started before any time source).
    const auto current = st_.read(kCurrentFit);
    if (saved && current && !current->empty() && fit_scan(*saved).complete) {
      const std::size_t hdr = (*current)[0];
      const std::size_t end = fit_scan(*current).whole_end;
      const bool same = end > hdr && saved->size() >= end && (*saved)[0] == hdr &&
                        std::equal(current->begin() + static_cast<std::ptrdiff_t>(hdr),
                                   current->begin() + static_cast<std::ptrdiff_t>(end),
                                   saved->begin() + static_cast<std::ptrdiff_t>(hdr));
      if (same) {
        st_.remove(kCurrentFit);
        st_.remove(kCurrentState);
        return name;
      }
    }
  }
  if (!st_.exists(kCurrentFit)) {
    st_.remove(kCurrentState);
    return std::nullopt;
  }
  auto file = st_.read(kCurrentFit);
  const auto state_bytes = st_.read(kCurrentState);
  std::optional<StateReader> state;
  if (state_bytes) state.emplace(*state_bytes);
  if (state && state->has("fit_bytes")) {
    const auto n = static_cast<std::size_t>(state->get("fit_bytes"));
    if (file && n <= file->size()) file->resize(n);
  }
  FitScan scan;
  if (file) scan = fit_scan(*file);
  if (!file || !scan.header_ok || scan.records.empty()) {
    discard();
    return std::nullopt;
  }
  file->resize(scan.whole_end);

  FitEncoder enc;
  RideSnapshot totals;
  LapSummary last_lap;
  std::int64_t start = 0;
  // Use the state file only if it describes exactly the laps found in the file.
  if (state && state->has("anchor") &&
      static_cast<int>(state->get("laps_written", -1)) == scan.laps) {
    start = static_cast<std::int64_t>(state->get("anchor"));
    totals = get_totals(*state);
    last_lap = get_lap(*state);
    last_lap.index = scan.laps;
  } else {
    const Derived d = derive(scan);
    start = d.start_unix_s;
    totals = d.totals;
    last_lap = d.last_lap;
  }
  const std::int64_t end = start + totals.elapsed_ms / 1000;
  if (scan.timer_running) enc.timer_event(end, false, false);  // a paused ride already has its stop
  enc.lap(last_lap, start + last_lap.start_elapsed_ms / 1000, end);
  FitSession session;
  session.start_unix_s = start;
  session.end_unix_s = end;
  session.elapsed_ms = totals.elapsed_ms;
  session.timer_ms = totals.moving_ms;
  session.totals = totals;
  enc.session(session, scan.laps + 1);
  enc.activity(end, totals.moving_ms);
  const auto tail = enc.take();
  file->insert(file->end(), tail.begin(), tail.end());
  return close_file(std::move(*file), start);
}

}  // namespace hog
