#include <irc/core/mention.hpp>

#include <cstddef>
#include <string>
#include <string_view>

namespace irc::core {
namespace {

constexpr std::string_view nickSpecialChars = "[]\\`_^{|}-";

char asciiLower(char character) {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character - 'A' + 'a');
    }
    return character;
}

bool isNickChar(char character) {
    if ((character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
        (character >= '0' && character <= '9')) {
        return true;
    }
    return nickSpecialChars.find(character) != std::string_view::npos;
}

bool matchesAtIgnoreCase(std::string_view text, std::size_t pos, std::string_view nick) {
    for (std::size_t index = 0; index < nick.size(); ++index) {
        if (asciiLower(text[pos + index]) != asciiLower(nick[index])) {
            return false;
        }
    }
    return true;
}

bool hasNickBoundary(std::string_view text, std::size_t pos, std::size_t length) {
    const bool startOk = pos == 0 || !isNickChar(text[pos - 1]);
    const std::size_t endPos = pos + length;
    const bool endOk = endPos == text.size() || !isNickChar(text[endPos]);
    return startOk && endOk;
}

}

bool containsNickMention(std::string_view text, std::string_view nick) {
    if (nick.empty() || text.size() < nick.size()) {
        return false;
    }
    const std::size_t limit = text.size() - nick.size();
    for (std::size_t pos = 0; pos <= limit; ++pos) {
        if (hasNickBoundary(text, pos, nick.size()) && matchesAtIgnoreCase(text, pos, nick)) {
            return true;
        }
    }
    return false;
}

MentionTracker::MentionTracker(std::chrono::milliseconds duration) : duration_(duration) {}

bool MentionTracker::record(std::string_view channel, std::chrono::steady_clock::time_point now) {
    if (channel.empty() || duration_ <= std::chrono::milliseconds::zero()) {
        return false;
    }
    if (active_.has_value() && now < active_->expiresAt) {
        return false;
    }
    active_ = MentionAlert{std::string(channel), now + duration_};
    return true;
}

std::optional<MentionAlert>
MentionTracker::activeAlert(std::chrono::steady_clock::time_point now) const {
    if (active_.has_value() && now < active_->expiresAt) {
        return active_;
    }
    return std::nullopt;
}

std::optional<std::string>
MentionTracker::activeChannel(std::chrono::steady_clock::time_point now) const {
    if (const auto alert = activeAlert(now)) {
        return alert->channel;
    }
    return std::nullopt;
}

std::optional<std::chrono::steady_clock::time_point>
MentionTracker::activeExpiresAt(std::chrono::steady_clock::time_point now) const {
    if (const auto alert = activeAlert(now)) {
        return alert->expiresAt;
    }
    return std::nullopt;
}

void MentionTracker::expireIfNeeded(std::chrono::steady_clock::time_point now) {
    if (active_.has_value() && now >= active_->expiresAt) {
        active_.reset();
    }
}

void MentionTracker::clear() { active_.reset(); }

}
