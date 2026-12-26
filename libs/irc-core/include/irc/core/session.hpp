#pragma once

#include <irc/proto/message.hpp>
#include <string>
#include <vector>

namespace irc::core {

enum class ConnectionState {
    Disconnected,
    Connecting,
    Registering,
    Registered,
};

struct Identity {
    std::string nick;
    std::string user;
    std::string realName;
    bool operator==(const Identity &) const = default;
};

class Session {
  public:
    explicit Session(Identity identity);

    [[nodiscard]] ConnectionState state() const;
    [[nodiscard]] const Identity &identity() const;
    [[nodiscard]] const std::string &serverName() const;

    [[nodiscard]] std::vector<irc::proto::Message> onConnected();
    [[nodiscard]] std::vector<irc::proto::Message> onMessage(const irc::proto::Message &message);
    void onDisconnected();

  private:
    void handleWelcome(const irc::proto::Message &message);

    Identity identity_;
    ConnectionState state_ = ConnectionState::Disconnected;
    std::string serverName_;
};

}
