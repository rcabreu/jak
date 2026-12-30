# 021 Unified TOML ~/.jakrc configuration

## Goal

Replace the YAML format of `~/.jakrc` with the unified TOML configuration schema already used by `--config <path>`. Keep the exact same filename (`~/.jakrc`), startup auto-connect behavior, precedence order (`defaults -> ~/.jakrc -> --config -> CLI flags`), and atomic auto-creation after connecting when `~/.jakrc` does not exist.

## Architecture and data shape

`apps/irc-app` owns `~/.jakrc` TOML loading, serialization, atomic persistence, and CLI config layering (`apps/irc-app/include/irc/app/jakrc.hpp`, `apps/irc-app/src/jakrc.cpp`, `apps/irc-app/src/cli.cpp`). `libs/irc-proto`, `libs/irc-core`, and `libs/irc-tui` stay untouched.

1. Unified TOML schema for `~/.jakrc`:
   - Uses the exact same sections and keys parsed by `parseConfigToml` / `loadConfigFile` (`tomlplusplus`):
     ```toml
     [server]
     host = "irc.undernet.org"
     port = 6697

     [identity]
     nick = "KojAK_"
     user = "kojak"
     real_name = "Alice Example"

     [tls]
     enabled = true
     ```
   - Because `~/.jakrc` is parsed by the unified TOML loader, optional `[server] auto_join`, `[tls]`, `[sasl]`, and `[ui]` settings in `~/.jakrc` work automatically too.

2. Simplified `apps/irc-app/include/irc/app/jakrc.hpp` and `apps/irc-app/src/jakrc.cpp`:
   - Remove the custom YAML parser (`parseJakrcYaml`, `formatJakrcYaml`, and all YAML helpers).
   - Provide `[[nodiscard]] std::string formatJakrcToml(const JakrcConfig &config);` emitting valid TOML with proper string escaping (`\\`, `\"`, `\n`, `\r`, `\t`).
   - Provide `[[nodiscard]] std::expected<AppConfig, ConfigDiagnostic> loadJakrcFile(const std::filesystem::path &path);` delegating to the unified TOML `loadConfigFile(path)`.
   - Keep `defaultJakrcPath()` returning `$HOME/.jakrc`, atomic `O_WRONLY | O_CREAT | O_EXCL` (`0600`) `saveJakrcIfMissing(path, config)` writing `formatJakrcToml(config)`, `jakrcFromConnectConfig`, and `connectAndPersistJakrc`.

3. Unified CLI layering (`apps/irc-app/src/cli.cpp`):
   - `resolveAppConfig` loads `~/.jakrc` (when present) via `loadJakrcFile` (TOML), then layers `--config <path>` (when requested), then applies CLI overrides, default port resolution, and default identity completion.
   - Update `cliUsageText()` so it describes `--config` layering over `~/.jakrc`.

## Observable acceptance criteria

1. `formatJakrcToml` emits valid TOML matching `parseConfigToml`, round-tripping all `JakrcConfig` fields including special characters.
2. `defaultJakrcPath()` resolves `$HOME/.jakrc` when `HOME` is set.
3. `loadJakrcFile` parses TOML `~/.jakrc` files via `tomlplusplus` and rejects invalid TOML or legacy YAML with typed `ConfigDiagnostic` errors.
4. `resolveAppConfig` applies `defaults -> ~/.jakrc -> --config -> CLI flags` cleanly and ignores a missing `~/.jakrc`.
5. Against `FakeIrcServer`, `connectAndPersistJakrc` creates a TOML `~/.jakrc` when absent, preserves an existing file, skips creation on failed connect, and supports zero-flag auto-connect on the next launch.
6. `libs/irc-proto`, `libs/irc-core`, `libs/irc-tui`, `vcpkg.json`, `scripts/verify.sh`, and `tests/support/*` remain untouched.
7. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/021-jakrc-toml.md`, `tests/CMakeLists.txt`, removal of `tests/jakrc_yaml_test.cpp`, and `tests/jakrc_toml_test.cpp` before implementation so the build fails on missing `formatJakrcToml`. Do not edit `tests/jakrc_toml_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/021-jakrc-toml.md`
- `apps/irc-app/include/irc/app/jakrc.hpp`
- `apps/irc-app/src/jakrc.cpp`
- `apps/irc-app/src/cli.cpp`
- `tests/CMakeLists.txt`
- `tests/jakrc_yaml_test.cpp` (removed)
- `tests/jakrc_toml_test.cpp` (added)

## Commit sequence

1. Commit `slices/021-jakrc-toml.md`, `tests/CMakeLists.txt`, removal of `tests/jakrc_yaml_test.cpp`, and new `tests/jakrc_toml_test.cpp` first so acceptance tests fail before implementation.
2. Commit `apps/irc-app` TOML `~/.jakrc` implementation and YAML parser removal.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/021-jakrc-toml` on branch `slice/021-jakrc-toml`.
