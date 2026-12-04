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
./fez --brick > fez.log 2>&1
