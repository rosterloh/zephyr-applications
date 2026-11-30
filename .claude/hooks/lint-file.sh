#!/usr/bin/env bash
# PostToolUse (Edit|Write): check the edited file's formatting as CI does.
# Exit 2 sends the output back to Claude; the edit itself already happened.
set -uo pipefail
cd "$CLAUDE_PROJECT_DIR" || exit 0
f=$(jq -r '.tool_input.file_path // empty')
[ -f "$f" ] || exit 0
command -v mise >/dev/null || exit 0

case "$f" in
*.c | *.h | *.cpp | *.hpp) out=$(mise x -- clang-format --dry-run --Werror "$f" 2>&1) ;;
*.py) out=$(mise x -- ruff check "$f" 2>&1 && mise x -- ruff format --check "$f" 2>&1) ;;
*CMakeLists.txt | *.cmake)
	[ -f deps/zephyr/scripts/cmake/cmake_style.py ] || exit 0
	out=$(mise x -- python deps/zephyr/scripts/cmake/cmake_style.py "$f" 2>&1)
	;;
*) exit 0 ;;
esac || {
	echo "$out" | tail -40 >&2
	echo "Fix the formatting above (mise run format:c / format:py fix C and Python in place)." >&2
	exit 2
}
