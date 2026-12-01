#!/bin/sh
# Protect main on each repository named (default: this one), with two
# rulesets:
#
#   "main: through pull requests"  no direct push, no force push, no delete;
#       a change needs a pull request approved by a code owner, and only
#       admins may update main at all. Admins bypass this one for pull
#       requests only: the owner merges their own pull requests (GitHub does
#       not let anyone approve their own), but cannot push to main directly.
#   "main: build passes"  the CI job "build" must pass. Nobody bypasses it.
#
# GitHub offers rulesets on a public repository, or on a private one with a
# paid plan.
#
#   .github/protect-main.sh                   this repository
#   .github/protect-main.sh owner/a owner/b   those
#
# Running it again replaces the two rulesets.
set -eu
[ $# -gt 0 ] || set -- "$(gh repo view --json nameWithOwner --jq .nameWithOwner)"

prs='{
  "name": "main: through pull requests",
  "target": "branch",
  "enforcement": "active",
  "conditions": { "ref_name": { "include": ["~DEFAULT_BRANCH"], "exclude": [] } },
  "bypass_actors": [ { "actor_type": "RepositoryRole", "actor_id": 5, "bypass_mode": "pull_request" } ],
  "rules": [
    { "type": "deletion" },
    { "type": "non_fast_forward" },
    { "type": "update" },
    { "type": "pull_request", "parameters": {
        "required_approving_review_count": 1,
        "require_code_owner_review": true,
        "dismiss_stale_reviews_on_push": true,
        "require_last_push_approval": false,
        "required_review_thread_resolution": true } }
  ]
}'
build='{
  "name": "main: build passes",
  "target": "branch",
  "enforcement": "active",
  "conditions": { "ref_name": { "include": ["~DEFAULT_BRANCH"], "exclude": [] } },
  "bypass_actors": [],
  "rules": [
    { "type": "required_status_checks", "parameters": {
        "strict_required_status_checks_policy": false,
        "required_status_checks": [ { "context": "build" } ] } }
  ]
}'

for repo; do
    for id in $(gh api "repos/$repo/rulesets" --jq '.[] | select(.name | startswith("main: ")) | .id'); do
        gh api -X DELETE "repos/$repo/rulesets/$id" > /dev/null
    done
    echo "$prs" | gh api -X POST "repos/$repo/rulesets" --input - > /dev/null
    echo "$build" | gh api -X POST "repos/$repo/rulesets" --input - > /dev/null
    echo "main is protected on $repo:"
    gh api "repos/$repo/rulesets" --jq '.[] | "  " + .name'
done
