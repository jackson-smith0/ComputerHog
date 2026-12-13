#include "ui/pages_file.hpp"

#include <cJSON.h>

#include <memory>

namespace hog {
namespace {

struct JsonDeleter {
  void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

std::string page_ref(int index, const std::string& name) {
  return "page " + std::to_string(index + 1) + (name.empty() ? "" : " (\"" + name + "\")");
}

void use_defaults(PagesLoad& load) {
  load.used_defaults = true;
  load.pages = default_pages();
}

}  // namespace

PageConfig to_config(const PageLayout& page) {
  PageConfig c;
  c.name = page.name;
  c.layout_key = page.layout_key;
  c.kind = page.kind;
  for (const auto& row : page.rows) c.fields.insert(c.fields.end(), row.begin(), row.end());
  return c;
}

std::vector<PageConfig> default_page_configs() {
  std::vector<PageConfig> out;
  for (const PageLayout& p : default_pages()) out.push_back(to_config(p));
  return out;
}

PagesLoad parse_pages_json(std::string_view json) {
  PagesLoad load;
  Json root{cJSON_ParseWithLength(json.data(), json.size())};
  if (!root || !cJSON_IsObject(root.get())) {
    load.errors.push_back("not a pages file (expected a JSON object)");
    use_defaults(load);
    return load;
  }
  const cJSON* version = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
  if (!cJSON_IsNumber(version) || version->valueint != 1) {
    load.errors.push_back("unsupported version (expected 1)");
    use_defaults(load);
    return load;
  }
  const cJSON* pages = cJSON_GetObjectItemCaseSensitive(root.get(), "pages");
  if (!cJSON_IsArray(pages)) {
    load.errors.push_back("\"pages\" must be a list");
    use_defaults(load);
    return load;
  }

  int index = 0;
  const cJSON* page = nullptr;
  cJSON_ArrayForEach(page, pages) {
    const int i = index++;
    if (i >= kMaxPages) {
      if (i == kMaxPages) load.errors.push_back("only the first 10 pages are used");
      continue;
    }
    PageConfig c;
    const cJSON* name = cJSON_GetObjectItemCaseSensitive(page, "name");
    if (cJSON_IsString(name) && name->valuestring[0] != '\0') c.name = name->valuestring;
    if (c.name.empty()) c.name = "PAGE " + std::to_string(i + 1);
    if (c.name.size() > kMaxPageNameChars) {
      load.errors.push_back(page_ref(i, c.name) + ": name shortened to 12 characters");
      c.name.resize(kMaxPageNameChars);
    }

    const cJSON* kind = cJSON_GetObjectItemCaseSensitive(page, "kind");
    if (kind != nullptr) {
      const auto k = cJSON_IsString(kind) ? page_kind_from_key(kind->valuestring) : std::nullopt;
      if (!k) {
        const std::string key = cJSON_IsString(kind) ? kind->valuestring : "";
        load.errors.push_back(page_ref(i, c.name) + ": unknown kind \"" + key + "\"");
        continue;
      }
      c.kind = *k;
    }

    const cJSON* layout = cJSON_GetObjectItemCaseSensitive(page, "layout");
    const LayoutTemplate* t =
        cJSON_IsString(layout) ? find_template(layout->valuestring) : nullptr;
    if (t == nullptr) {
      const std::string key = cJSON_IsString(layout) ? layout->valuestring : "";
      load.errors.push_back(page_ref(i, c.name) + ": unknown layout \"" + key + "\"");
      continue;
    }
    c.layout_key = std::string(t->key);
    if (t->kind != c.kind) {
      load.errors.push_back(page_ref(i, c.name) + ": layout \"" + c.layout_key + "\" is not a " +
                            std::string(page_kind_key(c.kind)) + " layout");
      continue;
    }

    const cJSON* visible = cJSON_GetObjectItemCaseSensitive(page, "visible");
    c.visible = !cJSON_IsFalse(visible);

    const cJSON* fields = cJSON_GetObjectItemCaseSensitive(page, "fields");
    bool ok = cJSON_IsArray(fields);
    const cJSON* field = nullptr;
    if (ok) {
      cJSON_ArrayForEach(field, fields) {
        const std::string key = cJSON_IsString(field) ? field->valuestring : "";
        // value_or rather than *id: GCC 14 at -Os (the firmware build) wrongly warns that the
        // optional may be read uninitialised.
        const auto id = field_from_key(key);
        if (!id) {
          load.errors.push_back(page_ref(i, c.name) + ": unknown field \"" + key + "\"");
          ok = false;
          break;
        }
        c.fields.push_back(id.value_or(FieldId{}));
      }
    } else {
      load.errors.push_back(page_ref(i, c.name) + ": \"fields\" must be a list");
    }
    if (!ok) continue;
    if (static_cast<int>(c.fields.size()) != t->slot_count()) {
      load.errors.push_back(page_ref(i, c.name) + ": layout \"" + c.layout_key + "\" needs " +
                            std::to_string(t->slot_count()) + " fields, has " +
                            std::to_string(c.fields.size()));
      continue;
    }
    if (c.visible) load.pages.push_back(*make_page(c.name, c.layout_key, c.fields));
    load.configs.push_back(std::move(c));
  }

  if (load.pages.empty()) {
    load.errors.push_back("no visible pages: using the default pages");
    use_defaults(load);
  }
  return load;
}

std::string write_pages_json(const std::vector<PageConfig>& pages) {
  Json root{cJSON_CreateObject()};
  cJSON_AddNumberToObject(root.get(), "version", 1);
  cJSON* list = cJSON_AddArrayToObject(root.get(), "pages");
  for (const PageConfig& p : pages) {
    cJSON* page = cJSON_CreateObject();
    cJSON_AddStringToObject(page, "name", p.name.c_str());
    if (p.kind != PageKind::kData) {
      cJSON_AddStringToObject(page, "kind", std::string(page_kind_key(p.kind)).c_str());
    }
    cJSON_AddStringToObject(page, "layout", p.layout_key.c_str());
    cJSON_AddBoolToObject(page, "visible", p.visible);
    cJSON* fields = cJSON_AddArrayToObject(page, "fields");
    for (FieldId id : p.fields) {
      cJSON_AddItemToArray(fields, cJSON_CreateString(std::string(field_key(id)).c_str()));
    }
    cJSON_AddItemToArray(list, page);
  }
  char* text = cJSON_Print(root.get());
  std::string out = text != nullptr ? text : "";
  cJSON_free(text);
  return out + "\n";
}

}  // namespace hog
