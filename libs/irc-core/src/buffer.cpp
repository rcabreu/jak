#include <irc/core/buffer.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace irc::core {

std::string plainTextOf(const BannerLine &line) {
    std::string result;
    for (const auto &span : line.spans) {
        result += span.text;
    }
    return result;
}

std::string formatEntry(const BufferEntry &entry) {
    switch (entry.kind) {
    case EntryKind::Message:
        return "<" + entry.sender + "> " + entry.text;
    case EntryKind::Action:
        return "* " + entry.sender + " " + entry.text;
    case EntryKind::Join:
        return "*** " + entry.sender + " has joined " + entry.text;
    case EntryKind::System:
        return "*** " + entry.text;
    case EntryKind::Banner:
        return entry.text;
    }
    return "*** " + entry.text;
}

TextBuffer::TextBuffer(std::size_t maxEntries) : maxEntries_(maxEntries) {}

void TextBuffer::append(BufferEntry entry) {
    entries_.push_back(std::move(entry));
    trimToLimit();
}

std::size_t TextBuffer::maxEntries() const { return maxEntries_; }

void TextBuffer::setMaxEntries(std::size_t maxEntries) {
    maxEntries_ = maxEntries;
    trimToLimit();
}

const std::vector<BufferEntry> &TextBuffer::entries() const { return entries_; }

std::vector<std::string> TextBuffer::formattedLines() const {
    std::vector<std::string> lines;
    lines.reserve(entries_.size());
    for (const auto &entry : entries_) {
        lines.push_back(formatEntry(entry));
    }
    return lines;
}

void TextBuffer::trimToLimit() {
    if (maxEntries_ == 0 || entries_.size() <= maxEntries_) {
        return;
    }
    const auto excess = static_cast<std::ptrdiff_t>(entries_.size() - maxEntries_);
    entries_.erase(entries_.begin(), entries_.begin() + excess);
}

}
