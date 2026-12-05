#!/bin/sh
# Publish SITE_DIR on GitHub Pages: origin's gh-pages branch, one commit that replaces the last.
#   tools/publish_pages.sh build/site      (make pages)
set -e
SITE="$(cd "$1" && pwd)"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
URL="$(git -C "$ROOT" remote get-url origin)"
REV="$(git -C "$ROOT" rev-parse --short HEAD)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
cp -R "$SITE"/. "$TMP"/
touch "$TMP/.nojekyll"
cd "$TMP"
git init -q -b gh-pages
git add -A
SIGN="$(git -C "$ROOT" config --get commit.gpgsign || echo false)"   # (as the repository signs its own)
git -c commit.gpgsign="$SIGN" commit -q -m "Site from $REV"
git push -q -f "$URL" gh-pages
echo "published $SITE to gh-pages ($REV)"
