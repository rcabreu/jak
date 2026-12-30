#include <irc/app/cli.hpp>
#include <irc/app/jakrc.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#if defined(__APPLE__)
#include <cstdio>
#include <memory>
#endif

#include <irc/core/command.hpp>
#include <irc/core/session.hpp>
#include <irc/tui/clipboard.hpp>
#include <irc/tui/theme.hpp>

namespace irc::app {
namespace {

using ParseStatus = std::expected<void, CliError>;

constexpr std::uint16_t defaultPlainPort = 6667;
constexpr std::uint16_t defaultTlsPort = 6697;
constexpr std::uint64_t minPort = 1;
constexpr std::uint64_t maxPort = 65535;
constexpr std::uint64_t minScrollback = 1;
constexpr std::uint64_t maxScrollback = 100000;

struct BoolFlag {
    std::string_view longName;
    std::string_view shortName;
    bool CliOptions::*member;
};

struct OptBoolFlag {
    std::string_view name;
    std::optional<bool> CliOptions::*member;
    bool value;
};

struct StringFlag {
    std::string_view longName;
    std::string_view shortName;
    std::optional<std::string> CliOptions::*member;
};

bool matchesFlag(std::string_view arg, std::string_view longName, std::string_view shortName) {
    return arg == longName || (!shortName.empty() && arg == shortName);
}

std::expected<std::string_view, CliError> nextFlagValue(std::span<const std::string_view> args,
                                                        std::size_t &index,
                                                        std::string_view flagName) {
    if (index + 1 >= args.size()) {
        return std::unexpected(CliError{"Missing value for " + std::string(flagName)});
    }
    ++index;
    return args[index];
}

std::expected<std::uint64_t, CliError> parseUintRange(std::string_view text, std::uint64_t minValue,
                                                      std::uint64_t maxValue,
                                                      std::string_view flagName) {
    std::uint64_t value = 0;
    const auto *end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < minValue || value > maxValue) {
        return std::unexpected(
            CliError{"Invalid value for " + std::string(flagName) + ": " + std::string(text)});
    }
    return value;
}

bool applyBoolFlag(std::string_view arg, CliOptions &options) {
    constexpr std::array<BoolFlag, 2> boolFlags{{
        {"--help", "-h", &CliOptions::showHelp},
        {"--version", "-v", &CliOptions::showVersion},
    }};
    for (const auto &flag : boolFlags) {
        if (matchesFlag(arg, flag.longName, flag.shortName)) {
            options.*(flag.member) = true;
            return true;
        }
    }
    constexpr std::array<OptBoolFlag, 2> optBoolFlags{{
        {"--tls", &CliOptions::tlsEnabled, true},
        {"--no-verify-tls", &CliOptions::tlsVerifyPeer, false},
    }};
    for (const auto &flag : optBoolFlags) {
        if (arg == flag.name) {
            options.*(flag.member) = flag.value;
            return true;
        }
    }
    return false;
}

const StringFlag *findStringFlag(std::string_view arg) {
    static constexpr std::array<StringFlag, 10> stringFlags{{
        {"--config", "-c", &CliOptions::configPath},
        {"--host", "-s", &CliOptions::host},
        {"--ca-cert-file", "", &CliOptions::caCertFile},
        {"--server-name", "", &CliOptions::serverName},
        {"--nick", "-n", &CliOptions::nick},
        {"--user", "", &CliOptions::user},
        {"--real-name", "", &CliOptions::realName},
        {"--sasl-user", "", &CliOptions::saslUser},
        {"--sasl-pass", "", &CliOptions::saslPass},
        {"--theme", "", &CliOptions::themeName},
    }};
    for (const auto &flag : stringFlags) {
        if (matchesFlag(arg, flag.longName, flag.shortName)) {
            return &flag;
        }
    }
    return nullptr;
}

ParseStatus applyStringFlag(const StringFlag &flag, std::span<const std::string_view> args,
                            std::size_t &index, CliOptions &options) {
    const auto value = nextFlagValue(args, index, args[index]);
    if (!value.has_value()) {
        return std::unexpected(value.error());
    }
    options.*(flag.member) = std::string(*value);
    return {};
}

ParseStatus parsePortFlag(std::span<const std::string_view> args, std::size_t &index,
                          CliOptions &options) {
    const std::string_view flagName = args[index];
    const auto value = nextFlagValue(args, index, flagName);
    if (!value.has_value()) {
        return std::unexpected(value.error());
    }
    const auto parsed = parseUintRange(*value, minPort, maxPort, flagName);
    if (!parsed.has_value()) {
        return std::unexpected(parsed.error());
    }
    options.port = static_cast<std::uint16_t>(*parsed);
    return {};
}

ParseStatus parseScrollbackFlag(std::span<const std::string_view> args, std::size_t &index,
                                CliOptions &options) {
    const std::string_view flagName = args[index];
    const auto value = nextFlagValue(args, index, flagName);
    if (!value.has_value()) {
        return std::unexpected(value.error());
    }
    const auto parsed = parseUintRange(*value, minScrollback, maxScrollback, flagName);
    if (!parsed.has_value()) {
        return std::unexpected(parsed.error());
    }
    options.scrollbackLimit = static_cast<std::size_t>(*parsed);
    return {};
}

ParseStatus parseJoinFlag(std::span<const std::string_view> args, std::size_t &index,
                          CliOptions &options) {
    const auto value = nextFlagValue(args, index, args[index]);
    if (!value.has_value()) {
        return std::unexpected(value.error());
    }
    options.autoJoin.emplace_back(*value);
    return {};
}

ParseStatus applySpecialFlag(std::span<const std::string_view> args, std::size_t &index,
                             CliOptions &options) {
    const std::string_view arg = args[index];
    if (matchesFlag(arg, /*longName=*/"--port", /*shortName=*/"-p")) {
        return parsePortFlag(args, index, options);
    }
    if (arg == "--scrollback") {
        return parseScrollbackFlag(args, index, options);
    }
    if (matchesFlag(arg, /*longName=*/"--join", /*shortName=*/"-j")) {
        return parseJoinFlag(args, index, options);
    }
    return std::unexpected(CliError{"Unknown argument: " + std::string(arg)});
}

ParseStatus parseSingleArg(std::span<const std::string_view> args, std::size_t &index,
                           CliOptions &options) {
    if (applyBoolFlag(args[index], options)) {
        return {};
    }
    if (const auto *stringFlag = findStringFlag(args[index])) {
        return applyStringFlag(*stringFlag, args, index, options);
    }
    return applySpecialFlag(args, index, options);
}

template <typename T> void applyOptional(const std::optional<T> &source, T &target) {
    if (source.has_value()) {
        target = *source;
    }
}

void applySimpleOverrides(const CliOptions &options, AppConfig &config) {
    applyOptional(options.host, config.connection.host);
    applyOptional(options.port, config.connection.port);
    applyOptional(options.tlsEnabled, config.connection.tls.enabled);
    applyOptional(options.tlsVerifyPeer, config.connection.tls.verifyPeer);
    applyOptional(options.caCertFile, config.connection.tls.caCertFile);
    applyOptional(options.serverName, config.connection.tls.serverName);
    applyOptional(options.nick, config.connection.identity.nick);
    applyOptional(options.user, config.connection.identity.user);
    applyOptional(options.realName, config.connection.identity.realName);
    applyOptional(options.scrollbackLimit, config.scrollbackLimit);
    config.autoJoin.insert(config.autoJoin.end(), options.autoJoin.begin(), options.autoJoin.end());
}

void applyDefaultPort(const CliOptions &options, bool hasExplicitFilePort, AppConfig &config) {
    if (options.port.has_value()) {
        return;
    }
    if (!hasExplicitFilePort || options.tlsEnabled.value_or(false)) {
        config.connection.port = config.connection.tls.enabled ? defaultTlsPort : defaultPlainPort;
    }
}

void applyJakrcDefaults(const JakrcConfig &jakrc, AppConfig &config) {
    if (!jakrc.server.empty()) {
        config.connection.host = jakrc.server;
    }
    if (!jakrc.nickname.empty()) {
        config.connection.identity.nick = jakrc.nickname;
    }
    if (!jakrc.ident.empty()) {
        config.connection.identity.user = jakrc.ident;
    }
    if (!jakrc.realname.empty()) {
        config.connection.identity.realName = jakrc.realname;
    }
    applyOptional(jakrc.port, config.connection.port);
    applyOptional(jakrc.tls, config.connection.tls.enabled);
}

void applyNonEmpty(std::string source, std::string &target) {
    if (!source.empty()) {
        target = std::move(source);
    }
}

void applyExplicitTomlPort(std::uint16_t tomlPort, AppConfig &target, bool &hasExplicitFilePort) {
    if (tomlPort != defaultPlainPort) {
        target.connection.port = tomlPort;
        hasExplicitFilePort = true;
    }
}

void applyPartialTomlTransport(AppConfig &tomlConfig, AppConfig &target,
                               bool &hasExplicitFilePort) {
    applyExplicitTomlPort(tomlConfig.connection.port, target, hasExplicitFilePort);
    if (!tomlConfig.connection.tls.verifyPeer) {
        target.connection.tls.verifyPeer = false;
    }
    applyNonEmpty(std::move(tomlConfig.connection.tls.caCertFile),
                  target.connection.tls.caCertFile);
    applyNonEmpty(std::move(tomlConfig.connection.tls.caCertPem), target.connection.tls.caCertPem);
    applyNonEmpty(std::move(tomlConfig.connection.tls.serverName),
                  target.connection.tls.serverName);
}

void applyTomlConfigLayer(AppConfig tomlConfig, AppConfig &target, bool &hasExplicitFilePort) {
    if (!tomlConfig.connection.host.empty()) {
        target.connection.host = std::move(tomlConfig.connection.host);
        target.connection.port = tomlConfig.connection.port;
        target.connection.tls = std::move(tomlConfig.connection.tls);
        hasExplicitFilePort = true;
    } else if (tomlConfig.connection.tls.enabled) {
        target.connection.tls = std::move(tomlConfig.connection.tls);
        target.connection.port = tomlConfig.connection.port;
        hasExplicitFilePort = true;
    } else {
        applyPartialTomlTransport(tomlConfig, target, hasExplicitFilePort);
    }
    applyNonEmpty(std::move(tomlConfig.connection.identity.nick), target.connection.identity.nick);
    applyNonEmpty(std::move(tomlConfig.connection.identity.user), target.connection.identity.user);
    applyNonEmpty(std::move(tomlConfig.connection.identity.realName),
                  target.connection.identity.realName);
    if (tomlConfig.connection.sasl.has_value()) {
        target.connection.sasl = std::move(tomlConfig.connection.sasl);
    }
    target.autoJoin = std::move(tomlConfig.autoJoin);
    target.scrollbackLimit = tomlConfig.scrollbackLimit;
    target.theme = tomlConfig.theme;
}

ParseStatus loadJakrcDefaultsIfPresent(const std::optional<std::filesystem::path> &jakrcPath,
                                       AppConfig &config, bool &hasExplicitFilePort) {
    if (!jakrcPath.has_value()) {
        return {};
    }
    std::error_code error;
    if (!std::filesystem::exists(*jakrcPath, error) || error) {
        return {};
    }
    auto loaded = loadJakrcFile(*jakrcPath);
    if (!loaded.has_value()) {
        return std::unexpected(CliError{loaded.error().message});
    }
    applyJakrcDefaults(*loaded, config);
    hasExplicitFilePort = loaded->port.has_value();
    return {};
}

ParseStatus loadTomlLayerIfRequested(const CliOptions &options, AppConfig &config,
                                     bool &hasExplicitFilePort) {
    if (!options.configPath.has_value()) {
        return {};
    }
    auto loaded = loadConfigFile(*options.configPath);
    if (!loaded.has_value()) {
        return std::unexpected(CliError{loaded.error().message});
    }
    applyTomlConfigLayer(std::move(*loaded), config, hasExplicitFilePort);
    return {};
}

void applyDefaultIdentityFields(irc::core::Identity &identity) {
    if (identity.nick.empty()) {
        return;
    }
    if (identity.user.empty()) {
        identity.user = identity.nick;
    }
    if (identity.realName.empty()) {
        identity.realName = identity.nick;
    }
}

ParseStatus applySaslOverrides(const CliOptions &options, AppConfig &config) {
    if (!options.saslUser.has_value() && !options.saslPass.has_value()) {
        return {};
    }
    irc::core::SaslCredentials creds =
        config.connection.sasl.value_or(irc::core::SaslCredentials{});
    applyOptional(options.saslUser, creds.username);
    applyOptional(options.saslPass, creds.password);
    if (creds.username.empty() || creds.password.empty()) {
        return std::unexpected(CliError{"Both --sasl-user and --sasl-pass are required for SASL"});
    }
    config.connection.sasl = std::move(creds);
    return {};
}

ParseStatus applyThemeOverride(const CliOptions &options, AppConfig &config) {
    if (!options.themeName.has_value()) {
        return {};
    }
    const auto resolved = irc::tui::themeByName(*options.themeName);
    if (!resolved.has_value()) {
        return std::unexpected(CliError{"Unknown theme: " + *options.themeName});
    }
    config.theme = *resolved;
    return {};
}

std::string_view actionErrorMessage(irc::core::ActionError error) {
    constexpr std::array<std::pair<irc::core::ActionError, std::string_view>, 9> messages{{
        {irc::core::ActionError::UnknownCommand, "Unknown command"},
        {irc::core::ActionError::MissingArgument, "Missing command argument"},
        {irc::core::ActionError::NotRegistered, "Not connected to server"},
        {irc::core::ActionError::InvalidChannel, "Invalid channel name"},
        {irc::core::ActionError::NotInChannel, "Not in that channel"},
        {irc::core::ActionError::InvalidTarget, "Invalid target"},
        {irc::core::ActionError::InvalidText, "Invalid message text"},
        {irc::core::ActionError::WindowNotFound, "Window not found"},
        {irc::core::ActionError::CannotSendToStatus, "Cannot send messages to status window"},
    }};
    for (const auto &[code, text] : messages) {
        if (code == error) {
            return text;
        }
    }
    return "Command failed";
}

bool writeOsc52ToStdout(std::string_view text) {
    const std::string sequence = irc::tui::formatOsc52Copy(text);
    if (sequence.empty()) {
        return false;
    }
    std::cout << sequence << std::flush;
    return static_cast<bool>(std::cout);
}

#if defined(__APPLE__)
struct PipeCloser {
    void operator()(std::FILE *stream) const noexcept {
        if (stream != nullptr) {
            (void)::pclose(stream);
        }
    }
};

bool writeToPbcopy(std::string_view text) {
    std::unique_ptr<std::FILE, PipeCloser> pipe(
        ::popen(/*command=*/"pbcopy 2>/dev/null", /*mode=*/"w"));
    if (!pipe) {
        return false;
    }
    const std::size_t written = std::fwrite(text.data(), /*size=*/1, text.size(), pipe.get());
    const bool flushed = std::fflush(pipe.get()) == 0;
    const int status = ::pclose(pipe.release());
    return written == text.size() && flushed && status == 0;
}
#endif

std::string formatCopySuccessNotice(std::size_t copiedCount) {
    return "Copied " + std::to_string(copiedCount) +
           (copiedCount == 1 ? " line to clipboard" : " lines to clipboard");
}

bool handleCopyCommand(IrcClient &client, const irc::core::CopyCommand &cmd,
                       const ClipboardWriter &copyWriter) {
    const auto lines = client.bufferLines(client.activeWindow().target);
    const std::size_t copiedCount = std::min(cmd.count, lines.size());
    if (copiedCount == 0) {
        client.appendLocalNotice(/*text=*/"Nothing to copy in active window");
        return false;
    }
    const std::string payload = joinRecentLines(lines, copiedCount);
    const bool ok = copyWriter ? copyWriter(payload) : copyToSystemClipboard(payload);
    client.appendLocalNotice(ok ? formatCopySuccessNotice(copiedCount)
                                : std::string("Failed to copy to clipboard"));
    return false;
}

std::uint16_t defaultPortForTls(bool tls) { return tls ? defaultTlsPort : defaultPlainPort; }

std::string resolvedActiveNick(const IrcClient &client) {
    const std::string activeNick = client.viewState(/*clockText=*/"").nick;
    return activeNick.empty() ? std::string("jak") : activeNick;
}

void saveServerJakrcIfMissing(const IrcClient &client, const irc::core::ServerCommand &cmd,
                              const std::filesystem::path &jakrcPath) {
    const std::string nick = resolvedActiveNick(client);
    const std::uint16_t port = cmd.port.value_or(defaultPortForTls(cmd.tls));
    (void)saveJakrcIfMissing(jakrcPath, JakrcConfig{nick, nick, nick, cmd.host, port, cmd.tls});
}

bool handleServerCommand(IrcClient &client, const irc::core::ServerCommand &cmd,
                         const std::optional<std::filesystem::path> &jakrcPath) {
    const auto connected = client.switchServer(cmd.host, cmd.port, cmd.tls);
    if (!connected.has_value()) {
        client.appendLocalNotice("Failed to connect to " + cmd.host);
        return false;
    }
    if (jakrcPath.has_value()) {
        saveServerJakrcIfMissing(client, cmd, *jakrcPath);
    }
    return false;
}

bool handleLocalSubmitCommand(IrcClient &client, const irc::core::UserCommand &cmd,
                              const ClipboardWriter &copyWriter,
                              const std::optional<std::filesystem::path> &jakrcPath) {
    if (const auto *copyCmd = std::get_if<irc::core::CopyCommand>(&cmd)) {
        (void)handleCopyCommand(client, *copyCmd, copyWriter);
        return true;
    }
    if (const auto *serverCmd = std::get_if<irc::core::ServerCommand>(&cmd)) {
        (void)handleServerCommand(client, *serverCmd, jakrcPath);
        return true;
    }
    if (const auto *dnsCmd = std::get_if<irc::core::DnsCommand>(&cmd);
        dnsCmd != nullptr && irc::core::isHostnameOrAddress(dnsCmd->target)) {
        client.resolveDnsHost(dnsCmd->target);
        return true;
    }
    return false;
}

bool handleSubmitInput(IrcClient &client, std::string_view text, const ClipboardWriter &copyWriter,
                       const std::optional<std::filesystem::path> &jakrcPath) {
    const auto parsed = irc::core::parseUserCommand(text);
    if (parsed.has_value() && handleLocalSubmitCommand(client, *parsed, copyWriter, jakrcPath)) {
        return false;
    }
    const bool isQuit =
        parsed.has_value() && std::holds_alternative<irc::core::QuitCommand>(*parsed);
    const auto status = client.executeInput(text);
    if (!status.has_value() && status.error() != irc::core::ActionError::EmptyInput) {
        client.appendLocalNotice(actionErrorMessage(status.error()));
    }
    return isQuit;
}

bool dispatchScrollAction(IrcClient &client, const irc::tui::UiAction &action) {
    switch (action.kind) {
    case irc::tui::UiActionKind::ScrollUp:
        client.scrollUp(action.amount);
        return true;
    case irc::tui::UiActionKind::ScrollDown:
        client.scrollDown(action.amount);
        return true;
    case irc::tui::UiActionKind::ScrollToBottom:
        client.scrollToBottom();
        return true;
    case irc::tui::UiActionKind::ScrollNicklistUp:
        client.scrollNicklistUp(action.amount);
        return true;
    case irc::tui::UiActionKind::ScrollNicklistDown:
        client.scrollNicklistDown(action.amount);
        return true;
    default:
        return false;
    }
}

void dispatchWindowAction(IrcClient &client, const irc::tui::UiAction &action) {
    switch (action.kind) {
    case irc::tui::UiActionKind::NextWindow:
        (void)client.executeInput(/*input=*/"/window next");
        return;
    case irc::tui::UiActionKind::PrevWindow:
        (void)client.executeInput(/*input=*/"/window prev");
        return;
    case irc::tui::UiActionKind::SelectWindow:
        (void)client.executeInput("/window " + std::to_string(action.amount));
        return;
    default:
        return;
    }
}

}

