#!/bin/bash
# Test this exact commit before promotion to the single protected branch.
set -euo pipefail
sha=$(git rev-parse HEAD)
tag="verify/$sha"
parent=$(git rev-parse HEAD^)
test "$parent" = "$(git ls-remote origin refs/heads/main | cut -f1)"
test -z "$(git ls-remote origin "refs/tags/$tag")"
git push origin "$sha:refs/tags/$tag"
cleanup() {
  if [[ "$(git ls-remote origin "refs/tags/$tag" | cut -f1)" == "$sha" ]]; then
    git push origin ":refs/tags/$tag"
  fi
}
trap cleanup EXIT
api='repos/{owner}/{repo}/actions'
run=$(gh api -X POST -H 'X-GitHub-Api-Version: 2026-03-10' \
  "$api/workflows/trivy.yml/dispatches" -f ref="$tag" --jq .workflow_run_id)
if [[ ! "$run" =~ ^[1-9][0-9]*$ ]]; then
  echo 'MAX-V04: no validation run for the proposed commit' >&2
  exit 1
fi
gh run watch "$run" --exit-status --interval 10 > /dev/null || { gh run view "$run"; exit 1; }
if ! gh api "$api/runs/$run" | jq -e --arg sha "$sha" --arg tag "$tag" --argjson id "$run" '
  .id == $id and .head_sha == $sha and .head_branch == $tag and
  .path == ".github/workflows/trivy.yml" and .event == "workflow_dispatch" and
  .status == "completed" and .conclusion == "success"' >/dev/null; then
  echo 'MAX-V05: validation result did not match the requested workflow, commit and tag' >&2
  exit 1
fi
test "$parent" = "$(git ls-remote origin refs/heads/main | cut -f1)"
git push origin "$sha:refs/heads/main"
