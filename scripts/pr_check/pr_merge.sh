#!/usr/bin/env bash
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)
#
# Pull requests in order, each through pr_check.sh on its branch merged with the main of that moment. Green: the result
# as a comment, the PR out of draft, its base set to main, merged with a merge commit. Red: the result as a comment,
# and stop. See README.md.
#
# Use: scripts/pr_check/pr_merge.sh <pr>...      (from a checkout of egdb-draughts; needs gh, logged in)
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
repo=$(gh repo view --json nameWithOwner --jq .nameWithOwner) || exit 1
for pr in "$@"; do
    br=$(gh pr view "$pr" --json headRefName --jq .headRefName) || exit 1
    echo "=== #$pr $br $(date +%H:%M)"
    res=$("$HERE/pr_check.sh" "$br" 2>&1); echo "$res"
    if [ "$(tail -1 <<<"$res")" = GREEN ]; then
        gh pr comment "$pr" --body "Local check (scripts/pr_check): \`$br\` merged with \`main\`, built from scratch, the six 6x6 databases up to 7 pieces built and verified, 1,500 positions and their moves against the full verified stores:
\`\`\`
$res
\`\`\`" > /dev/null
        gh pr ready "$pr" > /dev/null 2>&1
        # the REST API: gh pr edit --base fails on repositories with classic projects
        gh api -X PATCH "repos/$repo/pulls/$pr" -f base=main > /dev/null || { echo "RETARGET FAILED #$pr"; exit 1; }
        sleep 5
        gh pr merge "$pr" --merge || { echo "MERGE FAILED #$pr"; exit 1; }
        echo "MERGED #$pr"
    else
        gh pr comment "$pr" --body "Local check (scripts/pr_check): RED, not merged.
\`\`\`
$res
\`\`\`" > /dev/null
        echo "STOPPED at #$pr"; exit 1
    fi
done
echo "ALL MERGED"
