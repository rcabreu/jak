#pragma once

#include <string>
#include <string_view>

namespace irc::tui {

[[nodiscard]] std::string formatOsc52Copy(std::string_view text);

}
