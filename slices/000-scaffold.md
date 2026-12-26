# 000 C++23 CMake project

## Goal

Create the minimal C++23 CMake build, library targets, executable target, Catch2 test suite via vcpkg, presets, and formatter and linter configs so `./scripts/verify.sh` exits 0 end to end.

## Architecture and module boundaries

Every library compiles as a `STATIC` target with one header and one source file.
Compiler warnings (`-Wall -Wextra -Wpedantic -Werror`) and the C++23 standard live on one `INTERFACE` target named `jak_options`.

Target dependency graph, pointing downward only:

- `irc-proto` in `libs/irc-proto` links `PRIVATE jak_options`. It exposes `irc/proto/version.hpp` with `std::string_view irc::proto::name()`. Pure code, no IO, no TUI.
- `irc-core` in `libs/irc-core` links `PUBLIC irc-proto` and `PRIVATE jak_options`. It exposes `irc/core/version.hpp` with `std::string_view irc::core::name()`. No IO, no TUI.
- `irc-tui` in `libs/irc-tui` links `PUBLIC irc-core` and `PRIVATE jak_options`. It exposes `irc/tui/version.hpp` with `std::string_view irc::tui::name()`. Paints state only.
- `irc-app` in `apps/irc-app` builds the binary and links `PRIVATE irc-tui irc-core irc-proto jak_options`. Running `irc-app` prints a one-line banner and exits 0.
- `jak_tests` in `tests/` links `PRIVATE irc-tui irc-core irc-proto Catch2::Catch2WithMain jak_options` and registers Catch2 cases with `catch_discover_tests`.

## Observable acceptance criteria

1. `git ls-files '*.cpp' '*.hpp' '*.h' | xargs -r clang-format --dry-run --Werror` exits 0 with no diff output.
2. `.clang-format` enforces 4-space indentation, no tabs, and K&R brace placement via `BreakBeforeBraces: Attach`.
3. `.clang-tidy` enables `bugprone-*`, `clang-analyzer-*`, `modernize-*`, `performance-*`, `readability-*`, `bugprone-argument-comment`, and `readability-identifier-naming` for `camelCase` variables and `camelCase_` private class members.
4. `vcpkg.json` declares `catch2` in manifest mode.
5. `CMakePresets.json` uses schema version 3 for CMake 3.23 and newer. It defines `dev` and `asan` configure, build, and test presets using `Ninja` and `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`.
6. `cmake --preset dev && cmake --build --preset dev` compiles `irc-proto`, `irc-core`, `irc-tui`, `irc-app`, and `jak_tests` under C++23 with warnings treated as errors and exits 0.
7. `ctest --preset dev --output-on-failure` discovers and runs at least one Catch2 test and the `irc-app` smoke check, and exits 0.
8. `cmake --preset asan && cmake --build --preset asan && ctest --preset asan --output-on-failure` builds and passes all tests with `-fsanitize=address,undefined -fno-omit-frame-pointer` enabled and exits 0.
9. `irc-app` exits 0 when invoked directly and prints a non-empty status line.
10. Link boundaries point downward only. `irc-proto` does not link `irc-core` or `irc-tui`, and `irc-core` does not link `irc-tui`.
11. `./scripts/verify.sh` runs unmodified and prints `OK: verify green` with exit code 0.
12. `git status` is clean after `./scripts/verify.sh` completes because `build/` and `vcpkg_installed/` are listed in `.gitignore`.

## Acceptance tests

Commit the acceptance tests before writing implementation code. Do not edit these tests during implementation without human approval.

- `tests/hello_test.cpp` uses Catch2 v3.
  - Verifies C++23 compilation with `__cplusplus >= 202302L` and `std::expected` from `<expected>`.
  - Calls `irc::proto::name()`, `irc::core::name()`, and `irc::tui::name()` through their public headers and asserts each returns `"irc-proto"`, `"irc-core"`, and `"irc-tui"`.
- `tests/CMakeLists.txt` declares `jak_tests`, registers Catch2 tests via `catch_discover_tests(jak_tests)`, and registers a CTest smoke test `irc_app_smoke` that runs `$<TARGET_FILE:irc-app>` and requires exit code 0 with output matching `jak`.

## Files this slice may touch

- `slices/000-scaffold.md`
- `.gitignore`
- `.clang-format`, replacing the empty directory on disk
- `.clang-tidy`, replacing the empty directory on disk
- `vcpkg.json`, replacing the empty `.vcpkg.json` directory on disk
- `CMakeLists.txt`, replacing the empty directory on disk
- `CMakePresets.json`, replacing the empty directory on disk
- `libs/irc-proto/CMakeLists.txt`
- `libs/irc-proto/include/irc/proto/version.hpp`
- `libs/irc-proto/src/version.cpp`
- `libs/irc-core/CMakeLists.txt`
- `libs/irc-core/include/irc/core/version.hpp`
- `libs/irc-core/src/version.cpp`
- `libs/irc-tui/CMakeLists.txt`
- `libs/irc-tui/include/irc/tui/version.hpp`
- `libs/irc-tui/src/version.cpp`
- `apps/irc-app/CMakeLists.txt`
- `apps/irc-app/src/main.cpp`
- `tests/CMakeLists.txt`
- `tests/hello_test.cpp`

Files this slice must not edit:

- `scripts/verify.sh`
- `AGENTS.md`
- `loop/LOOP.md`

## Commit sequence

1. Commit `slices/000-scaffold.md`, `tests/CMakeLists.txt`, and `tests/hello_test.cpp` first so acceptance tests fail before implementation.
2. Commit build files, `vcpkg.json`, `CMakePresets.json`, `.clang-format`, `.clang-tidy`, `.gitignore`, libraries, and `irc-app`.

## Environment prerequisites

Running `./scripts/verify.sh` on this host requires two environment settings:

- `VCPKG_ROOT` must point to a bootstrapped vcpkg checkout, with network access on first run to fetch Catch2.
- `clang-format` must be on `PATH`. Homebrew LLVM 18.1.8 is installed at `/opt/homebrew/opt/llvm/bin`.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in one dedicated branch or worktree for slice 000, verified green before review and merge.
