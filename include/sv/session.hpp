#pragma once

#include "sv/segment_writer.hpp"

namespace sv {

using SinkFactory = std::function<std::unique_ptr<ISegmentSink>(const Config&, RunInfo,
                                                               CommitHandler)>;
struct SessionResources {
    std::vector<std::unique_ptr<IVideoSource>> sources{};
    std::vector<std::unique_ptr<IEncoder>> encoders{};
    std::unique_ptr<ISensorSource> sensor{};
    // Empty selects SegmentWriter.
    SinkFactory sink_factory{};
};
using ResourceFactory = std::function<SessionResources(const Config&)>;

// Single use. The owner keeps clock and board alive through join().
class Session {
public:
    Session(Config config, std::string run_id, SessionResources resources,
            IClock& clock, StatusBoard& board);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    void start();
    void request_stop() noexcept;
    void abort_all_noexcept() noexcept;
    [[nodiscard]] bool finished() const noexcept;
    // Joins all stages and rethrows a stage failure on the owner thread.
    void join();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sv
