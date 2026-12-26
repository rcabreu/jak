#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <irc/core/session.hpp>
#include <memory>
#include <string>

namespace irc::app {

struct ConnectConfig {
    std::string host;
    std::uint16_t port = 6667;
    irc::core::Identity identity;
};

enum class ConnectError {
    InvalidConfig,
    ConnectFailed,
};

class IrcClient {
  public:
    IrcClient();
    ~IrcClient();

    IrcClient(const IrcClient &) = delete;
    IrcClient &operator=(const IrcClient &) = delete;
    IrcClient(IrcClient &&) = delete;
    IrcClient &operator=(IrcClient &&) = delete;

    [[nodiscard]] std::expected<void, ConnectError> connect(ConnectConfig config);
    void disconnect();

    [[nodiscard]] irc::core::ConnectionState state() const;
    [[nodiscard]] bool waitForState(irc::core::ConnectionState target,
                                    std::chrono::milliseconds timeout) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
