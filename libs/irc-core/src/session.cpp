#include <irc/core/session.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace irc::core {

namespace {

bool isActiveState(ConnectionState state) {
    return state == ConnectionState::Registering || state == ConnectionState::Registered;
}

irc::proto::Message makePong(const irc::proto::Message &ping) {
    return irc::proto::Message{{}, std::nullopt, "PONG", ping.params};
}

}

Session::Session(Identity identity) : identity_(std::move(identity)) {}

ConnectionState Session::state() const { return state_; }

const Identity &Session::identity() const { return identity_; }

const std::string &Session::serverName() const { return serverName_; }

std::vector<irc::proto::Message> Session::onConnected() {
    state_ = ConnectionState::Registering;
    serverName_.clear();
    return {
        irc::proto::Message{{}, std::nullopt, "NICK", {identity_.nick}},
        irc::proto::Message{
            {}, std::nullopt, "USER", {identity_.user, "0", "*", identity_.realName}},
    };
}

std::vector<irc::proto::Message> Session::onMessage(const irc::proto::Message &message) {
    if (message.command == "PING" && isActiveState(state_)) {
        return {makePong(message)};
    }
    if (message.command == "001" && state_ == ConnectionState::Registering) {
        handleWelcome(message);
    }
    return {};
}

void Session::onDisconnected() { state_ = ConnectionState::Disconnected; }

void Session::handleWelcome(const irc::proto::Message &message) {
    state_ = ConnectionState::Registered;
    if (message.prefix.has_value()) {
        serverName_ = message.prefix->name;
    }
    if (!message.params.empty() && !message.params.front().empty()) {
        identity_.nick = message.params.front();
    }
}

}
