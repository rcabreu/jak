#!/usr/bin/env bash
# Checker mecánico del loop. Rápido primero, lento después.
# Este archivo no se edita durante un slice.
set -euo pipefail
cd "$(dirname "$0")/.."

echo "== format =="
git ls-files '*.cpp' '*.hpp' '*.h' | xargs -r clang-format --dry-run --Werror

echo "== build (warnings = errores) =="
cmake --preset dev
cmake --build --preset dev

echo "== tests =="
ctest --preset dev --output-on-failure

echo "== build + tests con sanitizers =="
cmake --preset asan
cmake --build --preset asan
ctest --preset asan --output-on-failure

echo "OK: verify en verde"
