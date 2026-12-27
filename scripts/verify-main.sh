#!/bin/bash
# Test this exact commit before promotion to the single protected branch.
set -euo pipefail
sha=$(git rev-parse HEAD)
tag="verify/$sha"
test "$(git rev-parse HEAD^)" = "$(git ls-remote origin refs/heads/main | cut -f1)"
git push origin "$sha:refs/tags/$tag"
cleanup() {
  if [[ "$(git ls-remote origin "refs/tags/$tag" | cut -f1)" == "$sha" ]]; then
    git push origin ":refs/tags/$tag"
  fi
}
trap cleanup EXIT
gh workflow run trivy.yml --ref "$tag"
for attempt in {1..30}; do
  run=$(gh run list --workflow trivy.yml --event workflow_dispatch --commit "$sha" --json databaseId,headBranch \
    --jq ".[] | select(.headBranch==\"$tag\") | .databaseId" | head -1)
  if [[ -n "$run" ]]; then
    gh run watch "$run" --exit-status --interval 10 > /dev/null || { gh run view "$run"; exit 1; }
    git push origin "$sha:refs/heads/main"
    exit 0
  fi
  sleep 5
done
echo 'MAX-V04: no validation run for the proposed commit' >&2
exit 1
