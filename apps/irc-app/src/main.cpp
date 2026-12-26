#include <iostream>

#include <irc/core/version.hpp>
#include <irc/proto/version.hpp>
#include <irc/tui/version.hpp>

int main() {
    std::cout << "jak (" << irc::proto::name() << ", " << irc::core::name() << ", "
              << irc::tui::name() << ")\n";
    return 0;
}
