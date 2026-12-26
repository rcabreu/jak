#include <irc/core/buffer.hpp>

#include <string>
#include <utility>
#include <vector>

namespace irc::core {

std::string formatEntry(const BufferEntry &entry) {
    switch (entry.kind) {
    case EntryKind::Message:
        return "<" + entry.sender + "> " + entry.text;
    case EntryKind::Join:
        return "*** " + entry.sender + " has joined " + entry.text;
    case EntryKind::System:
        return "*** " + entry.text;
    }
    return "*** " + entry.text;
}

void TextBuffer::append(BufferEntry entry) { entries_.push_back(std::move(entry)); }

const std::vector<BufferEntry> &TextBuffer::entries() const { return entries_; }

std::vector<std::string> TextBuffer::formattedLines() const {
    std::vector<std::string> lines;
    lines.reserve(entries_.size());
    for (const auto &entry : entries_) {
        lines.push_back(formatEntry(entry));
    }
    return lines;
}

}
