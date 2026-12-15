#include "core/update/release_info.hpp"

#include <cJSON.h>

#include <memory>

#include "core/update/version.hpp"

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};

const char* string_item(const cJSON* obj, const char* key) {
  const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
  return cJSON_IsString(item) ? item->valuestring : nullptr;
}

}  // namespace

ReleaseParse parse_latest_release(std::string_view json) {
  ReleaseParse out;
  const std::unique_ptr<cJSON, JsonDeleter> root(cJSON_ParseWithLength(json.data(), json.size()));
  if (!root || !cJSON_IsObject(root.get())) {
    out.error = "GitHub sent something unexpected";
    return out;
  }
  const char* tag = string_item(root.get(), "tag_name");
  if (tag == nullptr) {
    out.error = "No release found";
    return out;
  }
  if (!parse_firmware_version(tag)) {
    out.error = std::string("Release ") + tag + " is not a version";
    return out;
  }
  ReleaseInfo r;
  r.tag = tag;
  const cJSON* assets = cJSON_GetObjectItemCaseSensitive(root.get(), "assets");
  const cJSON* asset = nullptr;
  cJSON_ArrayForEach(asset, assets) {
    const char* name = string_item(asset, "name");
    const char* url = string_item(asset, "browser_download_url");
    if (name == nullptr || url == nullptr) continue;
    const std::string_view n = name;
    if (n == kFirmwareAsset) {
      const cJSON* size = cJSON_GetObjectItemCaseSensitive(asset, "size");
      if (!cJSON_IsNumber(size) || size->valuedouble <= 0 || size->valuedouble > 0x7FFFFFFF) continue;
      r.firmware_url = url;
      r.firmware_size = static_cast<std::uint32_t>(size->valuedouble);
    } else if (n == kSignatureAsset) {
      r.signature_url = url;
    }
  }
  if (r.firmware_url.empty() || r.signature_url.empty()) {
    out.error = "Release " + r.tag + " has no signed firmware";
    return out;
  }
  out.release = std::move(r);
  return out;
}

}  // namespace hog
