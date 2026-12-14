#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <fstream>

#include "hal/mem_storage.hpp"
#include "platform/cc700pro/main/fat_storage.hpp"
#include "platform/host/dir_storage.hpp"

using namespace hog;

namespace {

std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }

std::string text(const std::optional<std::vector<std::uint8_t>>& v) {
  return v ? std::string(v->begin(), v->end()) : std::string("<none>");
}

void exercise(Storage& st) {
  CHECK_FALSE(st.exists("rides/a.fit"));
  CHECK(text(st.read("rides/a.fit")) == "<none>");
  CHECK(st.append("rides/a.fit", bytes("hello")));
  CHECK(st.append("rides/a.fit", bytes(" world")));
  CHECK(text(st.read("rides/a.fit")) == "hello world");
  CHECK(st.write_at("rides/a.fit", 0, bytes("HE")));
  CHECK(text(st.read("rides/a.fit")) == "HEllo world");
  CHECK(st.truncate("rides/a.fit", 5));
  CHECK(text(st.read("rides/a.fit")) == "HEllo");
  CHECK(st.sync("rides/a.fit"));

  CHECK(st.write_atomic("settings.json", bytes("{1}")));
  CHECK(st.write_atomic("settings.json", bytes("{2}")));
  CHECK(text(st.read("settings.json")) == "{2}");

  CHECK(st.append("rides/c.fit", bytes("c")));
  CHECK(st.rename("rides/a.fit", "rides/b.fit"));
  CHECK_FALSE(st.exists("rides/a.fit"));
  CHECK(st.exists("rides/b.fit"));
  CHECK(st.list("rides") == std::vector<std::string>{"b.fit", "c.fit"});
  CHECK(st.remove("rides/b.fit"));
  CHECK_FALSE(st.exists("rides/b.fit"));
  CHECK(st.list("rides") == std::vector<std::string>{"c.fit"});
  CHECK(st.list("nothing").empty());

  // read_at and size
  CHECK(st.write_atomic("rides/r.fit", bytes("0123456789")));
  CHECK(text(st.read_at("rides/r.fit", 2, 3)) == "234");
  CHECK(text(st.read_at("rides/r.fit", 8, 10)) == "89");
  CHECK(text(st.read_at("rides/r.fit", 10, 4)) == "");
  CHECK(text(st.read_at("rides/r.fit", 50, 4)) == "");
  CHECK(text(st.read_at("rides/missing.fit", 0, 4)) == "<none>");
  CHECK(st.size("rides/r.fit") == std::optional<std::size_t>(10));
  CHECK_FALSE(st.size("rides/missing.fit").has_value());
}

}  // namespace

TEST_CASE("storage: memory backend") {
  MemStorage st;
  exercise(st);
}

TEST_CASE("storage: directory backend") {
  const auto root = std::filesystem::temp_directory_path() / "hog_storage_test";
  std::filesystem::remove_all(root);
  DirStorage st(root);
  exercise(st);
  std::filesystem::remove_all(root);
}

TEST_CASE("storage: device FAT backend") {
  const auto root = std::filesystem::temp_directory_path() / "hog_fat_storage_test";
  std::filesystem::remove_all(root);
  FatStorage st(root.string() + "/data");
  exercise(st);
  // rename onto an existing file replaces it, as FAT itself will not
  CHECK(st.write_atomic("x", bytes("old")));
  CHECK(st.write_atomic("y", bytes("new")));
  CHECK(st.rename("y", "x"));
  CHECK(text(st.read("x")) == "new");
  CHECK_FALSE(st.exists("y"));
  CHECK_FALSE(st.rename("missing", "x"));
  CHECK(text(st.read("x")) == "new");
  std::filesystem::remove_all(root);
}

TEST_CASE("storage: device FAT backend finishes a write cut between its renames") {
  const auto root = std::filesystem::temp_directory_path() / "hog_fat_storage_cut";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  // The power went after settings.json became settings.json.old and before the new file,
  // already synced as settings.json.tmp, took its name.
  std::ofstream(root / "settings.json.old") << "{old}";
  std::ofstream(root / "settings.json.tmp") << "{new}";
  FatStorage st(root.string());
  CHECK(st.exists("settings.json"));
  CHECK(text(st.read("settings.json")) == "{new}");
  CHECK(st.list("") == std::vector<std::string>{"settings.json"});
  // A leftover .tmp alone is a write that never finished: the old state (no file) stands, and
  // listings do not show it.
  std::ofstream(root / "pages.json.tmp") << "{half";
  CHECK_FALSE(st.exists("pages.json"));
  CHECK(st.list("") == std::vector<std::string>{"settings.json"});
  CHECK(st.write_atomic("pages.json", bytes("{p}")));
  CHECK(text(st.read("pages.json")) == "{p}");
  CHECK(st.list("") == std::vector<std::string>{"pages.json", "settings.json"});
  // A stale .old next to the file, then a cut in the middle of the next write, then the file
  // deleted: the half-written .tmp must never come back as the file.
  std::ofstream(root / "pages.json.old") << "{stale}";
  std::ofstream(root / "pages.json.tmp") << "{half";
  CHECK(st.remove("pages.json"));
  CHECK_FALSE(st.exists("pages.json"));
  CHECK_FALSE(std::filesystem::exists(root / "pages.json.tmp"));
  CHECK_FALSE(std::filesystem::exists(root / "pages.json.old"));
  // write_atomic clears a stale .old before it writes .tmp
  std::ofstream(root / "settings.json.old") << "{stale}";
  CHECK(st.write_atomic("settings.json", bytes("{newer}")));
  CHECK_FALSE(std::filesystem::exists(root / "settings.json.old"));
  CHECK(text(st.read("settings.json")) == "{newer}");
  std::filesystem::remove_all(root);
}

TEST_CASE("storage: memory power cut keeps only synced bytes") {
  MemStorage st;
  st.append("f", bytes("abc"));
  st.sync("f");
  st.append("f", bytes("def"));
  CHECK(st.synced_size("f") == 3);
  st.write_atomic("s", bytes("state"));  // atomic writes are durable
  st.power_cut();
  CHECK(text(st.read("f")) == "abc");
  CHECK(text(st.read("s")) == "state");
}
