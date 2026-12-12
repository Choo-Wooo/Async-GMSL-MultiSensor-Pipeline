#include "sv/bench_adapters.hpp"

namespace sv {
namespace {

class NullSink final : public ISegmentSink {
public:
    void write(WriteEvent) override {}
    void finish() override {}
    void abort() noexcept override {}
};

} // namespace

std::unique_ptr<ISegmentSink> make_null_sink() {
    return std::make_unique<NullSink>();
}

} // namespace sv
