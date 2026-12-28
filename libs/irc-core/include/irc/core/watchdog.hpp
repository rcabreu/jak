#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace irc::core {

struct KeepaliveConfig {
    static constexpr std::chrono::milliseconds defaultPingInterval{60000};
    static constexpr std::chrono::milliseconds defaultPongTimeout{30000};

    std::chrono::milliseconds pingInterval = defaultPingInterval;
    std::chrono::milliseconds pongTimeout = defaultPongTimeout;

    [[nodiscard]] constexpr bool enabled() const {
        return pingInterval > std::chrono::milliseconds::zero() &&
               pongTimeout > std::chrono::milliseconds::zero();
    }

    [[nodiscard]] constexpr bool valid() const {
        const bool bothZero = pingInterval == std::chrono::milliseconds::zero() &&
                              pongTimeout == std::chrono::milliseconds::zero();
        return bothZero || enabled();
    }

    bool operator==(const KeepaliveConfig &) const = default;
};

enum class WatchdogAction {
    None,
    SendPing,
    TimedOut,
};

struct WatchdogDecision {
    WatchdogAction action = WatchdogAction::None;
    std::string token{};
    std::optional<std::chrono::steady_clock::time_point> nextDeadline{};
    bool operator==(const WatchdogDecision &) const = default;
};

class ConnectionWatchdog {
  public:
    explicit ConnectionWatchdog(KeepaliveConfig config = {});

    [[nodiscard]] const KeepaliveConfig &config() const;
    [[nodiscard]] bool active() const;
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> nextDeadline() const;

    void start(std::chrono::steady_clock::time_point now);
    void onActivity(std::chrono::steady_clock::time_point now);
    [[nodiscard]] WatchdogDecision poll(std::chrono::steady_clock::time_point now);
    void stop();

  private:
    KeepaliveConfig config_;
    bool active_ = false;
    bool awaitingPong_ = false;
    std::uint64_t pingCounter_ = 0;
    std::chrono::steady_clock::time_point deadline_{};
};

}
