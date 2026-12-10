#include "Web.hpp"

#include "beatsaber-hook/shared/utils/logging.hpp"
#include "libcurl/shared/curl.h"
#include "paper2_scotland2/shared/logger.hpp"

#include <dirent.h>

#include <fstream>
#include <iterator>

namespace BeatmapScanner {
namespace {

constexpr auto Logger = Paper::ConstLoggerContext("BeatmapScanner");

// The libcurl build we link has no CA bundle compiled in, and Android has no
// /etc/ssl/certs bundle. Its system trust store is a directory of individual
// certificates instead, so read them once into a single PEM blob and hand that
// to libcurl. CURLOPT_CAPATH does not work here (the stored hashes are not the
// ones OpenSSL looks up), but CURLOPT_CAINFO_BLOB does. Prefer the live
// Conscrypt APEX copy (Android 14+) and fall back to the legacy path.
struct TrustStore {
    std::string directory;
    std::string pem;
};

TrustStore const& GetTrustStore() {
    static TrustStore store = [] {
        TrustStore result;
        char const* directories[] = {
            "/apex/com.android.conscrypt/cacerts",
            "/system/etc/security/cacerts",
        };

        for (auto* directory : directories) {
            DIR* handle = opendir(directory);
            if (handle == nullptr) continue;

            while (auto* entry = readdir(handle)) {
                std::string name = entry->d_name;
                if (name.size() < 2 || name.substr(name.size() - 2) != ".0") continue;

                std::ifstream file(std::string(directory) + "/" + name, std::ios::binary);
                if (!file) continue;
                result.pem.append(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
                result.pem.push_back('\n');
            }
            closedir(handle);

            if (!result.pem.empty()) {
                result.directory = directory;
                break;
            }
        }

        return result;
    }();
    return store;
}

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

void HttpInit() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    auto const& trust = GetTrustStore();
    if (trust.pem.empty()) {
        Logger.warn("No Android system CA store found; HTTPS requests will fail verification");
    } else {
        Logger.info("HTTPS trust store: {} ({} bytes)", trust.directory, trust.pem.size());
    }
}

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
    auto const& trust = GetTrustStore();
    if (!trust.pem.empty()) {
        // NOCOPY is safe: the bundle is a function-local static that outlives
        // every request.
        curl_blob blob{const_cast<char*>(trust.pem.data()), trust.pem.size(), CURL_BLOB_NOCOPY};
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
    }
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

    CURLcode result = curl_easy_perform(curl);
    if (result != CURLE_OK) {
        Logger.warn("GET {} failed: {} ({})", url, static_cast<int>(result), curl_easy_strerror(result));
    }

    long status = 0;
    if (result == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return status;
}

}  // namespace BeatmapScanner
