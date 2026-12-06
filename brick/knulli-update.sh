#!/bin/sh
# Update FEZ: a KNULLI port that downloads the newest FEZ release for KNULLI from GitHub and installs it over the
# FEZ already in this Ports folder. Needs Wi-Fi. Start it from Ports like a game; the screen stays black for a few
# seconds, then you are back in the Ports list. Start FEZ from there: its MENU tab shows the version. When it installs
# something or fails, what happened is in update.txt next to this script; a run that finds FEZ up to date writes
# nothing to the card. (It does not start FEZ itself: chained from here, FEZ hung with a black screen.)
#
# What it does, in order:
#   1. asks GitHub for the latest release of REPO and finds its FEZ-knulli zip
#   2. stops if that version is already installed (.data/FEZ/version.txt)
#   3. downloads the zip to /tmp and checks it holds ports/FEZ.sh and ports/.data/FEZ/fez
#   4. keeps the old program as .data/FEZ.old (to go back: rename it to .data/FEZ)
#   5. copies the new files in, keeping your FEZ.sh if you changed it (the new one is saved as FEZ.sh.new)
#   6. last of all, replaces this script with the release's own Update FEZ.sh, if that one differs
#
# REPO is where the releases come from: jonphilpott/fez is FEZ's own page.
REPO=jonphilpott/fez

PORTS="$(cd "$(dirname "$0")" && pwd)"
# The log is written in /tmp (memory) and copied to the card only when something was installed or went wrong. On a
# Brick, writing to the card (exFAT through FUSE) now and then hung the whole handheld, and nobody knows why yet, so
# the common run, already up to date, does not write to the card at all.
LOG=/tmp/fez-update.txt
TMP=/tmp/fez-update
exec > "$LOG" 2>&1
echo "FEZ update from $REPO, $(date)"
keep_log() { rm -f "$PORTS/update.txt"; cp "$LOG" "$PORTS/update.txt"; sync; }   # a new file, never one rewritten
fail() { echo "FAILED: $1"; keep_log; rm -rf "$TMP"; exit 1; }

# 1) the latest release and its KNULLI zip
API="$(curl -fsSL "https://api.github.com/repos/$REPO/releases/latest")" || fail "no answer from GitHub (is Wi-Fi on?)"
TAG="$(echo "$API" | grep -o '"tag_name": *"[^"]*"' | head -n 1 | sed 's/.*"\([^"]*\)"$/\1/')"
URL="$(echo "$API" | grep -o 'https://[^"]*FEZ-knulli-[^"]*\.zip' | head -n 1)"
[ -n "$TAG" ] && [ -n "$URL" ] || fail "the latest release has no FEZ-knulli zip"
echo "latest: $TAG"

# 2) already up to date?
if [ "$(cat "$PORTS/.data/FEZ/version.txt" 2>/dev/null)" = "$TAG" ]; then
  echo "already installed"
  exit 0
fi

# 3) download and check
rm -rf "$TMP" && mkdir -p "$TMP/x" || fail "cannot use $TMP"
curl -fsSL "$URL" -o "$TMP/fez.zip" || fail "download failed: $URL"
if command -v unzip > /dev/null; then unzip -q -o "$TMP/fez.zip" -d "$TMP/x" || fail "the zip is damaged"
else python3 -m zipfile -e "$TMP/fez.zip" "$TMP/x" || fail "the zip is damaged (and there is no unzip)"; fi
NEW="$TMP/x/ports"
[ -f "$NEW/FEZ.sh" ] && [ -f "$NEW/.data/FEZ/fez" ] || fail "the zip does not hold ports/FEZ.sh and ports/.data/FEZ/fez"

# 4) keep the old program
if [ -d "$PORTS/.data/FEZ" ]; then
  rm -rf "$PORTS/.data/FEZ.old"
  cp -a "$PORTS/.data/FEZ" "$PORTS/.data/FEZ.old" || fail "cannot back up .data/FEZ"
fi

# 5) install: the program files, the launchers, and the version it came from
mkdir -p "$PORTS/.data/FEZ"
for f in "$NEW/.data/FEZ/"*; do cp -f "$f" "$PORTS/.data/FEZ/" || fail "cannot copy $(basename "$f")"; done
chmod +x "$PORTS/.data/FEZ/fez" "$PORTS/.data/FEZ/probe" 2>/dev/null
if [ -f "$PORTS/FEZ.sh" ] && [ -f "$PORTS/.data/FEZ.old/FEZ.sh.installed" ] && ! cmp -s "$PORTS/FEZ.sh" "$PORTS/.data/FEZ.old/FEZ.sh.installed"; then
  cp -f "$NEW/FEZ.sh" "$PORTS/FEZ.sh.new"
  echo "your FEZ.sh was changed by hand, so it was kept; the new one is FEZ.sh.new"
else
  cp -f "$NEW/FEZ.sh" "$PORTS/FEZ.sh"
fi
cp -f "$NEW/FEZ.sh" "$PORTS/.data/FEZ/FEZ.sh.installed"   # to tell next time whether FEZ.sh was edited
[ -f "$NEW/FEZ Probe.sh" ] && cp -f "$NEW/FEZ Probe.sh" "$PORTS/FEZ Probe.sh"
chmod +x "$PORTS/FEZ.sh" "$PORTS/FEZ Probe.sh" 2>/dev/null
echo "$TAG" > "$PORTS/.data/FEZ/version.txt"
echo "installed $TAG"

# 6) this script itself. sh reads a script as it runs, so the running file must not be rewritten: the new one is
#    copied beside it, the old one removed (sh keeps reading its open copy) and the new one renamed into place. The
#    braces make sh read this whole block before running any of it.
{
  SELF="$PORTS/$(basename "$0")"
  if [ -f "$NEW/Update FEZ.sh" ] && ! cmp -s "$NEW/Update FEZ.sh" "$SELF"; then
    cp -f "$NEW/Update FEZ.sh" "$SELF.new" && rm -f "$SELF" && mv "$SELF.new" "$SELF" && chmod +x "$SELF" \
      && echo "updated Update FEZ itself" || echo "could not update Update FEZ itself (the new one may be $SELF.new)"
  fi
  keep_log
  rm -rf "$TMP"
  exit 0
}
