#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace irc::core {

[[nodiscard]] bool containsNickMention(std::string_view text, std::string_view nick);

struct MentionAlert {
    std::string channel;
    std::chrono::steady_clock::time_point expiresAt{};
    bool operator==(const MentionAlert &) const = default;
};

class MentionTracker {
  public:
    static constexpr std::chrono::milliseconds defaultDuration{5000};

    explicit MentionTracker(std::chrono::milliseconds duration = defaultDuration);

    [[nodiscard]] bool record(std::string_view channel, std::chrono::steady_clock::time_point now);
    [[nodiscard]] std::optional<MentionAlert>
    activeAlert(std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::optional<std::string>
    activeChannel(std::chrono::steady_clock::time_point now) const;
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point>
    activeExpiresAt(std::chrono::steady_clock::time_point now) const;
    void expireIfNeeded(std::chrono::steady_clock::time_point now);
    void clear();

  private:
    std::chrono::milliseconds duration_;
    std::optional<MentionAlert> active_;
};

}
