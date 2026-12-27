#pragma once

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace irc::core {

struct ChannelMember {
    std::string nick;
    bool isOp = false;
    bool isVoice = false;
    bool operator==(const ChannelMember &) const = default;
};

[[nodiscard]] std::string formatMember(const ChannelMember &member);

struct ChannelState {
    std::string name;
    std::string topic;
    std::string modes;
    std::vector<ChannelMember> members;
    bool operator==(const ChannelState &) const = default;
};

class Channel {
  public:
    explicit Channel(std::string name);

    [[nodiscard]] const std::string &name() const;
    void applyNames(std::string_view namesList, bool resetExisting);
    void addMember(std::string_view nick);
    bool removeMember(std::string_view nick);
    bool renameMember(std::string_view oldNick, std::string_view newNick);
    void setTopic(std::string_view topic);
    void applyModeChanges(std::string_view modeSpec, const std::vector<std::string> &args);
    [[nodiscard]] ChannelState snapshot() const;
    [[nodiscard]] std::vector<std::string> formattedNicks() const;

  private:
    void upsertNamesToken(std::string_view token);
    void applySingleMode(char mode, bool adding, const std::vector<std::string> &args,
                         std::size_t &argIndex);
    void applyMemberMode(char mode, bool adding, std::string_view targetNick);
    void updateFlagMode(char mode, bool adding);
    [[nodiscard]] std::string formatModes() const;

    std::string name_;
    std::string topic_;
    std::set<char> modes_;
    std::map<std::string, ChannelMember> members_;
};

}
