#pragma once

#include "sv/interfaces.hpp"

namespace sv {

// One reporter lives across all sessions. HTTP is isolated on its own thread.
class StatusReporter {
public:
    StatusReporter(StatusBoard& board, IHttpClient& client, IClock& clock,
                   Nanoseconds interval = std::chrono::seconds(25));
    ~StatusReporter();
    StatusReporter(const StatusReporter&) = delete;
    StatusReporter& operator=(const StatusReporter&) = delete;
    void start();
    void stop() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sv
