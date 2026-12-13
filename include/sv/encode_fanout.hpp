#pragma once

#include "sv/config.hpp"
#include "sv/frame.hpp"

#include <condition_variable>
#include <memory>
#include <mutex>

namespace sv {

class EncodeFanout {
public:
    // LockFreeSpsc requires one producer and one consumer per channel.
    EncodeFanout(std::size_t channels, std::size_t capacity, QueueMode mode = QueueMode::Mutex,
                 DropPolicy policy = DropPolicy::StrictAllChannels);
    ~EncodeFanout();
    // Jobs are in ascending channel order. PreserveAvailable permits gaps.
    // Failed admission never changes any ring.
    [[nodiscard]] bool try_push(std::vector<EncodeJob> jobs);
    [[nodiscard]] std::optional<EncodeJob> pop(std::size_t channel);
    [[nodiscard]] std::size_t queue_length(std::size_t channel) const;
    void close() noexcept;
    void abort() noexcept;
private:
    const DropPolicy policy_;
    struct Spsc;
    std::unique_ptr<Spsc> spsc_;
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
