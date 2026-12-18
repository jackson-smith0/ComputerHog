#include <doctest/doctest.h>

#include <functional>
#include <map>

#include "core/nav/rwgps_sync.hpp"
#include "hal/mem_storage.hpp"
#include "nav_fixtures.hpp"

using namespace hog;

namespace {

// Answers like the relay: the pinned collection and each route's TCX, recording each request.
struct FakeRelay : HttpClient {
  std::vector<HttpRequest> seen;
  std::string pinned = R"({"collection":{"routes":[]}})";
  std::map<std::string, HttpResponse> answers;  // by URL, for anything else
  std::string tcx = [] {
    const auto b = navfix::read("nav_route_cues.tcx");
    return std::string(b.begin(), b.end());
  }();
  HttpResponse send(const HttpRequest& r) override {
    seen.push_back(r);
    if (auto it = answers.find(r.url); it != answers.end()) return it->second;
    if (r.url.ends_with("/rwgps/api/collections/pinned.json")) return {true, 200, pinned, ""};
    if (r.url.ends_with(".tcx")) return {true, 200, tcx, ""};
    return {true, 404, R"({"error":"Not found"})", ""};
  }
};

std::string text(MemStorage& st, const char* path) {
  const auto b = st.read(path);
  return b ? std::string(b->begin(), b->end()) : std::string();
}

void put(MemStorage& st, const char* path, const std::string& s) {
  st.write_atomic(path, {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()});
}

void sign_in(MemStorage& st, bool oauth = false) {
  RwgpsAccount a;
  a.relay = "https://relay.example.dev";
  a.token = "T1";
  a.oauth = oauth;
  a.user_name = "Jackson";
  put(st, RwgpsSync::kAccountFile, write_rwgps_account(a));
}

}  // namespace

TEST_CASE("rwgps: relay addresses as typed") {
  CHECK(normalize_relay(" computerhog-relay.me.workers.dev/ ") == "https://computerhog-relay.me.workers.dev");
  CHECK(normalize_relay("https://r.example.dev") == "https://r.example.dev");
  CHECK(normalize_relay("http://r.example.dev").empty());
  CHECK(normalize_relay("https://").empty());
  CHECK(normalize_relay("nodot").empty());
}

TEST_CASE("rwgps: the account file round-trips, and a bad one is refused") {
  RwgpsAccount a;
  a.relay = "https://r.example.dev";
  a.token = "abc";
  a.oauth = true;
  a.user_name = "Jackson";
  a.auto_sync = false;
  a.last_sync_utc = 1765800000;
  const auto b = parse_rwgps_account(write_rwgps_account(a));
  REQUIRE(b.has_value());
  CHECK(b->relay == a.relay);
  CHECK(b->token == "abc");
  CHECK(b->oauth);
  CHECK(b->user_name == "Jackson");
  CHECK_FALSE(b->auto_sync);
  CHECK(b->last_sync_utc == 1765800000);
  CHECK(parse_rwgps_account(R"({"relay":"https://r.example.dev","token":"x"})")->auto_sync);
  CHECK_FALSE(parse_rwgps_account(R"({"relay":"https://r.example.dev"})").has_value());
  CHECK(rwgps_account_problem(R"({"relay":"http://r.example.dev","token":"x"})").find("https") != std::string::npos);
  CHECK(rwgps_account_problem(R"({"relay":"r.example.dev","token":"x"})").empty());
  CHECK_FALSE(rwgps_account_problem("nope").empty());
}

TEST_CASE("rwgps: sync downloads pinned routes once, marks them new, and fetches changed ones again") {
  MemStorage st;
  RouteLibrary lib{st};
  FakeRelay relay;
  RwgpsSync sync{relay, st, lib};
  sign_in(st);
  relay.pinned = R"({"collection":{"routes":[
    {"id":11,"name":"Charles River spin","updated_at":"2026-12-01T10:00:00Z"},
    {"id":12,"name":"Blue Hills","updated_at":"2026-12-02T10:00:00Z"}]}})";
  sync.sync();
  RwgpsStatus s = sync.status();
  CHECK(s.stage == RwgpsStatus::Stage::kDone);
  CHECK(s.total == 2);
  CHECK(s.done == 2);
  CHECK(s.added == 2);
  CHECK(s.updated == 0);
  REQUIRE(lib.count() == 2);
  CHECK(sync.fresh_paths().size() == 2);
  REQUIRE(relay.seen.size() == 3);
  CHECK(relay.seen[0].url == "https://relay.example.dev/rwgps/api/collections/pinned.json");
  CHECK(relay.seen[0].headers.at(0) == std::pair<std::string, std::string>{"Authorization", "Token T1"});
  CHECK(relay.seen[1].url == "https://relay.example.dev/rwgps/api/routes/11.tcx");

  // Nothing changed: only the list is read.
  relay.seen.clear();
  sync.sync();
  CHECK(relay.seen.size() == 1);
  CHECK(sync.status().added == 0);

  // Its details opened: no longer new.
  const std::string first = *sync.fresh_paths().begin();
  sync.mark_seen(first);
  CHECK(sync.fresh_paths().size() == 1);

  // Route 12 changed on Ride with GPS: downloaded again into the same file.
  const auto paths_before = lib.list();
  relay.pinned = R"({"collection":{"routes":[
    {"id":11,"name":"Charles River spin","updated_at":"2026-12-01T10:00:00Z"},
    {"id":12,"name":"Blue Hills","updated_at":"2026-12-09T10:00:00Z"}]}})";
  relay.seen.clear();
  sync.sync();
  s = sync.status();
  CHECK(s.updated == 1);
  CHECK(s.added == 0);
  CHECK(relay.seen.size() == 2);
  CHECK(lib.count() == 2);
  CHECK(lib.list().size() == paths_before.size());
}

