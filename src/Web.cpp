#include "Web.hpp"

#include "beatsaber-hook/shared/utils/logging.hpp"
#include "libcurl/shared/curl.h"

namespace BeatmapScanner {
namespace {

std::size_t WriteCallback(void* contents, std::size_t size, std::size_t nmemb, void* userdata) {
    auto* output = static_cast<std::string*>(userdata);
    std::size_t length = size * nmemb;
    try {
        output->append(static_cast<char*>(contents), length);
    } catch (...) {
        return 0;
    }
    return length;
}

}  // namespace

void HttpInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }

long HttpGet(std::string const& url, std::string& out, long timeoutSeconds) {
    auto* curl = curl_easy_init();
    if (curl == nullptr) return 0;

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/json");
    headers = curl_slist_append(headers, "X-BSSB: true");

    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "BeatmapScannerQuest/1.0 (BeatSaber/1.40.8)");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);

    CURLcode result = curl_easy_perform(curl);

    long status = 0;
    if (result == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return status;
}

}  // namespace BeatmapScanner
