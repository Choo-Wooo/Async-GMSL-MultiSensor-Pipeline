#include "sv/controller.hpp"
#include "sv/bounded_queue.hpp"

#include <atomic>
#include <exception>
#include <unordered_map>
#include <utility>

namespace sv {
namespace {
std::string new_id(std::uint64_t boot) {
    static std::atomic<std::uint64_t> serial{};
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    return std::to_string(boot) + "-" + std::to_string(stamp) + "-" + std::to_string(++serial);
}
}

struct Controller::Impl {
    Config config;
    ResourceFactory factory;
    IClock& clock;
    StatusBoard& board;
    BoundedQueue<Command> commands{256};
    std::unordered_map<std::string, Command> seen;
    CollectorState state{CollectorState::Idle};
    std::unique_ptr<Session> session;
    std::function<void()> notify;
    bool cancelled{};

    Impl(Config cfg, ResourceFactory make, IClock& timer, StatusBoard& status)
        : config(std::move(cfg)), factory(std::move(make)), clock(timer), board(status) {}

    void announce() noexcept {
        try {
            if (notify) notify();
        } catch (...) {
            // An unavailable transport must never interrupt a drain or restart.
        }
    }

    void transition(CollectorState next) {
        state = next;
        board.update([next](StatusSnapshot& s) {
            s.state = next;
            if (next != CollectorState::Running) s.sync_status.locked = false;
        });
        announce();
    }

    void fail() {
        session.reset();
        std::string message{"unknown session failure"};
        try {
            throw;
        } catch (const std::exception& e) {
            message = e.what();
        } catch (...) {}
        state = CollectorState::Failed;
        board.update([&message](StatusSnapshot& s) {
            s.state = CollectorState::Failed;
            s.last_error = message;
            s.sync_status.locked = false;
        });
        announce();
    }

    void start() {
        if (state != CollectorState::Idle && state != CollectorState::Failed) return;
        cancelled = false;
        state = CollectorState::Starting;
        board.update([](StatusSnapshot& s) {
            s.state = CollectorState::Starting;
            s.run_id = new_id(s.boot_seq);
            s.last_error.reset();
            s.channel_status.clear();
            s.saved_files.clear();
            s.total_files = 0;
            s.sync_status = {};
            s.sensor_status = {};
        });
        announce();
        try {
            auto resources = factory(config);
            if (!cancelled) {
                session = std::make_unique<Session>(config, board.snapshot().run_id,
                                                    std::move(resources), clock, board);
                session->start();
            }
            if (cancelled) stop();
            else transition(CollectorState::Running);
        } catch (...) {
            fail();
        }
    }

    void stop() {
        if (state == CollectorState::Idle) return;
        if (state == CollectorState::Starting) {
            cancelled = true;
            transition(CollectorState::Stopping);
            if (session) session->request_stop();
            return;
        }
        if (session) {
            transition(CollectorState::Stopping);
            session->request_stop();
            try {
                session->join();
                session.reset();
            } catch (...) {
                fail();
                return;
            }
        }
        transition(CollectorState::Idle);
    }

    std::string execute(const Command& command) {
        if (command.target_collector_id && *command.target_collector_id != board.snapshot().collector_id) {
            return "ignored_target_collector";
        }
        if (!command.target_collector_id && config.network.require_target_collector_id) {
            return "rejected_missing_target_collector";
        }
        const auto entry = seen.emplace(command.command_id, command);
        const auto& first = entry.first->second;
        if (!entry.second) {
            return first.action == command.action && first.target_boot_seq == command.target_boot_seq &&
                   first.target_collector_id == command.target_collector_id ? "duplicate" : "conflict";
        }
        if (command.target_boot_seq && *command.target_boot_seq != board.snapshot().boot_seq) {
            return "boot_mismatch";
        }
        if (command.action == Action::Start) start();
        else stop();
        return state == CollectorState::Failed ? "failed" : "ok";
    }

    void process(const Command& command) {
        const auto result = execute(command);
        board.update([&command, &result](StatusSnapshot& s) {
            s.last_command_id = command.command_id;
            s.last_command_result = result;
        });
    }
};

Controller::Controller(Config config, ResourceFactory factory, IClock& clock, StatusBoard& board)
    : impl_(std::make_unique<Impl>(std::move(config), std::move(factory), clock, board)) {}

Controller::~Controller() {
    impl_->commands.close();
    impl_->notify = {};
    if (impl_->session) stop();
}

void Controller::on_transition(std::function<void()> notify) { impl_->notify = std::move(notify); }
void Controller::start() { impl_->start(); }
void Controller::stop() { impl_->stop(); }
CollectorState Controller::state() const { return impl_->state; }

bool Controller::submit(Command command) {
    return impl_->config.network.remote_control_enabled && !command.command_id.empty() &&
           impl_->commands.try_push(std::move(command));
}

void Controller::poll() {
    if (impl_->session && impl_->session->finished()) stop();
    const auto pending = impl_->commands.size();
    for (std::size_t i = 0; i < pending; ++i) {
        if (auto command = impl_->commands.try_pop()) impl_->process(*command);
    }
}

} // namespace sv
