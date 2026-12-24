#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 GHOSTDAD
# Publish the site (GitHub Pages, branch gh-pages) from committed code: the browser emulator, and the web installer
# when a tested package is given.
#   web/publish.sh                               the front page and the emulator
#   web/publish.sh build/firmware.fwsc VERSION   and the installer with this package
# Needs one ./build.sh before (build/gen) and Emscripten (. ~/emsdk/emsdk_env.sh).
set -e
cd "$(dirname "$0")/.."
[ -z "$(git status --porcelain)" ] || { echo "publish: commit first (the site must match the public source)"; exit 1; }
git fetch -q origin
[ -z "$(git log origin/main..HEAD --oneline)" ] || { echo "publish: push first (the source must be public)"; exit 1; }
[ $# -eq 0 ] || [ $# -eq 2 ] || { echo "usage: web/publish.sh [PACKAGE VERSION]"; exit 1; }
sh web/emu/build.sh
SITE=$(mktemp -d)
if [ $# -eq 2 ]; then
    python3 web/make_site.py "$1" "$2" "$SITE"
else
    python3 web/make_site.py --emu-only "$SITE"
fi
touch "$SITE/.nojekyll"
REV=$(git rev-parse --short HEAD)
# a commit of the site alone, on top of the last one, without touching the working tree
export GIT_INDEX_FILE="$SITE.index"
git --work-tree="$SITE" add -f -A .
TREE=$(git write-tree)
unset GIT_INDEX_FILE
PARENT=$(git rev-parse -q --verify refs/remotes/origin/gh-pages || true)
C=$(git commit-tree "$TREE" ${PARENT:+-p "$PARENT"} -m "Site from $REV${2:+, installer $2}")
git push origin "$C:refs/heads/gh-pages"
