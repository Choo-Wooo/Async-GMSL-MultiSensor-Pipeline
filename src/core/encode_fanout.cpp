#include "sv/encode_fanout.hpp"
#include "sv/spsc_ring_buffer.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <stdexcept>
#include <thread>
#include <utility>

namespace sv {

struct EncodeFanout::Spsc {
    // One owner per endpoint. Sequential consistency ensures either the owner
    // sees stopped or shutdown sees active and waits for the operation to end.
    struct Endpoint {
        std::atomic<bool> active{false}, stopped{false};

        bool enter() noexcept {
            active.store(true);
            if (!stopped.load()) return true;
            leave();
            return false;
        }
        void leave() noexcept { active.store(false, std::memory_order_release); }
        void stop() noexcept {
            stopped.store(true);
            while (active.load()) std::this_thread::yield();
        }
    };

    struct Channel {
        explicit Channel(std::size_t capacity) : ring(capacity) {}
        SpscRingBuffer<EncodeJob> ring;
        Endpoint consumer;
        std::atomic<bool> sleeping{false};
        std::mutex mutex;
        std::condition_variable ready;

        void signal() {
            if (sleeping.exchange(false)) {
                std::lock_guard<std::mutex> lock(mutex);
                ready.notify_one();
            }
        }
    };

    Spsc(std::size_t count, std::size_t capacity) : depth(capacity) {
        channels.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            channels.push_back(std::make_unique<Channel>(capacity));
    }

    bool push(std::vector<EncodeJob>& jobs) {
        if (!producer.enter()) return false;
        // Only this producer adds jobs, so a free slot stays free until publication.
        for (const auto& job : jobs) {
            if (channels[job.frame.info.channel]->ring.size_approx() >= depth) {
                producer.leave();
                return false;
            }
        }
        for (auto& job : jobs) {
            auto& channel = *channels[job.frame.info.channel];
            if (!channel.ring.try_push(std::move(job))) std::terminate();
            channel.signal();
        }
        producer.leave();
        return true;
    }

    std::optional<EncodeJob> pop(std::size_t index) {
        auto& channel = *channels.at(index);
        for (;;) {
            if (!channel.consumer.enter()) return std::nullopt;
            const bool draining = closed.load();
            auto job = channel.ring.try_pop();
            channel.consumer.leave();
            if (job || draining) return job;

            std::unique_lock<std::mutex> lock(channel.mutex);
            // Paired exchanges: observe an earlier publication on recheck,
            // or force a later signal to synchronize with the wait.
            channel.sleeping.exchange(true);
            channel.ready.wait(lock, [&] {
                return !channel.sleeping.load() || closed.load() || !channel.ring.empty();
            });
            channel.sleeping.exchange(false);
        }
    }

    void shutdown(bool discard) {
        producer.stop();
        closed.store(true);
        for (auto& channel : channels) {
            if (discard) {
                channel->consumer.stop();
                while (channel->ring.try_pop()) {}
            }
            channel->signal();
        }
    }

    const std::size_t depth;
    std::vector<std::unique_ptr<Channel>> channels;
    Endpoint producer;
    std::atomic<bool> closed{false};
};

EncodeFanout::EncodeFanout(std::size_t channels, std::size_t capacity, QueueMode mode, DropPolicy policy)
    : policy_(policy) {
    if (!channels || !capacity) throw std::invalid_argument("empty fanout");
    if (mode == QueueMode::LockFreeSpsc) {
        spsc_ = std::make_unique<Spsc>(channels, capacity);
        return;
    }
    rings_.resize(channels);
    for (auto& ring : rings_) ring.slots.resize(capacity);
}

EncodeFanout::~EncodeFanout() = default;

bool EncodeFanout::try_push(std::vector<EncodeJob> jobs) {
    static_assert(std::is_nothrow_move_constructible_v<EncodeJob>);
    const auto channels = spsc_ ? spsc_->channels.size() : rings_.size();
    if (jobs.empty() || (policy_ == DropPolicy::StrictAllChannels && jobs.size() != channels))
        return false;
    // Duplicate destinations would invalidate the one-slot capacity check.
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        const auto ch = jobs[i].frame.info.channel;
        if (ch >= channels || (i && jobs[i - 1].frame.info.channel >= ch)) return false;
    }
    if (spsc_) return spsc_->push(jobs);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) return false;
        for (const auto& job : jobs) {
            const auto& ring = rings_[job.frame.info.channel];
            if (ring.size == ring.slots.size()) return false;
        }
        for (auto& job : jobs) {
            auto& ring = rings_[job.frame.info.channel];
            ring.slots[(ring.head + ring.size) % ring.slots.size()].emplace(std::move(job));
            ++ring.size;
        }
    }
    ready_.notify_all();
    return true;
}

std::optional<EncodeJob> EncodeFanout::pop(std::size_t channel) {
    if (spsc_) return spsc_->pop(channel);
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
    if (spsc_) return std::min(spsc_->depth, spsc_->channels.at(channel)->ring.size_approx());
    std::lock_guard<std::mutex> lock(mutex_);
    return rings_.at(channel).size;
}

void EncodeFanout::close() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (spsc_) return spsc_->shutdown(false);
        closed_ = true;
    }
    ready_.notify_all();
}

void EncodeFanout::abort() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (spsc_) return spsc_->shutdown(true);
        closed_ = true;
        for (auto& ring : rings_) {
            for (auto& slot : ring.slots) slot.reset();
            ring.size = 0;
        }
    }
    ready_.notify_all();
}

} // namespace sv
