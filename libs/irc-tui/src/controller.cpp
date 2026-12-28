#include <irc/tui/controller.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace irc::tui {
namespace {

char asciiLowerChar(char character) {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character - 'A' + 'a');
    }
    return character;
}

bool startsWithAsciiIgnoreCase(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (asciiLowerChar(text[i]) != asciiLowerChar(prefix[i])) {
            return false;
        }
    }
    return true;
}

std::string_view stripNickPrefix(std::string_view nick) {
    if (!nick.empty() && (nick.front() == '@' || nick.front() == '+')) {
        nick.remove_prefix(/*n=*/1);
    }
    return nick;
}

std::size_t findWordStart(std::string_view text, std::size_t cursor) {
    const std::size_t spacePos = text.substr(/*pos=*/0, cursor).rfind(' ');
    return spacePos == std::string_view::npos ? 0 : spacePos + 1;
}

std::optional<std::string_view> findMatchingNick(const std::vector<std::string> &nicks,
                                                 std::string_view prefix) {
    for (const auto &nick : nicks) {
        const std::string_view stripped = stripNickPrefix(nick);
        if (startsWithAsciiIgnoreCase(stripped, prefix)) {
            return stripped;
        }
    }
    return std::nullopt;
}

struct FixedActionEntry {
    KeyKind kind;
    UiActionKind actionKind;
    std::size_t amount;
};

std::optional<UiAction> lookupFixedAction(KeyKind kind) {
    constexpr std::array<FixedActionEntry, 7> table{{
        {KeyKind::PageUp, UiActionKind::ScrollUp, InputController::defaultScrollStep},
        {KeyKind::PageDown, UiActionKind::ScrollDown, InputController::defaultScrollStep},
        {KeyKind::CtrlU, UiActionKind::ScrollNicklistUp,
         InputController::defaultNicklistScrollStep},
        {KeyKind::CtrlD, UiActionKind::ScrollNicklistDown,
         InputController::defaultNicklistScrollStep},
        {KeyKind::CtrlN, UiActionKind::NextWindow, 0},
        {KeyKind::CtrlP, UiActionKind::PrevWindow, 0},
        {KeyKind::CtrlC, UiActionKind::Quit, 0},
    }};
    for (const auto &entry : table) {
        if (entry.kind == kind) {
            return UiAction{entry.actionKind, "", entry.amount};
        }
    }
    return std::nullopt;
}

std::optional<UiAction> tryActionKey(const KeyEvent &event) {
    if (event.kind == KeyKind::AltNumber) {
        return UiAction{UiActionKind::SelectWindow, "", event.number};
    }
    return lookupFixedAction(event.kind);
}

}

UiAction InputController::handleKey(const KeyEvent &event, const std::vector<std::string> &nicks) {
    if (auto action = tryActionKey(event)) {
        return *action;
    }
    if (event.kind == KeyKind::Enter) {
        return submit();
    }
    if (event.kind == KeyKind::Character) {
        insertChar(event.character);
        return {};
    }
    if (event.kind == KeyKind::Tab) {
        completeNick(nicks);
        return {};
    }
    applyMemberKey(event.kind);
    return {};
}

const std::string &InputController::inputText() const { return inputText_; }

std::size_t InputController::cursorPos() const { return cursorPos_; }

void InputController::insertChar(char character) {
    inputText_.insert(cursorPos_, /*count=*/1, character);
    ++cursorPos_;
    historyIndex_.reset();
}

void InputController::backspace() {
    if (cursorPos_ == 0) {
        return;
    }
    inputText_.erase(cursorPos_ - 1, /*count=*/1);
    --cursorPos_;
    historyIndex_.reset();
}

void InputController::deleteChar() {
    if (cursorPos_ >= inputText_.size()) {
        return;
    }
    inputText_.erase(cursorPos_, /*count=*/1);
    historyIndex_.reset();
}

void InputController::moveLeft() {
    if (cursorPos_ > 0) {
        --cursorPos_;
    }
}

void InputController::moveRight() {
    if (cursorPos_ < inputText_.size()) {
        ++cursorPos_;
    }
}

void InputController::moveHome() { cursorPos_ = 0; }

void InputController::moveEnd() { cursorPos_ = inputText_.size(); }

void InputController::historyPrev() {
    if (history_.empty()) {
        return;
    }
    if (!historyIndex_.has_value()) {
        savedDraft_ = inputText_;
        historyIndex_ = history_.size() - 1;
    } else if (*historyIndex_ > 0) {
        --(*historyIndex_);
    }
    inputText_ = history_[*historyIndex_];
    cursorPos_ = inputText_.size();
}

void InputController::historyNext() {
    if (!historyIndex_.has_value()) {
        return;
    }
    if (*historyIndex_ + 1 < history_.size()) {
        ++(*historyIndex_);
        inputText_ = history_[*historyIndex_];
    } else {
        historyIndex_.reset();
        inputText_ = savedDraft_;
    }
    cursorPos_ = inputText_.size();
}

void InputController::completeNick(const std::vector<std::string> &nicks) {
    const std::size_t wordStart = findWordStart(inputText_, cursorPos_);
    const std::string_view prefix(inputText_.data() + wordStart, cursorPos_ - wordStart);
    if (prefix.empty()) {
        return;
    }
    const auto matched = findMatchingNick(nicks, prefix);
    if (!matched.has_value()) {
        return;
    }
    const std::string suffix = wordStart == 0 ? ": " : " ";
    const std::string replacement = std::string(*matched) + suffix;
    inputText_.replace(wordStart, cursorPos_ - wordStart, replacement);
    cursorPos_ = wordStart + replacement.size();
    historyIndex_.reset();
}

void InputController::applyMemberKey(KeyKind kind) {
    using MemberFn = void (InputController::*)();
    constexpr std::array<std::pair<KeyKind, MemberFn>, 8> table{{
        {KeyKind::Backspace, &InputController::backspace},
        {KeyKind::Delete, &InputController::deleteChar},
        {KeyKind::Left, &InputController::moveLeft},
        {KeyKind::Right, &InputController::moveRight},
        {KeyKind::Home, &InputController::moveHome},
        {KeyKind::End, &InputController::moveEnd},
        {KeyKind::Up, &InputController::historyPrev},
        {KeyKind::Down, &InputController::historyNext},
    }};
    for (const auto &[entryKind, fn] : table) {
        if (entryKind == kind) {
            (this->*fn)();
            return;
        }
    }
}

UiAction InputController::submit() {
    if (inputText_.empty()) {
        return {};
    }
    std::string submitted = std::move(inputText_);
    history_.push_back(submitted);
    inputText_.clear();
    cursorPos_ = 0;
    historyIndex_.reset();
    savedDraft_.clear();
    return UiAction{UiActionKind::SubmitInput, std::move(submitted), 0};
}

}
