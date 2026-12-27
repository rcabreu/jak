#include <irc/core/channel.hpp>
#include <irc/core/session.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace irc::core {

namespace {

int memberRank(const ChannelMember &member) {
    if (member.isOp) {
        return 0;
    }
    if (member.isVoice) {
        return 1;
    }
    return 2;
}

bool compareMembers(const ChannelMember &lhs, const ChannelMember &rhs) {
    const int leftRank = memberRank(lhs);
    const int rightRank = memberRank(rhs);
    if (leftRank != rightRank) {
        return leftRank < rightRank;
    }
    const std::string leftLower = toAsciiLower(lhs.nick);
    const std::string rightLower = toAsciiLower(rhs.nick);
    return std::tie(leftLower, lhs.nick) < std::tie(rightLower, rhs.nick);
}

ChannelMember parseNamesToken(std::string_view token) {
    ChannelMember member;
    while (!token.empty() && (token.front() == '@' || token.front() == '+')) {
        if (token.front() == '@') {
            member.isOp = true;
        } else {
            member.isVoice = true;
        }
        token.remove_prefix(1);
    }
    member.nick = std::string(token);
    return member;
}

bool isChannelFlagMode(char mode) {
    constexpr std::string_view flagModes = "imnpstkl";
    return flagModes.find(mode) != std::string_view::npos;
}

bool consumesModeArg(char mode, bool adding) {
    constexpr std::string_view alwaysArgModes = "ovbk";
    if (alwaysArgModes.find(mode) != std::string_view::npos) {
        return true;
    }
    return mode == 'l' && adding;
}

std::optional<std::string_view> takeModeArg(const std::vector<std::string> &args,
                                            std::size_t &argIndex) {
    if (argIndex >= args.size()) {
        return std::nullopt;
    }
    return std::string_view(args[argIndex++]);
}

}

std::string formatMember(const ChannelMember &member) {
    if (member.isOp) {
        return "@" + member.nick;
    }
    if (member.isVoice) {
        return "+" + member.nick;
    }
    return member.nick;
}

Channel::Channel(std::string name) : name_(std::move(name)) {}

const std::string &Channel::name() const { return name_; }

void Channel::applyNames(std::string_view namesList, bool resetExisting) {
    if (resetExisting) {
        members_.clear();
    }
    std::size_t pos = 0;
    while (pos < namesList.size()) {
        const std::size_t start = namesList.find_first_not_of(' ', pos);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = namesList.find(' ', start);
        const std::string_view token = end == std::string_view::npos
                                           ? namesList.substr(start)
                                           : namesList.substr(start, end - start);
        upsertNamesToken(token);
        pos = end == std::string_view::npos ? namesList.size() : end + 1;
    }
}

void Channel::upsertNamesToken(std::string_view token) {
    ChannelMember member = parseNamesToken(token);
    if (!member.nick.empty()) {
        members_[toAsciiLower(member.nick)] = std::move(member);
    }
}

void Channel::addMember(std::string_view nick) {
    if (nick.empty()) {
        return;
    }
    const std::string key = toAsciiLower(nick);
    auto [it, inserted] = members_.try_emplace(key, ChannelMember{std::string(nick), false, false});
    if (!inserted) {
        it->second.nick = std::string(nick);
    }
}

bool Channel::removeMember(std::string_view nick) { return members_.erase(toAsciiLower(nick)) > 0; }

bool Channel::renameMember(std::string_view oldNick, std::string_view newNick) {
    if (newNick.empty()) {
        return false;
    }
    const auto found = members_.find(toAsciiLower(oldNick));
    if (found == members_.end()) {
        return false;
    }
    ChannelMember updated = std::move(found->second);
    updated.nick = std::string(newNick);
    members_.erase(found);
    members_[toAsciiLower(newNick)] = std::move(updated);
    return true;
}

void Channel::setTopic(std::string_view topic) { topic_ = std::string(topic); }

void Channel::applyModeChanges(std::string_view modeSpec, const std::vector<std::string> &args) {
    bool adding = true;
    std::size_t argIndex = 0;
    for (char mode : modeSpec) {
        if (mode == '+') {
            adding = true;
        } else if (mode == '-') {
            adding = false;
        } else {
            applySingleMode(mode, adding, args, argIndex);
        }
    }
}

ChannelState Channel::snapshot() const {
    std::vector<ChannelMember> sorted;
    sorted.reserve(members_.size());
    for (const auto &[key, member] : members_) {
        sorted.push_back(member);
    }
    std::ranges::sort(sorted, compareMembers);
    return ChannelState{name_, topic_, formatModes(), std::move(sorted)};
}

std::vector<std::string> Channel::formattedNicks() const {
    const ChannelState current = snapshot();
    std::vector<std::string> result;
    result.reserve(current.members.size());
    for (const auto &member : current.members) {
        result.push_back(formatMember(member));
    }
    return result;
}

void Channel::applySingleMode(char mode, bool adding, const std::vector<std::string> &args,
                              std::size_t &argIndex) {
    std::optional<std::string_view> arg;
    if (consumesModeArg(mode, adding)) {
        arg = takeModeArg(args, argIndex);
    }
    if (mode == 'o' || mode == 'v') {
        if (arg.has_value()) {
            applyMemberMode(mode, adding, *arg);
        }
        return;
    }
    if (isChannelFlagMode(mode)) {
        updateFlagMode(mode, adding);
    }
}

void Channel::applyMemberMode(char mode, bool adding, std::string_view targetNick) {
    const auto found = members_.find(toAsciiLower(targetNick));
    if (found == members_.end()) {
        return;
    }
    if (mode == 'o') {
        found->second.isOp = adding;
    } else {
        found->second.isVoice = adding;
    }
}

void Channel::updateFlagMode(char mode, bool adding) {
    if (adding) {
        modes_.insert(mode);
    } else {
        modes_.erase(mode);
    }
}

std::string Channel::formatModes() const {
    if (modes_.empty()) {
        return {};
    }
    std::string formatted = "+";
    formatted.reserve(1 + modes_.size());
    for (char mode : modes_) {
        formatted.push_back(mode);
    }
    return formatted;
}

}
