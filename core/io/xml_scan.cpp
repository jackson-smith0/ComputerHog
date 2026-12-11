#include "core/io/xml_scan.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace hog {
namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool is_name_end(char c) { return is_space(c) || c == '>' || c == '/' || c == '='; }

std::string_view local(std::string_view n) {
  const auto colon = n.rfind(':');
  return colon == std::string_view::npos ? n : n.substr(colon + 1);
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
  while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
  return s;
}

void append_utf8(std::string& out, unsigned long cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x110000) {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

}  // namespace

std::optional<std::string_view> XmlTag::attr(std::string_view name) const {
  std::string_view s = attrs_;
  while (true) {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    std::size_t n = 0;
    while (n < s.size() && !is_name_end(s[n])) ++n;
    if (n == 0) return std::nullopt;
    const std::string_view key = s.substr(0, n);
    s.remove_prefix(n);
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    if (s.empty() || s.front() != '=') return std::nullopt;
    s.remove_prefix(1);
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    if (s.empty() || (s.front() != '"' && s.front() != '\'')) return std::nullopt;
    const char q = s.front();
    const auto close = s.find(q, 1);
    if (close == std::string_view::npos) return std::nullopt;
    const std::string_view value = s.substr(1, close - 1);
    s.remove_prefix(close + 1);
    if (local(key) == name) return value;
  }
}

bool xml_scan(std::string_view doc, XmlHandler& h) {
  std::vector<std::string_view> path;
  path.reserve(kXmlMaxDepth);
  bool had_root = false;
  std::size_t i = 0;
  const std::size_t n = doc.size();
  while (i < n) {
    if (doc[i] != '<') {
      const auto lt = doc.find('<', i);
      const std::size_t stop = lt == std::string_view::npos ? n : lt;
      if (!path.empty()) h.text(path, doc.substr(i, stop - i), false);
      i = stop;
      continue;
    }
    const std::string_view rest = doc.substr(i);
    auto skip_to = [&](std::string_view terminator) {
      const auto at = doc.find(terminator, i);
      if (at == std::string_view::npos) return false;
      i = at + terminator.size();
      return true;
    };
    if (rest.rfind("<!--", 0) == 0) {
      if (!skip_to("-->")) return false;
    } else if (rest.rfind("<![CDATA[", 0) == 0) {
      const auto at = doc.find("]]>", i + 9);
      if (at == std::string_view::npos) return false;
      if (!path.empty()) h.text(path, doc.substr(i + 9, at - i - 9), true);
      i = at + 3;
    } else if (rest.rfind("<?", 0) == 0) {
      if (!skip_to("?>")) return false;
    } else if (rest.rfind("<!", 0) == 0) {
      if (!skip_to(">")) return false;
    } else if (rest.rfind("</", 0) == 0) {
      const auto gt = doc.find('>', i);
      if (gt == std::string_view::npos || path.empty()) return false;
      if (local(trim(doc.substr(i + 2, gt - i - 2))) != path.back()) return false;
      h.end(path);
      path.pop_back();
      i = gt + 1;
    } else {
      // A start tag: find its end, skipping '>' inside quoted attribute values.
      std::size_t j = i + 1;
      char quote = 0;
      while (j < n && (quote != 0 || doc[j] != '>')) {
        if (quote != 0 && doc[j] == quote) {
          quote = 0;
        } else if (quote == 0 && (doc[j] == '"' || doc[j] == '\'')) {
          quote = doc[j];
        }
        ++j;
      }
      if (j >= n) return false;
      const bool empty = doc[j - 1] == '/';
      std::string_view inside = doc.substr(i + 1, j - i - 1 - (empty ? 1 : 0));
      std::size_t k = 0;
      while (k < inside.size() && !is_name_end(inside[k])) ++k;
      if (k == 0) return false;
      if (path.empty() && had_root) return false;  // a second root element
      had_root = true;
      if (path.size() >= kXmlMaxDepth) return false;
      path.push_back(local(inside.substr(0, k)));
      h.start(path, XmlTag(inside.substr(k)));
      if (empty) {
        h.end(path);
        path.pop_back();
      }
      i = j + 1;
    }
  }
  return had_root && path.empty();
}

std::string xml_unescape(std::string_view raw) {
  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '&') {
      out += raw[i];
      continue;
    }
    const auto semi = raw.find(';', i);
    if (semi == std::string_view::npos || semi - i > 10) {
      out += raw[i];
      continue;
    }
    const std::string_view ent = raw.substr(i + 1, semi - i - 1);
    if (ent == "amp") out += '&';
    else if (ent == "lt") out += '<';
    else if (ent == "gt") out += '>';
    else if (ent == "quot") out += '"';
    else if (ent == "apos") out += '\'';
    else if (ent.size() > 1 && ent[0] == '#') {
      const bool hex = ent[1] == 'x' || ent[1] == 'X';
      const std::string digits(ent.substr(hex ? 2 : 1));
      char* end = nullptr;
      const unsigned long cp = std::strtoul(digits.c_str(), &end, hex ? 16 : 10);
      if (digits.empty() || *end != '\0') {
        out += raw.substr(i, semi - i + 1);
      } else {
        append_utf8(out, cp);
      }
    } else {
      out += raw.substr(i, semi - i + 1);
    }
    i = semi;
  }
  return out;
}

std::optional<double> xml_finite_number(std::string_view s) {
  s = trim(s);
  if (s.empty() || s.size() > 40) return std::nullopt;
  char buf[48];
  std::memcpy(buf, s.data(), s.size());
  buf[s.size()] = '\0';
  char* end = nullptr;
  const double v = std::strtod(buf, &end);
  if (end != buf + s.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

}  // namespace hog