std::expected<CliOptions, CliError> parseCliArgs(std::span<const std::string_view> args) {
    CliOptions options;
    for (std::size_t index = 0; index < args.size(); ++index) {
        if (auto status = parseSingleArg(args, index, options); !status.has_value()) {
            return std::unexpected(status.error());
        }
    }
    return options;
}

std::expected<AppConfig, CliError>
resolveAppConfig(const CliOptions &options, const std::optional<std::filesystem::path> &jakrcPath) {
    AppConfig config;
    bool hasExplicitFilePort = false;
    if (auto status = loadJakrcDefaultsIfPresent(jakrcPath, config, hasExplicitFilePort);
        !status.has_value()) {
        return std::unexpected(status.error());
    }
    if (auto status = loadTomlLayerIfRequested(options, config, hasExplicitFilePort);
        !status.has_value()) {
        return std::unexpected(status.error());
    }

    applySimpleOverrides(options, config);
    applyDefaultPort(options, hasExplicitFilePort, config);
    applyDefaultIdentityFields(config.connection.identity);

    if (auto status = applySaslOverrides(options, config); !status.has_value()) {
        return std::unexpected(status.error());
    }
    if (auto status = applyThemeOverride(options, config); !status.has_value()) {
        return std::unexpected(status.error());
    }

    config.connection.scrollbackLimit = config.scrollbackLimit;
    config.connection.theme = config.theme;
    config.connection.autoJoin = config.autoJoin;
    return config;
}

