#pragma once

#include <string>
#include <vector>

namespace irc::core {

enum class EntryKind {
    System,
    Join,
    Message,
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
    void append(BufferEntry entry);
    [[nodiscard]] const std::vector<BufferEntry> &entries() const;
    [[nodiscard]] std::vector<std::string> formattedLines() const;

  private:
    std::vector<BufferEntry> entries_;
};

}
