#pragma once

#include <thread>
#include <type_traits>
#include <utility>

namespace sv {

class JoiningThread {
public:
    JoiningThread() noexcept = default;
    template<class F, class... Args,
             std::enable_if_t<!std::is_same_v<std::decay_t<F>, JoiningThread>, int> = 0>
    explicit JoiningThread(F&& f, Args&&... args)
        : thread_(std::forward<F>(f), std::forward<Args>(args)...) {}
    JoiningThread(const JoiningThread&) = delete;
    JoiningThread& operator=(const JoiningThread&) = delete;
    JoiningThread(JoiningThread&&) noexcept = default;
    JoiningThread& operator=(JoiningThread&& other) noexcept {
        if (this != &other) {
            join();
            thread_ = std::move(other.thread_);
        }
        return *this;
    }
    ~JoiningThread() { join(); }
    [[nodiscard]] bool joinable() const noexcept { return thread_.joinable(); }
    void join() { if (joinable()) thread_.join(); }
private:
    std::thread thread_;
};

} // namespace sv
