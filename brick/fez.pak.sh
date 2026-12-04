#!/bin/sh
# Launch script for the FEZ pak. Patches and recordings go to FEZ/ on the card (the app uses $HOME/FEZ), so they are easy to find
# from a computer. The log (fez.log) is next to the app: look there first if it does not start.
cd "$(dirname "$0")" || exit 1
export HOME="${SDCARD_PATH:-/mnt/SDCARD}"
# FEZ does not read the Brick's slide switch here (no FEZ_SWITCH): the stock firmware and NextUI use it to mute the speaker, and
# that happens whatever FEZ does. Only the KNULLI launcher takes the switch over (brick/knulli-fez.sh).
./fez --brick > fez.log 2>&1
