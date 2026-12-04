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
# switch belongs to FEZ: the mode is set to custom (with no /userdata/system/switch-custom.sh that does nothing), and put
# back when FEZ quits. The old mode is kept in switch-mode.saved until then, so if the Brick loses power while FEZ runs,
# the next start of FEZ still restores the right one. toggle-switch re-reads the mode on every flip.
SAVED=switch-mode.saved
if [ -n "${FEZ_SWITCH:-}" ] && command -v knulli-settings-get > /dev/null && command -v toggle-switch > /dev/null; then
  [ -f "$SAVED" ] || knulli-settings-get system.toggleswitch.mode > "$SAVED"
  [ "$(cat "$SW")" = 1 ] && toggle-switch disable      # engaged at start: undo KNULLI's action (unmute) before FEZ plays
  knulli-settings-set system.toggleswitch.mode custom
fi

./fez --brick > fez.log 2>&1

if [ -f "$SAVED" ]; then                                # give the switch back to KNULLI as it was
  knulli-settings-set system.toggleswitch.mode "$(cat "$SAVED")"
  [ "$(cat "$SW")" = 1 ] && toggle-switch enable       # still engaged: KNULLI's action again (mute)
  rm -f "$SAVED"
fi