std::string cliUsageText() {
    return "jak - BitchX-style console IRC client\n"
           "\n"
           "Usage: irc-app [options]\n"
           "\n"
           "Options:\n"
           "  -c, --config <path>       Load TOML configuration file (layers over ~/.jakrc)\n"
           "  -s, --host <host>         IRC server hostname\n"
           "  -p, --port <port>         IRC server port (1-65535)\n"
           "      --tls                 Enable TLS (defaults port to 6697)\n"
           "      --no-verify-tls       Disable TLS peer certificate verification\n"
           "      --ca-cert-file <path> Custom CA certificate file for TLS\n"
           "      --server-name <name>  TLS SNI / certificate verification hostname\n"
           "  -n, --nick <nick>         IRC nickname\n"
           "      --user <user>         IRC username\n"
           "      --real-name <name>    IRC real name\n"
           "      --sasl-user <user>    SASL PLAIN username\n"
           "      --sasl-pass <pass>    SASL PLAIN password\n"
           "  -j, --join <channel>      Auto-join channel on connect (repeatable)\n"
           "      --theme <name>        UI theme (bitchx, matrix, amber)\n"
           "      --scrollback <lines>  Scrollback buffer limit (1-100000)\n"
           "  -h, --help                Show this help text\n"
           "  -v, --version             Show version information\n"
           "\n"
           "Keybindings:\n"
           "  PageUp / PageDown         Scroll active window up or down\n"
           "  Ctrl+U / Ctrl+D           Scroll channel user list up or down\n"
           "  Ctrl+N / Ctrl+P           Switch to next or previous window\n"
           "  Alt+1..9                  Select window by number\n"
           "  Up / Down                 Navigate input history\n"
           "  Tab                       Complete nickname in current channel\n"
           "  /copy [N]                 Copy last N lines (default 1) to clipboard\n"
           "  Mouse drag                Select text natively in terminal\n"
           "  Ctrl+C or /quit           Disconnect and exit\n";
}

