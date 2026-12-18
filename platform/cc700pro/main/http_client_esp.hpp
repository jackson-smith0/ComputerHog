// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>

#include "hal/http_client.hpp"

namespace hog::cc700 {

// HttpClient over esp_http_client: HTTPS checked against the certificate bundle; redirects are
// not followed (the relay sends none). Blocking; call it from a background task (run_in_background), never the UI loop.
class EspHttpClient : public HttpClient {
 public:
  HttpResponse send(const HttpRequest& r) override;
};

// Runs `work` on its own low-priority task (stack big enough for TLS), which ends with it.
// False if the task could not be created (out of memory); `work` then never runs.
bool run_in_background(std::function<void()> work);

}  // namespace hog::cc700
