#!/bin/sh
# tools/mame-spinner.sh OUT_DIR
#
# The frame kernel's spinner (parrotcart_frames(TARGET SPINNER)) on MAME's
# ColecoVision: a Lua script (tools/mame/spinner.lua) plugs in the Super
# Action Controller, the Driving Module and the Roller Controller on port 1
# in turn, turns each one both ways, presses the Driving Module's pedal and
# the Super Action Controller's purple and blue buttons, and reads the
# kernel's reports as the cart's bus loop and cvf_spinner() do. It prints
# "spinner: ok" when every turn came out as many steps as the kernel's
# interrupt routine saw, the right way, and the controller's reports as
# cvf_input() gives them.
#
# Needs mame, sjasmplus and the ColecoVision BIOS (MAME_ROMPATH=dir, holding
# coleco.zip; tools/mame/bios.sh says what it is, and this says what's
# missing). MAME runs headless: no window, no sound, a time limit.
set -e
kit=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tools/mame-spinner.sh OUT_DIR}
mkdir -p "$out/mame"
out=$(cd "$out" && pwd)
command -v sjasmplus >/dev/null 2>&1 || { echo "spinner: sjasmplus isn't installed (it builds the kernel MAME runs)"; exit 1; }
. "$kit/tools/mame/bios.sh"
bios_check || { printf 'spinner: %s\n' "$bios_why"; exit 1; }
(cd "$out/mame" && sjasmplus --nologo -DSPINNER "$kit/sdk/gbcv/kernel/gbkernel.asm" >/dev/null 2>&1)
SDL_VIDEODRIVER=dummy mame coleco ${MAME_ROMPATH:+-rompath "$MAME_ROMPATH"} -cart "$out/mame/gbkernel.bin" \
    -video none -videodriver dummy -window -nomaximize -sound none \
    -nothrottle -skip_gameinfo -seconds_to_run 120 \
    -cfg_directory "$out/mame/cfg" -nvram_directory "$out/mame/nvram" \
    -autoboot_script "$kit/tools/mame/spinner.lua" | grep '^spinner:' || true
