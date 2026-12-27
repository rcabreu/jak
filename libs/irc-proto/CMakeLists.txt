add_library(irc-proto STATIC
    src/ctcp.cpp
    src/message.cpp
    src/version.cpp
)

target_include_directories(irc-proto PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(irc-proto PRIVATE
    jak_options
)
