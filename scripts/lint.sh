#!/usr/bin/env bash
set -euo pipefail

mapfile -t FILES < <(find src tests -type f \( -name '*.cpp' -o -name '*.h' \) | sort)

if command -v clang-format >/dev/null 2>&1; then
    if [[ "${1:-}" == "--fix" ]]; then
        clang-format -i "${FILES[@]}"
        echo "Formatted ${#FILES[@]} C/C++ files."
    else
        clang-format --dry-run --Werror "${FILES[@]}"
        echo "clang-format check passed (${#FILES[@]} files)."
    fi
else
    echo "WARNING: clang-format not found; skipping format check."
fi

if command -v cppcheck >/dev/null 2>&1; then
    cppcheck --enable=warning,style,performance,portability --inline-suppr --error-exitcode=1 -I src src/
    echo "cppcheck passed."
else
    echo "WARNING: cppcheck not found; skipping static analysis."
fi
