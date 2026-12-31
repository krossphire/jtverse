#!/usr/bin/env bash
# JTverse upstream sync helper (GPL-3)
# Usage: tools/sync-upstream.sh [--wsjtz <tag>] [--dry-run]
# Safely fetches upstream WSJT-Z / WSJT-X tags into isolated namespaces (no tag collision,
# no auto-push) and prepares a merge branch or dry-run conflict report.
set -euo pipefail

DRY_RUN=0
TARGET_TAG=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --dry-run) DRY_RUN=1; shift ;;
    --wsjtz) TARGET_TAG="$2"; shift 2 ;;
    -h|--help)
      echo "Usage: $0 [--wsjtz <tag>] [--dry-run]"
      exit 0 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
  esac
done

BRANCH=$(git rev-parse --abbrev-ref HEAD)
if [[ "$DRY_RUN" -eq 0 ]]; then
  if [[ "$BRANCH" == "main" || "$BRANCH" == "upstream-wsjtz" ]]; then
    echo "Refusing to run on protected branch '$BRANCH'. Create a worktree/branch first." >&2
    exit 1
  fi
  if [[ -n "$(git status --porcelain)" ]]; then
    echo "Working tree is dirty. Commit or stash changes first." >&2
    exit 1
  fi
fi

# Ensure remotes exist with tagOpt=--no-tags and pushurl=DISABLED
ensure_remote() {
  local name="$1" url="$2"
  if ! git remote get-url "$name" >/dev/null 2>&1; then
    git remote add --no-tags "$name" "$url"
  fi
  git config "remote.$name.tagOpt" --no-tags
  git remote set-url --push "$name" DISABLED
}

ensure_remote wsjt-z https://github.com/sq9fve/wsjt-z.git
ensure_remote wsjt-x https://github.com/WSJTX/wsjtx.git

echo "Fetching WSJT-Z tags into refs/tags-wsjtz/* ..."
git fetch --no-tags wsjt-z '+refs/tags/*:refs/tags-wsjtz/*'
echo "Fetching WSJT-X tags into refs/tags-wsjtx/* ..."
git fetch --no-tags wsjt-x '+refs/tags/*:refs/tags-wsjtx/*'

if [[ -z "$TARGET_TAG" ]]; then
  TARGET_TAG=$(git for-each-ref --sort=-v:refname --format='%(refname:short)' refs/tags-wsjtz/ | grep -E '^tags-wsjtz/v2.' | head -n 1 || true)
  TARGET_TAG="${TARGET_TAG#tags-wsjtz/}"
fi

if [[ -z "$TARGET_TAG" ]]; then
  echo "No WSJT-Z v2.* tag found." >&2
  exit 1
fi

REF="refs/tags-wsjtz/$TARGET_TAG"
COMMIT=$(git rev-parse "$REF^{commit}")
echo "Target WSJT-Z tag: $TARGET_TAG ($COMMIT)"

if git merge-base --is-ancestor "$COMMIT" HEAD; then
  echo "Already integrated: $TARGET_TAG is an ancestor of HEAD."
  exit 0
fi

if [[ "$DRY_RUN" -eq 1 ]]; then
  echo "=== Dry-run merge-tree vs $TARGET_TAG ==="
  set +e
  OUT=$(git merge-tree --write-tree --name-only HEAD "$COMMIT" 2>&1)
  RC=$?
  set -e
  echo "$OUT"
  if [[ "$RC" -eq 0 ]]; then
    echo "Dry-run merge clean (0 conflicts)."
  else
    echo "Dry-run merge has conflicts (exit $RC)."
  fi
  exit 0
fi

SYNC_BRANCH="sync/wsjtz-$TARGET_TAG"
echo "Creating branch $SYNC_BRANCH and starting merge (no-commit, zdiff3)..."
git checkout -b "$SYNC_BRANCH"
set +e
git -c merge.conflictStyle=zdiff3 merge --no-ff --no-commit "$COMMIT"
RC=$?
set -e
echo "=== Merge status ==="
git status -sb
echo "=== Hook files touched by merge ==="
git diff --name-only --diff-filter=U || true
echo "Review all JTVERSE-HOOK markers (especially Modulator/Modulator.cpp) before committing."
exit $RC