std::string joinRecentLines(const std::vector<std::string> &lines, std::size_t count) {
    if (lines.empty() || count == 0) {
        return {};
    }
    const std::size_t take = std::min(count, lines.size());
    const std::size_t start = lines.size() - take;
    std::string joined;
    for (std::size_t index = start; index < lines.size(); ++index) {
        if (index > start) {
            joined.push_back('\n');
        }
        joined += lines[index];
    }
    return joined;
}

bool copyToSystemClipboard(std::string_view text) {
    if (text.empty()) {
        return false;
    }
#if defined(__APPLE__)
    if (writeToPbcopy(text)) {
        return true;
    }
#endif
    return writeOsc52ToStdout(text);
}

bool dispatchUiAction(IrcClient &client, const irc::tui::UiAction &action,
                      ClipboardWriter copyWriter,
                      const std::optional<std::filesystem::path> &jakrcPath) {
    if (action.kind == irc::tui::UiActionKind::Quit) {
        client.disconnect();
        return true;
    }
    if (action.kind == irc::tui::UiActionKind::SubmitInput) {
        return handleSubmitInput(client, action.text, copyWriter, jakrcPath);
    }
    if (!dispatchScrollAction(client, action)) {
        dispatchWindowAction(client, action);
    }
    return false;
}

}
