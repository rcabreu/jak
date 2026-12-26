#pragma once

#include <expected>
#include <irc/core/buffer.hpp>
#include <irc/proto/message.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace irc::core {

enum class ConnectionState {
    Disconnected,
    Connecting,
    Registering,
    Registered,
};

enum class CommandError {
    NotRegistered,
    InvalidChannel,
    InvalidTarget,
    InvalidText,
};

struct Identity {
    std::string nick;
    std::string user;
    std::string realName;
    bool operator==(const Identity &) const = default;
};

[[nodiscard]] std::string toAsciiLower(std::string_view value);

class Session {
  public:
    explicit Session(Identity identity);

    [[nodiscard]] ConnectionState state() const;
    [[nodiscard]] const Identity &identity() const;
    [[nodiscard]] const std::string &serverName() const;
    [[nodiscard]] bool isJoined(std::string_view channel) const;
    [[nodiscard]] std::vector<std::string> channels() const;
    [[nodiscard]] const TextBuffer *buffer(std::string_view target) const;
    [[nodiscard]] const std::map<std::string, TextBuffer> &buffers() const;

    [[nodiscard]] std::vector<irc::proto::Message> onConnected();
    [[nodiscard]] std::vector<irc::proto::Message> onMessage(const irc::proto::Message &message);
    void onDisconnected();

    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    join(std::string_view channel) const;
    [[nodiscard]] std::expected<irc::proto::Message, CommandError>
    sendPrivmsg(std::string_view target, std::string_view text);

  private:
    void handleSessionEvent(const irc::proto::Message &message);
    void handleWelcome(const irc::proto::Message &message);
    void applyWelcomeParams(const std::vector<std::string> &params);
    void handleJoin(const irc::proto::Message &message);
    void handlePrivmsg(const irc::proto::Message &message);
    void recordJoinedChannel(const std::string &channel);
    void appendToBuffer(std::string_view target, BufferEntry entry);
    [[nodiscard]] std::string_view
    resolvePrivmsgTarget(std::string_view target,
                         const std::optional<irc::proto::Prefix> &prefix) const;

    Identity identity_;
    ConnectionState state_ = ConnectionState::Disconnected;
    std::string serverName_;
    std::vector<std::string> joinedChannels_;
    std::map<std::string, TextBuffer> buffers_;
};

}
