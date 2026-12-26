#!/usr/bin/env bash
# Mechanical checker for the loop. Fast first, slow later.
# This file is not edited during a slice.
set -euo pipefail
cd "$(dirname "$0")/.."

echo "== format =="
git ls-files '*.cpp' '*.hpp' '*.h' | xargs -r clang-format --dry-run --Werror

echo "== build (warnings are errors) =="
cmake --preset dev
cmake --build --preset dev

echo "== tests =="
ctest --preset dev --output-on-failure

echo "== build + tests with sanitizers =="
cmake --preset asan
cmake --build --preset asan
ctest --preset asan --output-on-failure

echo "OK: verify green"
