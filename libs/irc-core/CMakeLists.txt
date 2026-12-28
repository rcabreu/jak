add_library(irc-core STATIC
    src/buffer.cpp
    src/channel.cpp
    src/command.cpp
    src/mention.cpp
    src/sasl.cpp
    src/session.cpp
    src/version.cpp
    src/watchdog.cpp
)

target_include_directories(irc-core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(irc-core
    PUBLIC
        irc-proto
    PRIVATE
        jak_options
)
