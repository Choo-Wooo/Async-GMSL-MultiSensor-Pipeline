#pragma once

#include <type_traits>
#include <utility>

namespace sv {

template<class F>
class ScopeExit {
public:
    explicit ScopeExit(F action) : action_(std::move(action)) {}
    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ScopeExit(ScopeExit&& other) noexcept(std::is_nothrow_move_constructible_v<F>)
        : action_(std::move(other.action_)), active_(std::exchange(other.active_, false)) {}
    ~ScopeExit() noexcept { if (active_) action_(); }
    void dismiss() noexcept { active_ = false; }
private:
    F action_;
    bool active_{true};
};

} // namespace sv
