#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace irc::core {

enum class EntryKind {
    System,
    Join,
    Message,
    Action,
    Banner,
};

enum class TextColor {
    Default,
    Black,
    Red,
    Green,
    Yellow,
    Blue,
    Magenta,
    Cyan,
    GrayLight,
    GrayDark,
    RedLight,
    GreenLight,
    YellowLight,
    BlueLight,
    MagentaLight,
    CyanLight,
    White,
};

struct StyledSpan {
    std::string text;
    TextColor foreground = TextColor::Default;
    bool bold = false;
    bool operator==(const StyledSpan &) const = default;
};

struct BannerLine {
    std::vector<StyledSpan> spans;
    bool operator==(const BannerLine &) const = default;
};

struct BufferEntry {
    EntryKind kind;
    std::string sender;
    std::string text;
    std::vector<StyledSpan> spans{};
    bool operator==(const BufferEntry &) const = default;
};

[[nodiscard]] std::string plainTextOf(const BannerLine &line);
[[nodiscard]] std::string formatEntry(const BufferEntry &entry);

class TextBuffer {
  public:
    static constexpr std::size_t defaultMaxEntries = 1000;

    explicit TextBuffer(std::size_t maxEntries = defaultMaxEntries);

    void append(BufferEntry entry);
    [[nodiscard]] std::size_t maxEntries() const;
    void setMaxEntries(std::size_t maxEntries);
    [[nodiscard]] const std::vector<BufferEntry> &entries() const;
    [[nodiscard]] std::vector<std::string> formattedLines() const;

  private:
    void trimToLimit();

    std::size_t maxEntries_ = defaultMaxEntries;
    std::vector<BufferEntry> entries_;
};

}
