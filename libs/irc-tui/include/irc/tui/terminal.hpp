#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string_view>

#include <irc/tui/controller.hpp>
#include <irc/tui/view.hpp>

namespace irc::tui {

struct TerminalHooks {
    std::function<ViewState(std::string_view inputText, std::size_t cursorPos)> snapshotState;
    std::function<bool(const UiAction &action)> onAction;
};

struct TerminalOptions {
    bool trackMouse = false;
    bool operator==(const TerminalOptions &) const = default;
};

class TerminalApp {
  public:
    explicit TerminalApp(TerminalHooks hooks, TerminalOptions options = {});
    ~TerminalApp();

    TerminalApp(const TerminalApp &) = delete;
    TerminalApp &operator=(const TerminalApp &) = delete;
    TerminalApp(TerminalApp &&) = delete;
    TerminalApp &operator=(TerminalApp &&) = delete;

    [[nodiscard]] bool tracksMouse() const;
    void run();
    void requestRedraw();
    void requestExit();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
