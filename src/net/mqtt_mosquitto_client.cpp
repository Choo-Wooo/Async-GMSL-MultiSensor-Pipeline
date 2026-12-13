#include "sv/net_adapters.hpp"

#include <mosquitto.h>
#include <atomic>
#include <climits>
#include <cstring>
#include <stdexcept>

namespace sv {
namespace {
constexpr char availability[] = "video/availability";
constexpr char control[] = "video/control";

void check(int rc) {
    if (rc != MOSQ_ERR_SUCCESS) throw std::runtime_error("MQTT configuration failed");
}

struct CallbackContext {
    CommandHandler enqueue;
    std::string scoped_control;
    std::atomic<bool> accepting{false};
    std::atomic<bool> connected{false};
    std::mutex mutex;
    std::condition_variable ack;
    int offline_id{};
};

void on_connect(mosquitto* client, void* data, int rc) noexcept {
    auto& ctx = *static_cast<CallbackContext*>(data);
    std::lock_guard<std::mutex> lock(ctx.mutex);
    if (rc || !ctx.accepting) return;
    if (!ctx.enqueue ||
        (mosquitto_subscribe(client, nullptr, control, 1) == MOSQ_ERR_SUCCESS &&
         mosquitto_subscribe(client, nullptr, ctx.scoped_control.c_str(), 1) == MOSQ_ERR_SUCCESS)) {
        ctx.connected = true;
        mosquitto_publish(client, nullptr, availability, 6, "online", 1, true);
    }
}

void on_disconnect(mosquitto*, void* data, int) noexcept {
    auto& ctx = *static_cast<CallbackContext*>(data);
    ctx.connected = false;
    ctx.ack.notify_all();
}

void on_publish(mosquitto*, void* data, int id) noexcept {
    auto& ctx = *static_cast<CallbackContext*>(data);
    std::lock_guard<std::mutex> lock(ctx.mutex);
    if (ctx.offline_id == id) {
        ctx.offline_id = 0;
        ctx.ack.notify_all();
    }
}

void on_message(mosquitto*, void* data, const mosquitto_message* message) noexcept {
    auto& ctx = *static_cast<CallbackContext*>(data);
    if (!ctx.accepting || !message || message->retain || !message->payload ||
        message->payloadlen <= 0 ||
        (std::strcmp(message->topic, control) != 0 && ctx.scoped_control != message->topic)) return;
    try {
        const std::string payload(static_cast<const char*>(message->payload),
                                  static_cast<std::size_t>(message->payloadlen));
        if (auto cmd = parse_command(payload); cmd && ctx.accepting) ctx.enqueue(std::move(*cmd));
    } catch (...) {
        // Never unwind through the C callback boundary.
    }
}

class MqttClient final : public IMqttClient {
public:
    MqttClient(NetworkConfig config, std::string id)
        : config_(std::move(config)), id_(std::move(id)) {}
    ~MqttClient() override { stop(); }

    void start(CommandHandler handler) override {
        if (client_ || (config_.remote_control_enabled && !handler)) throw std::logic_error("invalid MQTT start");
        Handle client(mosquitto_new(id_.c_str(), true, &context_), mosquitto_destroy);
        if (!client) throw std::runtime_error("MQTT initialization failed");
        auto* m = client.get();
        mosquitto_connect_callback_set(m, on_connect);
        mosquitto_disconnect_callback_set(m, on_disconnect);
        if (config_.remote_control_enabled) {
            context_.scoped_control = "video/" + id_ + "/control";
            context_.enqueue = std::move(handler);
            mosquitto_message_callback_set(m, on_message);
        }
        mosquitto_publish_callback_set(m, on_publish);
        check(mosquitto_will_set(m, availability, 7, "offline", 1, true));
        check(mosquitto_reconnect_delay_set(m, 1, 5, true));
        const auto& tls = config_.tls;
        if (!tls.ca_file.empty() || !tls.cert_file.empty()) {
            check(mosquitto_tls_set(m, tls.ca_file.empty() ? nullptr : tls.ca_file.c_str(),
                                    tls.ca_file.empty() ? "/etc/ssl/certs" : nullptr,
                                    tls.cert_file.empty() ? nullptr : tls.cert_file.c_str(),
                                    tls.key_file.empty() ? nullptr : tls.key_file.c_str(), nullptr));
        }
        context_.accepting = true;
        context_.offline_id = 0;
        const int rc = mosquitto_connect_async(m, config_.mqtt_host.c_str(), config_.mqtt_port, 20);
        // A transient DNS/socket failure at boot must not prevent local recording.
        if (rc != MOSQ_ERR_ERRNO && rc != MOSQ_ERR_EAI) check(rc);
        check(mosquitto_loop_start(m));
        client_ = std::move(client);
    }

    bool publish(const StatusSnapshot& status) override {
        if (!client_ || !context_.connected) return false;
        const auto body = status_json(status);
        return body.size() <= INT_MAX &&
               mosquitto_publish(client_.get(), nullptr, "video/status", static_cast<int>(body.size()),
                                 body.data(), 1, false) == MOSQ_ERR_SUCCESS;
    }

    void stop() noexcept override {
        if (!client_) return;
        auto& ctx = context_;
        ctx.accepting = false;
        {
            std::unique_lock<std::mutex> lock(ctx.mutex);
            if (ctx.connected && mosquitto_publish(client_.get(), &ctx.offline_id, availability,
                                                   7, "offline", 1, true) == MOSQ_ERR_SUCCESS) {
                ctx.ack.wait_for(lock, std::chrono::milliseconds(500), [&ctx] {
                    return !ctx.connected || ctx.offline_id == 0;
                });
            }
        }
        const int rc = mosquitto_disconnect(client_.get());
        mosquitto_loop_stop(client_.get(), rc != MOSQ_ERR_SUCCESS);
        client_.reset();
        ctx.connected = false;
        ctx.enqueue = {};
    }
private:
    using Handle = std::unique_ptr<mosquitto, decltype(&mosquitto_destroy)>;
    NetworkConfig config_;
    std::string id_;
    CallbackContext context_;
    Handle client_{nullptr, mosquitto_destroy};
};
} // namespace

std::unique_ptr<IMqttClient> make_mqtt_client(const NetworkConfig& config,
                                              const std::string& collector_id) {
    return std::make_unique<MqttClient>(config, collector_id);
}
} // namespace sv
