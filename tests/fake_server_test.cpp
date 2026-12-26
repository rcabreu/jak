#include <catch2/catch_test_macros.hpp>

#include <asio.hpp>
#include <chrono>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include <fake_irc_server.hpp>

using jak::test::CloseConnection;
using jak::test::ExpectCommand;
using jak::test::FakeIrcServer;
using jak::test::ScriptStep;
using jak::test::SendLine;
using jak::test::SendRaw;

namespace {

using namespace std::chrono_literals;

enum class ReadStatus {
    TimedOut,
    Eof,
    Error,
};

class TestTcpClient {
  public:
    TestTcpClient(std::string_view host, std::uint16_t port) : socket_(io_) {
        const auto addr = asio::ip::make_address(std::string(host));
        socket_.connect(asio::ip::tcp::endpoint(addr, port));
    }

    void writeAll(std::string_view bytes) {
        asio::write(socket_, asio::buffer(bytes.data(), bytes.size()));
    }

    std::expected<std::string, ReadStatus> readLine(std::chrono::milliseconds timeout) {
        io_.restart();
        asio::steady_timer timer(io_, timeout);
        bool timedOut = false;
        asio::error_code readEc;
        std::size_t bytesRead = 0;

        timer.async_wait([&](const asio::error_code &ec) {
            if (!ec) {
                timedOut = true;
                asio::error_code ignore;
                socket_.cancel(ignore);
            }
        });

        asio::async_read_until(socket_, buffer_, "\r\n",
                               [&](const asio::error_code &ec, std::size_t n) {
                                   readEc = ec;
                                   bytesRead = n;
                                   timer.cancel();
                               });

        io_.run();

        if (timedOut) {
            return std::unexpected(ReadStatus::TimedOut);
        }
        if (readEc == asio::error::eof) {
            return std::unexpected(ReadStatus::Eof);
        }
        if (readEc) {
            return std::unexpected(ReadStatus::Error);
        }

        const auto data = asio::buffers_begin(buffer_.data());
        std::string line(data, data + static_cast<std::ptrdiff_t>(bytesRead));
        buffer_.consume(bytesRead);
        return line;
    }

    ReadStatus waitForEof(std::chrono::milliseconds timeout) {
        io_.restart();
        asio::steady_timer timer(io_, timeout);
        bool timedOut = false;
        asio::error_code readEc;
        char sink = '\0';

        timer.async_wait([&](const asio::error_code &ec) {
            if (!ec) {
                timedOut = true;
                asio::error_code ignore;
                socket_.cancel(ignore);
            }
        });

        asio::async_read(socket_, asio::buffer(&sink, 1),
                         [&](const asio::error_code &ec, std::size_t) {
                             readEc = ec;
                             timer.cancel();
                         });

        io_.run();

        if (timedOut) {
            return ReadStatus::TimedOut;
        }
        if (readEc == asio::error::eof) {
            return ReadStatus::Eof;
        }
        return ReadStatus::Error;
    }

    void close() {
        asio::error_code ignore;
        socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ignore);
        socket_.close(ignore);
    }

  private:
    asio::io_context io_;
    asio::ip::tcp::socket socket_;
    asio::streambuf buffer_;
};

}

TEST_CASE("FakeIrcServer binds distinct ephemeral loopback ports", "[fake-server]") {
    FakeIrcServer first;
    FakeIrcServer second;

    REQUIRE(first.host() == "127.0.0.1");
    REQUIRE(second.host() == "127.0.0.1");
    REQUIRE(first.port() > 0);
    REQUIRE(second.port() > 0);
    REQUIRE(first.port() != second.port());
}

TEST_CASE("FakeIrcServer runs scripted handshake and records client messages", "[fake-server]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},   ExpectCommand{"USER"}, SendLine{":fake.irc 001 alice :Welcome"},
        SendLine{"PING :tok-1"}, ExpectCommand{"PONG"},
    };
    FakeIrcServer server(std::move(script));
    TestTcpClient client(server.host(), server.port());

    client.writeAll(/*bytes=*/"nick alice\r\n");
    client.writeAll(/*bytes=*/"USER alice 0 * :Alice\r\n");

    const auto welcome = client.readLine(/*timeout=*/2000ms);
    REQUIRE(welcome.has_value());
    REQUIRE(*welcome == ":fake.irc 001 alice :Welcome\r\n");

    const auto ping = client.readLine(/*timeout=*/2000ms);
    REQUIRE(ping.has_value());
    REQUIRE(*ping == "PING :tok-1\r\n");

    client.writeAll(/*bytes=*/"PONG :tok-1\r\n");

    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
    REQUIRE(server.waitForReceivedCount(/*count=*/3, /*timeout=*/2000ms));

    const auto lines = server.receivedLines();
    REQUIRE(lines.size() == 3);
    REQUIRE(lines[0] == "nick alice");
    REQUIRE(lines[1] == "USER alice 0 * :Alice");
    REQUIRE(lines[2] == "PONG :tok-1");

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 3);
    REQUIRE(messages[0].command == "NICK");
    REQUIRE(messages[0].params == std::vector<std::string>{"alice"});
    REQUIRE(messages[1].command == "USER");
    REQUIRE(messages[2].command == "PONG");
    REQUIRE(messages[2].params == std::vector<std::string>{"tok-1"});
}

