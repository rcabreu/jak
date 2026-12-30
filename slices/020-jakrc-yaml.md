# 020 YAML ~/.jakrc configuration and auto-creation

## Goal

Introduce a YAML configuration file at `~/.jakrc` storing the user's default `nickname`, `ident`, `realname`, and `server` (plus optional `port` and `tls`). When `~/.jakrc` exists on startup, load it automatically to connect unless overridden by CLI flags; when `~/.jakrc` does not yet exist, create it automatically after connecting to a server using the connected session's details.

## Architecture and data shape

`apps/irc-app` owns the pure YAML parser/serializer and filesystem persistence (`apps/irc-app/include/irc/app/jakrc.hpp`, `src/jakrc.cpp`, added to `apps/irc-app/CMakeLists.txt`), `resolveAppConfig` layering (`apps/irc-app/include/irc/app/cli.hpp`, `src/cli.cpp`), and interactive startup wiring (`apps/irc-app/src/main.cpp`). `libs/irc-proto`, `libs/irc-core`, and `libs/irc-tui` stay completely untouched.

1. Pure YAML codec and file persistence in `apps/irc-app` (`apps/irc-app/include/irc/app/jakrc.hpp`, `src/jakrc.cpp`, `apps/irc-app/CMakeLists.txt`):
   - `struct JakrcConfig`:
     - `std::string nickname;`
     - `std::string ident;`
     - `std::string realname;`
     - `std::string server;`
     - `std::optional<std::uint16_t> port;`
     - `std::optional<bool> tls;`
   - `[[nodiscard]] std::optional<std::filesystem::path> defaultJakrcPath();` returns `$HOME/.jakrc` (or `std::nullopt` when `HOME` is unset/empty).
   - `[[nodiscard]] std::expected<JakrcConfig, ConfigDiagnostic> parseJakrcYaml(std::string_view yamlText);` parses flat YAML key-value mappings (`nickname`, `ident`, `realname`, `server`, `port`, `tls`) with comments, blank lines, optional `---`/`...` markers, single-quoted and double-quoted strings, integer port validation (`1..65535`), and boolean validation (`true`/`false`), returning typed `ConfigError::ParseError` or `ConfigError::InvalidValue` on malformed input.
   - `[[nodiscard]] std::string formatJakrcYaml(const JakrcConfig &config);` emits clean YAML with safe quoting for special characters.
   - `[[nodiscard]] std::expected<JakrcConfig, ConfigDiagnostic> loadJakrcFile(const std::filesystem::path &path);`
   - `[[nodiscard]] std::expected<bool, ConfigDiagnostic> saveJakrcIfMissing(const std::filesystem::path &path, const JakrcConfig &config);` writes the YAML file only when `path` does not already exist (returns `true` if created, `false` if already present).
   - `[[nodiscard]] JakrcConfig jakrcFromConnectConfig(const ConnectConfig &config);`
   - `[[nodiscard]] std::expected<void, ConnectError> connectAndPersistJakrc(IrcClient &client, ConnectConfig config, const std::optional<std::filesystem::path> &jakrcPath);` connects `client` and, on success, invokes `saveJakrcIfMissing` if `jakrcPath` is provided.

2. CLI config resolution precedence (`apps/irc-app/include/irc/app/cli.hpp`, `src/cli.cpp`):
   - Extend `resolveAppConfig` with defaulted `const std::optional<std::filesystem::path> &jakrcPath = std::nullopt`.
   - Precedence order (lowest to highest): built-in defaults -> existing `jakrcPath` YAML (skipped silently when file does not exist; error if file exists and fails to parse) -> `--config <toml>` -> CLI flags -> default port/identity completion.
   - Update `cliUsageText()` to mention `~/.jakrc`.

3. Startup auto-connect and auto-creation (`apps/irc-app/src/main.cpp`):
   - In `main()`, pass `defaultJakrcPath()` into `resolveAppConfig(*parsed, jakrcPath)`.
   - In `runInteractive()`, connect via `connectAndPersistJakrc(client, std::move(connection), jakrcPath)` so `~/.jakrc` is automatically created after the first successful connection when missing, and also persist after a successful `/server` switch if `~/.jakrc` still does not exist.

## Observable acceptance criteria

1. `parseJakrcYaml` and `formatJakrcYaml` cleanly parse and round-trip `nickname`, `ident`, `realname`, `server`, `port`, and `tls` (including comments, quotes, and special characters) and reject malformed YAML, invalid ports, invalid booleans, and unknown keys with typed `ConfigDiagnostic` errors.
2. `defaultJakrcPath()` resolves `$HOME/.jakrc` when `HOME` is set.
3. `resolveAppConfig` loads defaults from an existing `jakrc` file, allows CLI flags to override individual fields, silently ignores a missing `jakrc` file, and surfaces parse errors on a malformed existing `jakrc` file.
4. Against `FakeIrcServer`, `connectAndPersistJakrc` automatically creates a missing `jakrc` file with YAML matching the connected server and identity, does not overwrite an existing `jakrc` file, does not create a file on failed connect, and allows a subsequent launch with zero CLI flags to auto-connect from the generated `jakrc`.
5. `libs/irc-proto`, `libs/irc-core`, `libs/irc-tui`, `vcpkg.json`, `scripts/verify.sh`, `tests/support/*`, and all existing test files remain untouched.
6. `./scripts/verify.sh` exits 0 unmodified in both `dev` and `asan` presets.

## Acceptance tests

Commit `slices/020-jakrc-yaml.md`, `tests/jakrc_yaml_test.cpp`, and the `tests/CMakeLists.txt` entry before implementation so the build fails on missing `irc/app/jakrc.hpp`. Do not edit `tests/jakrc_yaml_test.cpp` during implementation without human approval.

## Files this slice may touch

- `slices/020-jakrc-yaml.md`
- `apps/irc-app/CMakeLists.txt`
- `apps/irc-app/include/irc/app/jakrc.hpp`
- `apps/irc-app/src/jakrc.cpp`
- `apps/irc-app/include/irc/app/cli.hpp`
- `apps/irc-app/src/cli.cpp`
- `apps/irc-app/src/main.cpp`
- `tests/CMakeLists.txt`
- `tests/jakrc_yaml_test.cpp`

## Commit sequence

1. Commit `slices/020-jakrc-yaml.md`, `tests/CMakeLists.txt`, and `tests/jakrc_yaml_test.cpp` first so acceptance tests fail before implementation.
2. Commit `apps/irc-app` implementation files.

## Budget and stop rules

- Maximum of 5 attempts.
- Stop and escalate if the same error repeats 3 times.
- Time budget of 30 minutes wall clock for implementation and verification.
- Work in worktree `.worktrees/020-jakrc-yaml` on branch `slice/020-jakrc-yaml`.
