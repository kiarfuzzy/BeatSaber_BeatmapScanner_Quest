#pragma once

#include <string>

namespace BeatmapScanner {

// Performs a blocking GET request. Returns the HTTP status code (0 on transport failure).
long HttpGet(std::string const& url, std::string& out, long timeoutSeconds = 15);

void HttpInit();

}  // namespace BeatmapScanner
