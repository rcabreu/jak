add_executable(irc-app
    src/main.cpp
)

target_link_libraries(irc-app PRIVATE
    irc-tui
    irc-core
    irc-proto
    jak_options
)
