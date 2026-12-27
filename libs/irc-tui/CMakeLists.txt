find_package(ftxui CONFIG REQUIRED)

add_library(irc-tui STATIC
    src/theme.cpp
    src/version.cpp
    src/view.cpp
)

target_include_directories(irc-tui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(irc-tui
    PUBLIC
        irc-core
    PRIVATE
        ftxui::dom
        ftxui::screen
        jak_options
)
