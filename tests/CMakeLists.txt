find_package(asio CONFIG REQUIRED)
find_package(Catch2 3 CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
include(Catch)

add_library(jak_fake_server STATIC
    support/fake_irc_server.cpp
)

target_include_directories(jak_fake_server PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/support
)

target_link_libraries(jak_fake_server
    PUBLIC
        irc-proto
    PRIVATE
        asio::asio
        OpenSSL::SSL
        OpenSSL::Crypto
        jak_options
)

add_executable(jak_tests
    hello_test.cpp
    parser_test.cpp
    fake_server_test.cpp
    connect_test.cpp
    join_privmsg_test.cpp
    tui_skeleton_test.cpp
    windows_test.cpp
    nicklist_topic_test.cpp
    tls_sasl_test.cpp
    config_themes_test.cpp
    ctcp_test.cpp
    interactive_app_test.cpp
    status_diagnostics_test.cpp
    whois_test.cpp
    text_copy_test.cpp
    nicklist_scroll_test.cpp
    mention_alert_test.cpp
    connection_liveness_test.cpp
    startup_banners_test.cpp
    bitchx_commands_test.cpp
    jakrc_yaml_test.cpp
)

target_link_libraries(jak_tests PRIVATE
    irc-app-lib
    irc-tui
    irc-core
    irc-proto
    jak_fake_server
    asio::asio
    Catch2::Catch2WithMain
    jak_options
)

catch_discover_tests(jak_tests)

add_test(NAME irc_app_smoke COMMAND $<TARGET_FILE:irc-app>)
set_tests_properties(irc_app_smoke PROPERTIES PASS_REGULAR_EXPRESSION "jak")
