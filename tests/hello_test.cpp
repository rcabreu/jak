#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <string_view>

#include <irc/core/version.hpp>
#include <irc/proto/version.hpp>
#include <irc/tui/version.hpp>

TEST_CASE("C++23 standard library features compile and work", "[scaffold]") {
    static_assert(__cplusplus >= 202302L);
    std::expected<std::string_view, int> result{"ok"};
    REQUIRE(result.has_value());
    REQUIRE(*result == "ok");
}

TEST_CASE("Library public headers expose expected module names", "[scaffold]") {
    REQUIRE(irc::proto::name() == "irc-proto");
    REQUIRE(irc::core::name() == "irc-core");
    REQUIRE(irc::tui::name() == "irc-tui");
}
