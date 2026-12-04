#!/bin/sh
# KNULLI launcher for FEZ. KNULLI lists every .sh in /userdata/roms/ports under Ports; the program itself lives in
# .data/FEZ next to this script (KNULLI hides .data from the game list). Patches and recordings go to /userdata/FEZ/
# (the app uses $HOME/FEZ), which is the top of the SHARE partition, so they are easy to find from a computer.
# If it does not start, look at .data/FEZ/fez.log.
cd "$(dirname "$(readlink -f "$0")")/.data/FEZ" || exit 1
export HOME=/userdata
# A and B: FEZ swaps them by default, because the Brick's stock firmware reports them swapped. If A and B feel backwards
# under KNULLI, change the 1 to 0. (The FEZ Probe port shows which number each button sends.)
export FEZ_PAD_SWAP=1
# The Brick's slide switch is GPIO pin 243 (1 engaged). If the system has it, FEZ reads it as the register SW, and SWMODE
# picks what flipping it does. Other devices have no such file, and FEZ then has no switch.
SW=/sys/class/gpio/gpio243/value
[ -r "$SW" ] && export FEZ_SWITCH="$SW"

# KNULLI also acts on the switch (system.toggleswitch.mode: mute by default, which would silence FEZ). While FEZ runs the
# switch belongs to FEZ: the mode is changed to one that leaves the sound alone, and put back when FEZ quits.
# toggle-switch re-reads the mode on every flip. The mode used is custom where KNULLI has it (it runs
# /userdata/system/switch-custom.sh, and does nothing without one). KNULLI releases up to 20260511 have no custom: there
# an unknown mode turns back into mute, so rgboff (the switch turns the LEDs off) is used instead.
# The old mode is kept in switch-mode.saved until FEZ quits, so if the Brick loses power while FEZ runs, the next start
# still restores the right one. What happened is written to launch.log.
SAVED=switch-mode.saved
if [ -n "${FEZ_SWITCH:-}" ] && command -v knulli-settings-get > /dev/null && command -v toggle-switch > /dev/null; then
  [ -f "$SAVED" ] || knulli-settings-get system.toggleswitch.mode > "$SAVED"
  FEZ_MODE=rgboff
  grep -q custom "$(command -v toggle-switch)" && FEZ_MODE=custom
  [ "$(cat "$SW")" = 1 ] && toggle-switch disable      # engaged at start: undo KNULLI's action (unmute) before FEZ plays
  knulli-settings-set system.toggleswitch.mode "$FEZ_MODE"
  echo "switch: KNULLI mode $(cat "$SAVED") set to $FEZ_MODE while FEZ runs; switch now $(cat "$SW")" > launch.log
else
  echo "switch: not taken over (FEZ_SWITCH='${FEZ_SWITCH:-}')" > launch.log
fi

./fez --brick > fez.log 2>&1

if [ -f "$SAVED" ]; then                                # give the switch back to KNULLI as it was
  [ "$(cat "$SW")" = 1 ] && toggle-switch disable      # still engaged: undo FEZ's mode first (rgboff: LEDs back on)
  knulli-settings-set system.toggleswitch.mode "$(cat "$SAVED")"
  [ "$(cat "$SW")" = 1 ] && toggle-switch enable       # and do KNULLI's own action again (mute)
  rm -f "$SAVED"
fi
