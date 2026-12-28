#include <irc/tui/clipboard.hpp>

#include <string>
#include <string_view>

#include <irc/core/sasl.hpp>

namespace irc::tui {

std::string formatOsc52Copy(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    return "\x1b]52;c;" + irc::core::base64Encode(text) + "\x07";
}

}
