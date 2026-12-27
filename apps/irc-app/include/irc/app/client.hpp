#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <irc/core/buffer.hpp>
#include <irc/core/channel.hpp>
#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/tui/view.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

    [[nodiscard]] std::expected<void, irc::core::CommandError> join(std::string_view channel);
    [[nodiscard]] std::expected<void, irc::core::CommandError> sendPrivmsg(std::string_view target,
                                                                           std::string_view text);
    [[nodiscard]] std::expected<void, irc::core::ActionError> executeInput(std::string_view input);

    [[nodiscard]] irc::core::ConnectionState state() const;
    [[nodiscard]] bool waitForState(irc::core::ConnectionState target,
                                    std::chrono::milliseconds timeout) const;
    [[nodiscard]] std::vector<std::string> channels() const;
    [[nodiscard]] std::optional<irc::core::ChannelState>
    channelState(std::string_view channel) const;
    [[nodiscard]] std::vector<irc::core::WindowInfo> windows() const;
    [[nodiscard]] irc::core::WindowInfo activeWindow() const;
    [[nodiscard]] irc::tui::ViewState viewState(std::string_view clockText,
                                                std::string_view inputText = "") const;
    [[nodiscard]] std::vector<irc::core::BufferEntry> bufferEntries(std::string_view target) const;
    [[nodiscard]] std::vector<std::string> bufferLines(std::string_view target) const;
    [[nodiscard]] bool waitForJoined(std::string_view channel,
                                     std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool waitForActiveTarget(std::string_view target,
                                           std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool waitForBufferCount(std::string_view target, std::size_t count,
                                          std::chrono::milliseconds timeout) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
