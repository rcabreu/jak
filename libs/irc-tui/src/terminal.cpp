#include <irc/tui/terminal.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>

namespace irc::tui {

namespace detail {
ftxui::Element buildViewElement(const ViewState &state, ViewportSize viewport);
}

namespace {

bool isPrintableAscii(char chr) {
    const auto code = static_cast<unsigned char>(chr);
    return code >= 0x20 && code <= 0x7e;
}

bool isDigit1To9(char chr) { return chr >= '1' && chr <= '9'; }

std::optional<KeyEvent> translateSpecialEvent(const ftxui::Event &event) {
    static const std::array<std::pair<ftxui::Event, KeyKind>, 17> table{{
        {ftxui::Event::Backspace, KeyKind::Backspace},
        {ftxui::Event::Delete, KeyKind::Delete},
        {ftxui::Event::ArrowLeft, KeyKind::Left},
        {ftxui::Event::ArrowRight, KeyKind::Right},
        {ftxui::Event::Home, KeyKind::Home},
        {ftxui::Event::End, KeyKind::End},
        {ftxui::Event::ArrowUp, KeyKind::Up},
        {ftxui::Event::ArrowDown, KeyKind::Down},
        {ftxui::Event::Return, KeyKind::Enter},
        {ftxui::Event::PageUp, KeyKind::PageUp},
        {ftxui::Event::PageDown, KeyKind::PageDown},
        {ftxui::Event::CtrlU, KeyKind::CtrlU},
        {ftxui::Event::CtrlD, KeyKind::CtrlD},
        {ftxui::Event::Tab, KeyKind::Tab},
        {ftxui::Event::CtrlN, KeyKind::CtrlN},
        {ftxui::Event::CtrlP, KeyKind::CtrlP},
        {ftxui::Event::CtrlC, KeyKind::CtrlC},
    }};
    for (const auto &[mappedEvent, kind] : table) {
        if (event == mappedEvent) {
            return KeyEvent{kind};
        }
    }
    return std::nullopt;
}

std::optional<KeyEvent> translateAltNumber(const ftxui::Event &event) {
    const std::string &raw = event.input();
    if (raw.size() != 2 || raw[0] != '\x1b' || !isDigit1To9(raw[1])) {
        return std::nullopt;
    }
    return KeyEvent{KeyKind::AltNumber, '\0', static_cast<std::size_t>(raw[1] - '0')};
}

std::optional<KeyEvent> translatePrintableChar(const ftxui::Event &event) {
    if (!event.is_character()) {
        return std::nullopt;
    }
    const std::string value = event.character();
    if (value.size() != 1 || !isPrintableAscii(value[0])) {
        return std::nullopt;
    }
    return KeyEvent{KeyKind::Character, value[0]};
}

std::optional<KeyEvent> translateEvent(const ftxui::Event &event) {
    if (auto special = translateSpecialEvent(event)) {
        return special;
    }
    if (auto altNumber = translateAltNumber(event)) {
        return altNumber;
    }
    return translatePrintableChar(event);
}

}

struct TerminalApp::Impl {
    Impl(TerminalHooks hooks, TerminalOptions options)
        : hooks_(std::move(hooks)), options_(options) {}

    [[nodiscard]] bool tracksMouse() const { return options_.trackMouse; }

    void run() {
        screen_.ForceHandleCtrlC(/*force=*/false);
        screen_.TrackMouse(options_.trackMouse);
        auto renderer = ftxui::Renderer([this]() { return renderFrame(); });
        auto component = ftxui::CatchEvent(
            renderer, [this](const ftxui::Event &event) { return handleEvent(event); });
        screen_.Loop(component);
    }

    void requestRedraw() { screen_.PostEvent(ftxui::Event::Custom); }

    void requestExit() { screen_.ExitLoopClosure()(); }

  private:
    ftxui::Element renderFrame() {
        ViewState state;
        if (hooks_.snapshotState) {
            state = hooks_.snapshotState(controller_.inputText(), controller_.cursorPos());
        }
        lastNicks_ = state.nicks;
        return detail::buildViewElement(state, ViewportSize{screen_.dimx(), screen_.dimy()});
    }

    bool handleEvent(const ftxui::Event &event) {
        const auto key = translateEvent(event);
        if (!key.has_value()) {
            return false;
        }
        const UiAction action = controller_.handleKey(*key, lastNicks_);
        if (action.kind == UiActionKind::None) {
            return true;
        }
        const bool shouldExit =
            hooks_.onAction ? hooks_.onAction(action) : (action.kind == UiActionKind::Quit);
        if (shouldExit) {
            requestExit();
        }
        return true;
    }

    TerminalHooks hooks_;
    TerminalOptions options_;
    InputController controller_;
    ftxui::ScreenInteractive screen_ = ftxui::ScreenInteractive::Fullscreen();
    std::vector<std::string> lastNicks_;
};

TerminalApp::TerminalApp(TerminalHooks hooks, TerminalOptions options)
    : impl_(std::make_unique<Impl>(std::move(hooks), options)) {}

TerminalApp::~TerminalApp() = default;

bool TerminalApp::tracksMouse() const { return impl_->tracksMouse(); }

void TerminalApp::run() { impl_->run(); }

void TerminalApp::requestRedraw() { impl_->requestRedraw(); }

void TerminalApp::requestExit() { impl_->requestExit(); }

}