TEST_CASE("rwgps: a route deleted on the unit stays deleted, unpinned ones stay, a bad one is skipped") {
  MemStorage st;
  RouteLibrary lib{st};
  FakeRelay relay;
  RwgpsSync sync{relay, st, lib};
  sign_in(st, true);
  relay.pinned = R"({"collection":{"routes":[{"id":1,"name":"A","updated_at":"x"},{"id":2,"name":"B","updated_at":"y"}]}})";
  sync.sync();
  REQUIRE(lib.count() == 2);
  CHECK(relay.seen[0].headers.at(0).second == "Bearer T1");
  const std::string gone = lib.list().front().path;
  REQUIRE(lib.remove(gone));
  // Unpinned on Ride with GPS (2) and a new one (3) that isn't a route.
  relay.pinned = R"({"collection":{"routes":[{"id":1,"name":"A","updated_at":"x"},{"id":3,"name":"C","updated_at":"z"}]}})";
  relay.answers["https://relay.example.dev/rwgps/api/routes/3.tcx"] = {true, 200, "not a route", ""};
  sync.sync();
  const RwgpsStatus s = sync.status();
  CHECK(s.stage == RwgpsStatus::Stage::kDone);
  CHECK(s.failed == 1);
  CHECK(s.added == 0);
  CHECK(lib.count() == 1);  // B stays; A stays deleted
}

TEST_CASE("rwgps: sync fails readably without an account, when signed out or offline") {
  MemStorage st;
  RouteLibrary lib{st};
  FakeRelay relay;
  RwgpsSync sync{relay, st, lib};
  sync.sync();
  CHECK(sync.status().stage == RwgpsStatus::Stage::kFailed);
  CHECK(sync.status().message == "Sign in to Ride with GPS first");
  CHECK(relay.seen.empty());

  sign_in(st);
  relay.answers["https://relay.example.dev/rwgps/api/collections/pinned.json"] =
      {true, 401, R"({"error":"Ride with GPS signed you out. Connect again."})", ""};
  sync.sync();
  CHECK(sync.status().stage == RwgpsStatus::Stage::kFailed);
  CHECK(sync.status().message.find("signed you out") != std::string::npos);

  relay.answers["https://relay.example.dev/rwgps/api/collections/pinned.json"] = {false, 0, "", "No connection"};
  sync.sync();
  CHECK(sync.status().message == "No connection");
  sync.clear_result();
  CHECK(sync.status().stage == RwgpsStatus::Stage::kIdle);
}

TEST_CASE("rwgps: login posts email and password to the relay and saves only the token") {
  MemStorage st;
  RouteLibrary lib{st};
  FakeRelay relay;
  RwgpsSync sync{relay, st, lib};
  relay.answers["https://r.example.dev/rwgps/login"] = {true, 200, R"({"token":"AT9","user_id":7,"user_name":"Jackson"})", ""};
  sync.login("r.example.dev/", "j@x.test", "secret-pw");
  REQUIRE(sync.status().stage == RwgpsStatus::Stage::kDone);
  CHECK(sync.status().signed_in_now);
  REQUIRE(relay.seen.size() == 1);
  CHECK(relay.seen[0].method == "POST");
  CHECK(relay.seen[0].body.find("secret-pw") != std::string::npos);
  const auto a = sync.account();
  REQUIRE(a.has_value());
  CHECK(a->token == "AT9");
  CHECK_FALSE(a->oauth);
  CHECK(a->user_name == "Jackson");
  CHECK(text(st, RwgpsSync::kAccountFile).find("secret-pw") == std::string::npos);
  CHECK(text(st, RwgpsSync::kAccountFile).find("j@x.test") == std::string::npos);

  relay.answers["https://r.example.dev/rwgps/login"] =
      {true, 401, R"({"error":"Ride with GPS did not accept that email and password."})", ""};
  sync.login("https://r.example.dev", "j@x.test", "bad");
  CHECK(sync.status().stage == RwgpsStatus::Stage::kFailed);
  CHECK(sync.status().message.find("did not accept") != std::string::npos);
  CHECK(sync.account()->token == "AT9");  // the earlier sign-in stays

  sync.sign_out();
  CHECK_FALSE(sync.account().has_value());
}

