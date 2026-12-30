#include <chrono>
#include <cstddef>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

#include <irc/app/cli.hpp>
#include <irc/app/client.hpp>
#include <irc/app/jakrc.hpp>
#include <irc/core/version.hpp>
#include <irc/proto/version.hpp>
#include <irc/tui/banner.hpp>
#include <irc/tui/terminal.hpp>
#include <irc/tui/version.hpp>

namespace {

void printVersion() {
    std::cout << "jak (" << irc::proto::name() << ", " << irc::core::name() << ", "
              << irc::tui::name() << ")\n";
}

std::string currentClockText() {
    const std::time_t now = std::time(nullptr);
    std::tm localTime{};
    localtime_r(&now, &localTime);
    char buffer[16]{};
    const std::size_t written = std::strftime(buffer, sizeof(buffer), "%H:%M", &localTime);
    return written > 0 ? std::string(buffer, written) : std::string("--:--");
}

std::string_view connectErrorMessage(irc::app::ConnectError error) {
    switch (error) {
    case irc::app::ConnectError::InvalidConfig:
        return "Invalid connection configuration (host, port, nick/user/realName, or SASL)";
    case irc::app::ConnectError::ConnectFailed:
        return "Failed to connect to IRC server";
    case irc::app::ConnectError::TlsConfigFailed:
        return "Failed to configure TLS context or verification";
    case irc::app::ConnectError::TlsHandshakeFailed:
        return "TLS handshake with IRC server failed";
    }
    return "Connection failed";
}

std::vector<std::string_view> collectArgs(int argc, char **argv) {
    std::vector<std::string_view> args;
    if (argc > 1) {
        args.reserve(static_cast<std::size_t>(argc - 1));
    }
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }
    return args;
}

bool isInteractiveTerminal() { return isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0; }

bool shouldRunSmokeMode(std::size_t argCount) { return argCount == 0 && !isInteractiveTerminal(); }

std::optional<int> handleImmediateModes(const irc::app::CliOptions &options, std::size_t argCount) {
    if (options.showVersion) {
        printVersion();
        return 0;
    }
    if (options.showHelp) {
        std::cout << irc::app::cliUsageText();
        return 0;
    }
    if (shouldRunSmokeMode(argCount)) {
        printVersion();
        return 0;
    }
    return std::nullopt;
}

struct UpdateCallbackGuard {
    irc::app::IrcClient &client;
    ~UpdateCallbackGuard() { client.setOnUpdate({}); }
};

int runInteractive(const irc::app::AppConfig &config,
                   const std::optional<std::filesystem::path> &jakrcPath) {
    irc::app::IrcClient client;
    client.setTheme(config.theme);
    const irc::tui::StartupBanner banner = irc::tui::randomStartupBanner();
    if (!config.connection.host.empty()) {
        irc::app::ConnectConfig connection = config.connection;
        connection.startupBanner = banner.lines;
        if (const auto connected =
                irc::app::connectAndPersistJakrc(client, std::move(connection), jakrcPath);
            !connected.has_value()) {
            std::cerr << "Error: " << connectErrorMessage(connected.error()) << '\n';
            return 1;
        }
    } else {
        client.appendBannerLines(banner.lines);
    }

    bool exitedViaSubmit = false;
    irc::tui::TerminalHooks hooks{
        [&client](std::string_view inputText, std::size_t) {
            return client.viewState(currentClockText(), inputText);
        },
        [&client, &jakrcPath, &exitedViaSubmit](const irc::tui::UiAction &action) {
            const bool shouldExit =
                irc::app::dispatchUiAction(client, action, /*copyWriter=*/{}, jakrcPath);
            if (shouldExit && action.kind == irc::tui::UiActionKind::SubmitInput) {
                exitedViaSubmit = true;
            }
            return shouldExit;
        },
    };
    irc::tui::TerminalApp terminal(std::move(hooks));
    client.setOnUpdate([&terminal]() { terminal.requestRedraw(); });
    {
        UpdateCallbackGuard callbackGuard{client};
        terminal.run();
    }
    if (exitedViaSubmit) {
        (void)client.waitForState(irc::core::ConnectionState::Disconnected,
                                  std::chrono::milliseconds{500});
    }
    client.disconnect();
    return 0;
}

}

int main(int argc, char **argv) {
    const auto args = collectArgs(argc, argv);
    const auto parsed = irc::app::parseCliArgs(args);
    if (!parsed.has_value()) {
        std::cerr << "Error: " << parsed.error().message << '\n';
        return 1;
    }
    if (const auto exitCode = handleImmediateModes(*parsed, args.size()); exitCode.has_value()) {
        return *exitCode;
    }
    const auto jakrcPath = irc::app::defaultJakrcPath();
    const auto resolved = irc::app::resolveAppConfig(*parsed, jakrcPath);
    if (!resolved.has_value()) {
        std::cerr << "Error: " << resolved.error().message << '\n';
        return 1;
    }
    return runInteractive(*resolved, jakrcPath);
}
