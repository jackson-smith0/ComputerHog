#pragma once

#include <tinyxml2.h>

#include <cstdlib>
#include <optional>
#include <string_view>

namespace hog {

// Element name without any "prefix:".
inline std::string_view xml_local_name(const tinyxml2::XMLElement* e) {
  std::string_view n = e->Name();
  const auto colon = n.rfind(':');
  return colon == std::string_view::npos ? n : n.substr(colon + 1);
}

inline std::optional<double> xml_number(const tinyxml2::XMLElement* e) {
  if (e == nullptr) return std::nullopt;
  const char* t = e->GetText();
  if (t == nullptr) return std::nullopt;
  char* end = nullptr;
  const double v = std::strtod(t, &end);
  if (end == t) return std::nullopt;
  return v;
}

// First child element whose local name (namespace prefix ignored) is `name`.
inline const tinyxml2::XMLElement* xml_child(const tinyxml2::XMLElement* e, std::string_view name) {
  if (e == nullptr) return nullptr;
  for (auto* c = e->FirstChildElement(); c != nullptr; c = c->NextSiblingElement()) {
    if (xml_local_name(c) == name) return c;
  }
  return nullptr;
}

inline const tinyxml2::XMLElement* xml_next(const tinyxml2::XMLElement* e, std::string_view name) {
  for (auto* c = e->NextSiblingElement(); c != nullptr; c = c->NextSiblingElement()) {
    if (xml_local_name(c) == name) return c;
  }
  return nullptr;
}

inline std::string_view xml_text(const tinyxml2::XMLElement* e) {
  if (e == nullptr || e->GetText() == nullptr) return {};
  return e->GetText();
}

}  // namespace hog
