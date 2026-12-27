#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <irc/proto/message.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace jak::test {

struct SendLine {
    std::string line;
};

struct SendRaw {
    std::string bytes;
};

struct ExpectCommand {
    std::string command;
};

struct CloseConnection {};

using ScriptStep = std::variant<SendLine, SendRaw, ExpectCommand, CloseConnection>;

struct FakeServerOptions {
    bool enableTls = false;
    std::string commonName = "localhost";
};

class FakeIrcServer {
  public:
    explicit FakeIrcServer(std::vector<ScriptStep> script = {});
    FakeIrcServer(std::vector<ScriptStep> script, FakeServerOptions options);
    ~FakeIrcServer();

    FakeIrcServer(const FakeIrcServer &) = delete;
    FakeIrcServer &operator=(const FakeIrcServer &) = delete;
    FakeIrcServer(FakeIrcServer &&) = delete;
    FakeIrcServer &operator=(FakeIrcServer &&) = delete;

    [[nodiscard]] std::string host() const;
    [[nodiscard]] std::uint16_t port() const;
    [[nodiscard]] std::string certPem() const;

    void sendLine(std::string_view line);

    [[nodiscard]] std::vector<std::string> receivedLines() const;
    [[nodiscard]] std::vector<irc::proto::Message> receivedMessages() const;

    [[nodiscard]] bool waitForConnected(std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool waitForReceivedCount(std::size_t count,
                                            std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool waitForScriptDone(std::chrono::milliseconds timeout) const;

    void stop();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
