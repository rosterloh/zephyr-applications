#!/usr/bin/env bash
# Stop: before Claude ends a turn with firmware changes, run lint and the
# twister suites of the affected apps, as CI does. Exit 2 blocks the stop and
# sends the failure back. Each change set is checked once; a second stop with
# the same failing change set is let through so the failure can be reported.
set -uo pipefail
cd "$CLAUDE_PROJECT_DIR" || exit 0
input=$(cat)
command -v mise >/dev/null && [ -d deps/zephyr ] || exit 0

base=$(git merge-base HEAD origin/main 2>/dev/null) || exit 0
changed=$({
	git diff --name-only "$base"
	git ls-files --others --exclude-standard
} | sort -u)
apps=$(echo "$changed" | scripts/ci/affected-apps.sh | tr '\n' ' ')
[ -n "${apps// /}" ] || exit 0

# Doc and agent-config edits don't invalidate a pass (affected-apps.sh ignores them too).
skip=(':!*.md' ':!docs' ':!.agents' ':!.claude' ':!tests')
hash=$({
	git diff "$base" -- . "${skip[@]}"
	git ls-files --others --exclude-standard -z -- . "${skip[@]}" | xargs -0r cat
} | sha256sum | cut -c1-16)
mkdir -p logs
[ "$(cat logs/stop-check.pass 2>/dev/null)" = "$hash" ] && exit 0
if [ "$(echo "$input" | jq -r .stop_hook_active)" = true ] &&
	[ "$(cat logs/stop-check.fail 2>/dev/null)" = "$hash" ]; then
	exit 0
fi

log=logs/stop-check.log
if mise run lint >"$log" 2>&1 && mise run test --runnable $apps >>"$log" 2>&1; then
	echo "$hash" >logs/stop-check.pass
	exit 0
fi
echo "$hash" >logs/stop-check.fail
{
	echo "Lint or twister failed for: $apps (full log: $log)"
	tail -60 "$log"
} >&2
exit 2
