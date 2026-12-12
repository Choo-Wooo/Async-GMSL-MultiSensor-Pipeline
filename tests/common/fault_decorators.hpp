#pragma once

// Test-only fault-injection decorators. Production binaries never carry fault flags; these
// wrap real or fake components inside test targets.
//
// Stalls are pluggable. sleep_stall() reproduces the benchmark behaviour (100 ms pause).
// Unit tests pass gate_stall() so a stall lasts exactly until the test opens the gate.

#include "sv/interfaces.hpp"
#include "test_support.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace sv::test {

using StallFn = std::function<void()>;

[[nodiscard]] inline StallFn sleep_stall(
    std::chrono::milliseconds duration = std::chrono::milliseconds(100)) {
    return [duration] { std::this_thread::sleep_for(duration); };
}

[[nodiscard]] inline StallFn gate_stall(std::shared_ptr<Gate> gate) {
    return [gate] { gate->pass(); };
}

// Stalls before every K-th encode() call (1-based: calls K, 2K, ...). K == 0 never stalls.
class SlowEncoder final : public sv::IEncoder {
public:
    SlowEncoder(std::unique_ptr<sv::IEncoder> inner, std::size_t every_k,
                StallFn stall = sleep_stall())
        : inner_(std::move(inner)), every_k_(every_k), stall_(std::move(stall)) {
        if (!inner_) throw std::invalid_argument("SlowEncoder needs an inner encoder");
    }

    std::vector<sv::AccessUnit> encode(sv::EncodeJob job) override {
        const std::uint64_t n = calls_.fetch_add(1) + 1;
        if (every_k_ != 0 && n % every_k_ == 0) {
            stalls_.fetch_add(1);
            if (stall_) stall_();
        }
        return inner_->encode(std::move(job));
    }
    std::vector<sv::AccessUnit> flush() override { return inner_->flush(); }

    [[nodiscard]] std::uint64_t stalls() const noexcept { return stalls_.load(); }

private:
    std::unique_ptr<sv::IEncoder> inner_;
    std::size_t every_k_;
    StallFn stall_;
    std::atomic<std::uint64_t> calls_{0}, stalls_{0};
};

// Stalls before every K-th write() and optionally before finish().
class SlowSegmentSink final : public sv::ISegmentSink {
public:
    SlowSegmentSink(std::unique_ptr<sv::ISegmentSink> inner, std::size_t every_k,
                    StallFn stall = sleep_stall(), bool stall_on_finish = false)
        : inner_(std::move(inner)), every_k_(every_k), stall_(std::move(stall)),
          stall_on_finish_(stall_on_finish) {
        if (!inner_) throw std::invalid_argument("SlowSegmentSink needs an inner sink");
    }

    void write(sv::WriteEvent event) override {
        const std::uint64_t n = writes_.fetch_add(1) + 1;
        if (every_k_ != 0 && n % every_k_ == 0) {
            stalls_.fetch_add(1);
            if (stall_) stall_();
        }
        inner_->write(std::move(event));
    }
    void finish() override {
        if (stall_on_finish_ && stall_) {
            stalls_.fetch_add(1);
            stall_();
        }
        inner_->finish();
    }
    void abort() noexcept override { inner_->abort(); }

    [[nodiscard]] std::uint64_t stalls() const noexcept { return stalls_.load(); }

private:
    std::unique_ptr<sv::ISegmentSink> inner_;
    std::size_t every_k_;
    StallFn stall_;
    bool stall_on_finish_;
    std::atomic<std::uint64_t> writes_{0}, stalls_{0};
};

struct InjectedSinkFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Where FailingSegmentSink injects its failure.
//   Write  : throws instead of forwarding the nth AccessUnit (payload write failure).
//   Flush  : throws instead of forwarding the nth SegmentDone (boundary flush failure; the
//            watermark never reaches the writer, so the segment can never be finalised).
//   Close  : throws instead of forwarding finish() (final flush/close failure).
//   Rename : before forwarding the nth SegmentDone, creates a regular file at
//            rename_blocker (normally <out>/run_<id>/segment_<NNN>) so that the inner
//            writer's real directory rename fails. The inner writer must raise the error.
enum class SinkFailPoint { Write, Flush, Close, Rename };

struct FailingSinkSpec {
    SinkFailPoint point{SinkFailPoint::Write};
    std::uint64_t nth{1}; // 1-based occurrence of the matching call
    std::filesystem::path rename_blocker{};
};

[[nodiscard]] inline const char* to_string(SinkFailPoint point) noexcept {
    switch (point) {
    case SinkFailPoint::Write: return "write";
    case SinkFailPoint::Flush: return "flush";
    case SinkFailPoint::Close: return "close";
    case SinkFailPoint::Rename: return "rename";
    }
    return "unknown";
}

class FailingSegmentSink final : public sv::ISegmentSink {
public:
    FailingSegmentSink(std::unique_ptr<sv::ISegmentSink> inner, FailingSinkSpec spec)
        : inner_(std::move(inner)), spec_(std::move(spec)) {
        if (!inner_) throw std::invalid_argument("FailingSegmentSink needs an inner sink");
        if (spec_.point == SinkFailPoint::Rename && spec_.rename_blocker.empty()) {
            throw std::invalid_argument("Rename injection needs a rename_blocker path");
        }
    }

    void write(sv::WriteEvent event) override {
        if (std::holds_alternative<sv::AccessUnit>(event)) {
            const std::uint64_t n = ++units_;
            if (spec_.point == SinkFailPoint::Write && n == spec_.nth) fail();
        }
        if (std::holds_alternative<sv::SegmentDone>(event)) {
            const std::uint64_t n = ++watermarks_;
            if (spec_.point == SinkFailPoint::Flush && n == spec_.nth) fail();
            if (spec_.point == SinkFailPoint::Rename && n == spec_.nth) block_rename();
        }
        inner_->write(std::move(event));
    }
    void finish() override {
        if (spec_.point == SinkFailPoint::Close) fail();
        inner_->finish();
    }
    void abort() noexcept override {
        aborted_.store(true);
        inner_->abort();
    }

    [[nodiscard]] bool triggered() const noexcept { return triggered_.load(); }
    [[nodiscard]] bool aborted() const noexcept { return aborted_.load(); }

private:
    [[noreturn]] void fail() {
        triggered_.store(true);
        throw InjectedSinkFailure(std::string("injected sink failure at ") +
                                  to_string(spec_.point));
    }
    void block_rename() {
        triggered_.store(true);
        std::filesystem::create_directories(spec_.rename_blocker.parent_path());
        std::ofstream blocker(spec_.rename_blocker, std::ios::binary | std::ios::trunc);
        blocker << "rename blocker\n";
    }

    std::unique_ptr<sv::ISegmentSink> inner_;
    FailingSinkSpec spec_;
    std::uint64_t units_{}, watermarks_{};
    std::atomic<bool> triggered_{false}, aborted_{false};
};

} // namespace sv::test
