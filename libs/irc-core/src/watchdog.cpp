#include <irc/core/watchdog.hpp>

#include <optional>
#include <string>

namespace irc::core {

ConnectionWatchdog::ConnectionWatchdog(KeepaliveConfig config) : config_(config) {}

const KeepaliveConfig &ConnectionWatchdog::config() const { return config_; }

bool ConnectionWatchdog::active() const { return active_; }

std::optional<std::chrono::steady_clock::time_point> ConnectionWatchdog::nextDeadline() const {
    if (!active_) {
        return std::nullopt;
    }
    return deadline_;
}

void ConnectionWatchdog::start(std::chrono::steady_clock::time_point now) {
    if (!config_.enabled()) {
        active_ = false;
        awaitingPong_ = false;
        return;
    }
    active_ = true;
    awaitingPong_ = false;
    deadline_ = now + config_.pingInterval;
}

void ConnectionWatchdog::onActivity(std::chrono::steady_clock::time_point now) {
    if (!active_) {
        return;
    }
    awaitingPong_ = false;
    deadline_ = now + config_.pingInterval;
}

WatchdogDecision ConnectionWatchdog::poll(std::chrono::steady_clock::time_point now) {
    if (!active_) {
        return WatchdogDecision{WatchdogAction::None, {}, std::nullopt};
    }
    if (now < deadline_) {
        return WatchdogDecision{WatchdogAction::None, {}, deadline_};
    }
    if (!awaitingPong_) {
        awaitingPong_ = true;
        ++pingCounter_;
        deadline_ = now + config_.pongTimeout;
        return WatchdogDecision{WatchdogAction::SendPing,
                                "jak-keepalive-" + std::to_string(pingCounter_), deadline_};
    }
    active_ = false;
    awaitingPong_ = false;
    return WatchdogDecision{WatchdogAction::TimedOut, {}, std::nullopt};
}

void ConnectionWatchdog::stop() {
    active_ = false;
    awaitingPong_ = false;
}

}
