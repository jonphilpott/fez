#!/bin/sh
# Launch script for the FEZ pak. Patches and recordings go to FEZ/ on the card (the app uses $HOME/FEZ), so they are easy to find
# from a computer. The log (fez.log) is next to the app: look there first if it does not start.
cd "$(dirname "$0")" || exit 1
export HOME="${SDCARD_PATH:-/mnt/SDCARD}"
# The Brick's slide switch is GPIO pin 243 (1 engaged). If the system has it, FEZ reads it as the register SW, and SWMODE
# picks what flipping it does. Other devices have no such file, and FEZ then has no switch.
SW=/sys/class/gpio/gpio243/value
[ -r "$SW" ] && export FEZ_SWITCH="$SW"
./fez --brick > fez.log 2>&1
