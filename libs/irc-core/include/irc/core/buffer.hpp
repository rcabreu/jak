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
};

struct BufferEntry {
    EntryKind kind;
    std::string sender;
    std::string text;
    bool operator==(const BufferEntry &) const = default;
};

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
