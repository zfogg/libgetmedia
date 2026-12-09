#!/usr/bin/env bash
set -euo pipefail
: "${DEFAULT_BRANCH:?}" "${GITHUB_SHA:?}" "${GITHUB_OUTPUT:?}"

fetch_head() {
	git fetch --no-tags origin "+refs/heads/$DEFAULT_BRANCH:refs/remotes/origin/$DEFAULT_BRANCH"
	git rev-parse "refs/remotes/origin/$DEFAULT_BRANCH"
}
stale() {
	printf 'stale=true\nrevision=%s\n' "$1" >>"$GITHUB_OUTPUT"
	printf 'A newer default-branch revision exists; leaving it to its own CI run.\n'
}
remote=$(fetch_head)
if [[ "$remote" != "$GITHUB_SHA" ]]; then
	stale "$remote"
	exit 0
fi

dprint fmt --incremental=false
dprint check --incremental=false
if [[ -f .template-manifest.json ]]; then python3 scripts/update-template-manifest.py; fi
git diff --check
if git diff --quiet; then
	printf 'stale=false\nrevision=%s\n' "$(git rev-parse HEAD)" >>"$GITHUB_OUTPUT"
	exit 0
fi
git config user.name 'github-actions[bot]'
git config user.email '41898282+github-actions[bot]@users.noreply.github.com'
git add -u
git commit -m 'style: format code with dprint'

for attempt in 1 2 3; do
	remote=$(fetch_head)
	if [[ "$remote" != "$GITHUB_SHA" ]]; then
		stale "$remote"
		exit 0
	fi
	if git push origin "HEAD:refs/heads/$DEFAULT_BRANCH"; then
		printf 'stale=false\nrevision=%s\n' "$(git rev-parse HEAD)" >>"$GITHUB_OUTPUT"
		exit 0
	fi
	printf 'Formatting push failed (attempt %s/3); checking the branch again.\n' "$attempt" >&2
done
printf 'Unable to push formatting changes after three attempts.\n' >&2
exit 1
