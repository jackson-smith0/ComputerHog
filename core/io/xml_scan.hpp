#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hog {

// The attributes of one start tag, read straight from the document.
class XmlTag {
 public:
  explicit XmlTag(std::string_view attrs) : attrs_(attrs) {}
  // Raw value of the attribute `name` (prefix ignored), entities not decoded.
  std::optional<std::string_view> attr(std::string_view name) const;

 private:
  std::string_view attrs_;
};

// Receives a document's elements in order. `path` holds the local names (prefix removed) of the
// open elements, the innermost last, including the one the call is about.
class XmlHandler {
 public:
  virtual ~XmlHandler() = default;
  virtual void start(const std::vector<std::string_view>& path, const XmlTag& tag) = 0;
  virtual void end(const std::vector<std::string_view>& path) = 0;
  // Character data inside the innermost open element, in pieces; `raw` still has entities
  // unless it came from CDATA.
  virtual void text(const std::vector<std::string_view>& path, std::string_view raw, bool cdata) = 0;
};

// Elements nested deeper than this make the document unreadable: GPX and TCX need fewer than
// 10, and a hostile file must not grow the open-element list without bound.
inline constexpr std::size_t kXmlMaxDepth = 64;

// Walks `doc` without building a tree, so memory stays small however big the file is.
// False when the document is not well formed (unclosed or mismatched tags, no root element)
// or nests deeper than kXmlMaxDepth.
bool xml_scan(std::string_view doc, XmlHandler& h);

// Decodes &amp; &lt; &gt; &quot; &apos; and numeric character references.
std::string xml_unescape(std::string_view raw);

// A number from element text or an attribute value; nothing unless the whole value (spaces
// trimmed) is a finite number.
std::optional<double> xml_finite_number(std::string_view s);

}  // namespace hog
