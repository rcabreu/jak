find_package(Catch2 3 CONFIG REQUIRED)
include(Catch)

add_executable(jak_tests
    hello_test.cpp
    parser_test.cpp
)

target_link_libraries(jak_tests PRIVATE
    irc-tui
    irc-core
    irc-proto
    Catch2::Catch2WithMain
    jak_options
)

catch_discover_tests(jak_tests)

add_test(NAME irc_app_smoke COMMAND $<TARGET_FILE:irc-app>)
set_tests_properties(irc_app_smoke PROPERTIES PASS_REGULAR_EXPRESSION "jak")
