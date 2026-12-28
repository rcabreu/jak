#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace irc::tui {

enum class KeyKind {
    Character,
    Backspace,
    Delete,
    Left,
    Right,
    Home,
    End,
    Up,
    Down,
    Enter,
    PageUp,
    PageDown,
    CtrlU,
    CtrlD,
    CtrlN,
    CtrlP,
    CtrlC,
    AltNumber,
    Tab,
};

struct KeyEvent {
    KeyKind kind;
    char character = '\0';
    std::size_t number = 0;
    bool operator==(const KeyEvent &) const = default;
};

enum class UiActionKind {
    None,
    SubmitInput,
    ScrollUp,
    ScrollDown,
    ScrollToBottom,
    ScrollNicklistUp,
    ScrollNicklistDown,
    SelectWindow,
    NextWindow,
    PrevWindow,
    Quit,
};

struct UiAction {
    UiActionKind kind = UiActionKind::None;
    std::string text{};
    std::size_t amount = 0;
    bool operator==(const UiAction &) const = default;
};

class InputController {
  public:
    static constexpr std::size_t defaultScrollStep = 10;
    static constexpr std::size_t defaultNicklistScrollStep = 5;

    [[nodiscard]] UiAction handleKey(const KeyEvent &event,
                                     const std::vector<std::string> &nicks = {});
    [[nodiscard]] const std::string &inputText() const;
    [[nodiscard]] std::size_t cursorPos() const;

  private:
    void insertChar(char character);
    void backspace();
    void deleteChar();
    void moveLeft();
    void moveRight();
    void moveHome();
    void moveEnd();
    void historyPrev();
    void historyNext();
    void completeNick(const std::vector<std::string> &nicks);
    void applyMemberKey(KeyKind kind);
    [[nodiscard]] UiAction submit();

    std::string inputText_;
    std::size_t cursorPos_ = 0;
    std::vector<std::string> history_;
    std::optional<std::size_t> historyIndex_;
    std::string savedDraft_;
};

}