TEST_CASE("rwgps: a route opened while a sync runs stays seen") {
  MemStorage st;
  sign_in(st);
  RouteLibrary lib{st};
  FakeRelay relay;
  relay.pinned = R"({"collection":{"routes":[{"id":1,"name":"A","updated_at":"x"},{"id":2,"name":"B","updated_at":"x"}]}})";
  RwgpsSync sync{relay, st, lib};
  // The rider opens the first route's details while the second is coming down.
  struct Hook : HttpClient {
    FakeRelay& inner;
    RwgpsSync* sync = nullptr;
    explicit Hook(FakeRelay& r) : inner(r) {}
    HttpResponse send(const HttpRequest& r) override {
      if (r.url.ends_with("/2.tcx")) {
        for (const std::string& p : sync->fresh_paths()) sync->mark_seen(p);
      }
      return inner.send(r);
    }
  } hook{relay};
  RwgpsSync hooked{hook, st, lib};
  hook.sync = &hooked;
  hooked.sync();
  REQUIRE(hooked.status().stage == RwgpsStatus::Stage::kDone);
  CHECK(hooked.fresh_paths().size() == 1);  // only the second one is still New
}

TEST_CASE("rwgps: a route that streams to storage is saved, and nothing is left behind") {
  MemStorage st;
  sign_in(st);
  RouteLibrary lib{st};
  // A client like the firmware's: the TCX arrives in pieces through on_body.
  struct Streaming : HttpClient {
    FakeRelay inner;
    int pieces = 0;
    HttpResponse send(const HttpRequest& r) override {
      HttpResponse res = inner.send(r);
      if (!r.on_body || res.status != 200 || !r.url.ends_with(".tcx")) return res;
      for (std::size_t i = 0; i < res.body.size(); i += 1000) {
        ++pieces;
        if (!r.on_body(res.body.data() + i, std::min<std::size_t>(1000, res.body.size() - i))) return {false, 0, "", "Could not save"};
      }
      res.body.clear();
      return res;
    }
  } http;
  http.inner.pinned = R"({"collection":{"routes":[{"id":5,"name":"Coast","updated_at":"x"}]}})";
  RwgpsSync sync{http, st, lib};
  sync.sync();
  REQUIRE(sync.status().stage == RwgpsStatus::Stage::kDone);
  CHECK(sync.status().added == 1);
  CHECK(http.pieces > 1);
  CHECK_FALSE(st.exists(RwgpsSync::kPartPath));
  REQUIRE(lib.count() == 1);
  const auto saved = st.read(lib.list()[0].path);
  REQUIRE(saved);
  CHECK(std::string(saved->begin(), saved->end()) == http.inner.tcx);
}

TEST_CASE("rwgps: a route too big for free memory is skipped, not read") {
  MemStorage st;
  sign_in(st);
  RouteLibrary lib{st};
  FakeRelay relay;
  relay.pinned = R"({"collection":{"routes":[{"id":5,"name":"Coast","updated_at":"x"}]}})";
  RwgpsSync sync{relay, st, lib};
  std::size_t asked = 0;
  sync.set_fits_in_memory([&](std::size_t n) {
    asked = n;
    return false;
  });
  sync.sync();
  REQUIRE(sync.status().stage == RwgpsStatus::Stage::kDone);
  CHECK(sync.status().failed == 1);
  CHECK(asked == relay.tcx.size());
  CHECK(lib.count() == 0);
  CHECK_FALSE(st.exists(RwgpsSync::kPartPath));
}

TEST_CASE("rwgps: a ride stops a long download part way") {
  MemStorage st;
  sign_in(st);
  RouteLibrary lib{st};
  std::atomic<bool> cancel{false};
  struct Streaming : HttpClient {
    FakeRelay inner;
    std::atomic<bool>* cancel = nullptr;
    HttpResponse send(const HttpRequest& r) override {
      HttpResponse res = inner.send(r);
      if (!r.on_body || !r.url.ends_with(".tcx")) return res;
      for (std::size_t i = 0; i < res.body.size(); i += 500) {
        if (i > 0) *cancel = true;  // the ride starts after the first piece
        if (!r.on_body(res.body.data() + i, std::min<std::size_t>(500, res.body.size() - i))) return {false, 0, "", "Stopped"};
      }
      res.body.clear();
      return res;
    }
  } http;
  http.cancel = &cancel;
  http.inner.pinned = R"({"collection":{"routes":[{"id":5,"name":"Coast","updated_at":"x"}]}})";
  RwgpsSync sync{http, st, lib};
  sync.sync(&cancel);
  CHECK(sync.status().stage == RwgpsStatus::Stage::kFailed);
  CHECK(sync.status().message == "Stopped");
  CHECK(lib.count() == 0);
  CHECK_FALSE(st.exists(RwgpsSync::kPartPath));
}
