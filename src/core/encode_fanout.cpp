#include "sv/encode_fanout.hpp"

#include <stdexcept>
#include <utility>

namespace sv {

EncodeFanout::EncodeFanout(std::size_t channels, std::size_t capacity) : rings_(channels) {
    if (!channels || !capacity) throw std::invalid_argument("empty fanout");
    for (auto& ring : rings_) ring.slots.resize(capacity);
}

bool EncodeFanout::try_push(std::vector<EncodeJob> jobs) {
    static_assert(std::is_nothrow_move_constructible_v<EncodeJob>);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_ || jobs.size() != rings_.size()) return false;
        for (const auto& ring : rings_) {
            if (ring.size == ring.slots.size()) return false;
        }
        for (std::size_t i = 0; i < rings_.size(); ++i) {
            auto& ring = rings_[i];
            ring.slots[(ring.head + ring.size) % ring.slots.size()].emplace(std::move(jobs[i]));
            ++ring.size;
        }
    }
    ready_.notify_all();
    return true;
}

std::optional<EncodeJob> EncodeFanout::pop(std::size_t channel) {
    std::unique_lock<std::mutex> lock(mutex_);
    auto& ring = rings_.at(channel);
    ready_.wait(lock, [this, &ring] { return closed_ || ring.size; });
    if (!ring.size) return std::nullopt;
    auto job = std::move(ring.slots[ring.head]);
    ring.slots[ring.head].reset();
    ring.head = (ring.head + 1) % ring.slots.size();
    --ring.size;
    return job;
}

std::size_t EncodeFanout::queue_length(std::size_t channel) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return rings_.at(channel).size;
}

void EncodeFanout::close() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    ready_.notify_all();
}

void EncodeFanout::abort() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
        for (auto& ring : rings_) {
            for (auto& slot : ring.slots) slot.reset();
            ring.size = 0;
        }
    }
    ready_.notify_all();
}

} // namespace sv
