#!/usr/bin/env sh
# Creates dist/serpent-arena-<version>.zip with the committed repository
# contents (the "zip with the repo contents" required for submission).
# Only committed files are included, so build output never leaks in.
set -eu

cd "$(dirname "$0")/.."

if ! git rev-parse --verify HEAD >/dev/null 2>&1; then
    echo "error: no commits yet - commit your work first" >&2
    exit 1
fi
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "warning: uncommitted changes are NOT included in the archive" >&2
fi

version=$(sed -n 's/^ *VERSION \([0-9.]*\)$/\1/p' CMakeLists.txt | head -n 1)
mkdir -p dist
archive="dist/serpent-arena-${version:-dev}.zip"
git archive --format=zip --prefix="serpent-arena/" -o "$archive" HEAD
echo "created $archive"
