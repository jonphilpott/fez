#!/bin/sh
# Remakes the manual's sound clips, docs/audio/*.mp3, by playing the code printed in the chapters (tools/clips.c).
# Run it after changing code in a lesson or a recipe, or the cue list docs/audio/clips.txt, then `make manual` (which embeds
# the clips in the page). Needs ffmpeg with the lame MP3 encoder.
set -e
cd "$(dirname "$0")/.."
command -v ffmpeg >/dev/null 2>&1 || { echo "clips.sh: ffmpeg is needed" >&2; exit 1; }
make clips
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
build/clips docs/audio/clips.txt "$t" docs/chapters/*.html
rm -f docs/audio/*.mp3 # so a clip taken off the list does not stay behind
for w in "$t"/*.wav; do
  # -q:a 7: variable bit rate, small enough to embed. No tags or dates, so the same sound gives the same file.
  ffmpeg -loglevel error -i "$w" -codec:a libmp3lame -q:a 7 -map_metadata -1 -fflags +bitexact "docs/audio/$(basename "$w" .wav).mp3"
done
du -ch docs/audio/*.mp3 | tail -1