TEST_CASE("FakeIrcServer SendRaw delivers fragmented bytes verbatim", "[fake-server]") {
    std::vector<ScriptStep> script = {
        SendRaw{":fake.irc 001 "},
        SendRaw{"bob :Hi\r\n"},
    };
    FakeIrcServer server(std::move(script));
    TestTcpClient client(server.host(), server.port());

    const auto line = client.readLine(/*timeout=*/2000ms);
    REQUIRE(line.has_value());
    REQUIRE(*line == ":fake.irc 001 bob :Hi\r\n");
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
}

TEST_CASE("FakeIrcServer frames split and coalesced client TCP writes", "[fake-server]") {
    FakeIrcServer server;
    TestTcpClient client(server.host(), server.port());
    REQUIRE(server.waitForConnected(/*timeout=*/2000ms));

    client.writeAll(/*bytes=*/"PI");
    client.writeAll(/*bytes=*/"NG :abc\r\n");
    client.writeAll(/*bytes=*/"NICK a\r\nUSER a 0 * :a\r\n");

    REQUIRE(server.waitForReceivedCount(/*count=*/3, /*timeout=*/2000ms));

    const auto lines = server.receivedLines();
    REQUIRE(lines == std::vector<std::string>{
                         "PING :abc",
                         "NICK a",
                         "USER a 0 * :a",
                     });

    const auto messages = server.receivedMessages();
    REQUIRE(messages.size() == 3);
    REQUIRE(messages[0].command == "PING");
    REQUIRE(messages[0].params == std::vector<std::string>{"abc"});
    REQUIRE(messages[1].command == "NICK");
    REQUIRE(messages[2].command == "USER");
}

TEST_CASE("FakeIrcServer sendLine pushes unsolicited lines to connected client", "[fake-server]") {
    FakeIrcServer server;
    TestTcpClient client(server.host(), server.port());
    REQUIRE(server.waitForConnected(/*timeout=*/2000ms));

    server.sendLine(/*line=*/":bob!u@h PRIVMSG #jak :hello later");

    const auto received = client.readLine(/*timeout=*/2000ms);
    REQUIRE(received.has_value());
    REQUIRE(*received == ":bob!u@h PRIVMSG #jak :hello later\r\n");
}

TEST_CASE("FakeIrcServer CloseConnection closes client socket cleanly", "[fake-server]") {
    std::vector<ScriptStep> script = {
        SendLine{"NOTICE * :bye"},
        CloseConnection{},
    };
    FakeIrcServer server(std::move(script));
    TestTcpClient client(server.host(), server.port());

    const auto notice = client.readLine(/*timeout=*/2000ms);
    REQUIRE(notice.has_value());
    REQUIRE(*notice == "NOTICE * :bye\r\n");

    REQUIRE(client.waitForEof(/*timeout=*/2000ms) == ReadStatus::Eof);
    REQUIRE(server.waitForScriptDone(/*timeout=*/2000ms));
}

TEST_CASE("FakeIrcServer stops idempotently without any client connection", "[fake-server]") {
    {
        FakeIrcServer unusedServer;
        REQUIRE(unusedServer.port() > 0);
    }

    FakeIrcServer doubleStopServer;
    doubleStopServer.stop();
    doubleStopServer.stop();
    REQUIRE(doubleStopServer.receivedLines().empty());
}

TEST_CASE("FakeIrcServer bounded waits time out cleanly when unmet", "[fake-server]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"PING"},
    };
    FakeIrcServer server(std::move(script));

    REQUIRE_FALSE(server.waitForConnected(/*timeout=*/30ms));
    REQUIRE_FALSE(server.waitForReceivedCount(/*count=*/1, /*timeout=*/30ms));
    REQUIRE_FALSE(server.waitForScriptDone(/*timeout=*/30ms));
}

TEST_CASE("FakeIrcServer handles early client disconnect without hanging", "[fake-server]") {
    std::vector<ScriptStep> script = {
        ExpectCommand{"NICK"},
        ExpectCommand{"USER"},
    };
    FakeIrcServer server(std::move(script));
    {
        TestTcpClient client(server.host(), server.port());
        REQUIRE(server.waitForConnected(/*timeout=*/2000ms));
        client.writeAll(/*bytes=*/"NICK quitter\r\n");
        REQUIRE(server.waitForReceivedCount(/*count=*/1, /*timeout=*/2000ms));
        client.close();
    }

    server.stop();
    const auto lines = server.receivedLines();
    REQUIRE(lines == std::vector<std::string>{"NICK quitter"});
}
