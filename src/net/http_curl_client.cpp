#include "sv/net_adapters.hpp"

#include <curl/curl.h>
#include <mosquitto.h>
#include <stdexcept>

namespace sv {
NetworkRuntime::NetworkRuntime() {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        throw std::runtime_error("curl initialization failed");
    }
    if (mosquitto_lib_init() != MOSQ_ERR_SUCCESS) {
        curl_global_cleanup();
        throw std::runtime_error("MQTT initialization failed");
    }
}

NetworkRuntime::~NetworkRuntime() {
    mosquitto_lib_cleanup();
    curl_global_cleanup();
}

namespace {
std::size_t discard(char*, std::size_t size, std::size_t count, void*) noexcept {
    return size * count;
}

class CurlClient final : public IHttpClient {
public:
    explicit CurlClient(const NetworkConfig& config) : config_(config) {}

    bool post(const StatusSnapshot& status) override {
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
            curl_slist_append(nullptr, "Content-Type: application/json"), curl_slist_free_all);
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
        if (!headers || !handle) return false;

        const auto body = status_json(status);
        const auto& tls = config_.tls;
        auto* curl = handle.get();
        if (curl_easy_setopt(curl, CURLOPT_URL, config_.http_url.c_str()) ||
#if LIBCURL_VERSION_NUM >= 0x075500
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https") ||
#else
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS)) ||
#endif
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get()) ||
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) ||
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 2000L) ||
            curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 4000L) ||
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, discard) ||
            (!tls.ca_file.empty() && curl_easy_setopt(curl, CURLOPT_CAINFO, tls.ca_file.c_str())) ||
            (!tls.cert_file.empty() && curl_easy_setopt(curl, CURLOPT_SSLCERT, tls.cert_file.c_str())) ||
            (!tls.key_file.empty() && curl_easy_setopt(curl, CURLOPT_SSLKEY, tls.key_file.c_str())) ||
            curl_easy_setopt(curl, CURLOPT_COPYPOSTFIELDS, body.c_str()) ||
            curl_easy_perform(curl) != CURLE_OK) return false;
        long code = 0;
        return curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK &&
               code >= 200 && code < 300;
    }
private:
    NetworkConfig config_;
};
} // namespace

std::unique_ptr<IHttpClient> make_http_client(const NetworkConfig& config) {
    return std::make_unique<CurlClient>(config);
}
} // namespace sv
