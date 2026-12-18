#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace hog {

struct HttpRequest {
  std::string method = "GET";
  std::string url;  // https://...
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;               // sent when not empty
  std::size_t max_bytes = 64 * 1024;  // a longer answer fails
};

struct HttpResponse {
  bool ok = false;     // an answer came back (any status); false: no connection, too long...
  int status = 0;
  std::string body;
  std::string error;   // why there was no answer, for the screen
};

// One HTTPS request at a time, blocking until the whole answer is in: called only from a
// background task (the firmware's), never from the UI.
class HttpClient {
 public:
  virtual ~HttpClient() = default;
  virtual HttpResponse send(const HttpRequest& r) = 0;
};

}  // namespace hog
