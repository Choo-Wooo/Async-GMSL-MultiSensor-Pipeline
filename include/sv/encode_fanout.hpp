#pragma once

#include "sv/frame.hpp"

#include <condition_variable>
#include <mutex>

namespace sv {

class EncodeFanout {
public:
    EncodeFanout(std::size_t channels, std::size_t capacity);
    // Jobs are indexed by channel. Failed admission never changes any ring.
    [[nodiscard]] bool try_push(std::vector<EncodeJob> jobs);
    [[nodiscard]] std::optional<EncodeJob> pop(std::size_t channel);
    [[nodiscard]] std::size_t queue_length(std::size_t channel) const;
    void close() noexcept;
    void abort() noexcept;
private:
    struct Ring {
        std::vector<std::optional<EncodeJob>> slots{};
        std::size_t head{}, size{};
    };
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::vector<Ring> rings_;
    bool closed_{false};
};

} // namespace sv
