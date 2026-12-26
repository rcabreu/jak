find_package(asio CONFIG REQUIRED)

add_library(irc-app-lib STATIC
    src/client.cpp
)

target_include_directories(irc-app-lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(irc-app-lib
    PUBLIC
        irc-tui
        irc-core
        irc-proto
    PRIVATE
        asio::asio
        jak_options
)

add_executable(irc-app
    src/main.cpp
)

target_link_libraries(irc-app PRIVATE
    irc-app-lib
    jak_options
)
