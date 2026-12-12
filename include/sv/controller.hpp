#pragma once

#include "sv/session.hpp"

namespace sv {

// Owner thread calls start/stop/poll. Callbacks enqueue commands via submit only.
class Controller {
public:
    Controller(Config config, ResourceFactory factory, IClock& clock, StatusBoard& board);
    ~Controller();
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;
    // Owner-thread notification after each transition, outside the board lock.
    void on_transition(std::function<void()> notify);
    void start();
    void stop();
    [[nodiscard]] bool submit(Command command);
    void poll();
    [[nodiscard]] CollectorState state() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sv
