#!/bin/sh
# tools/mame-video.sh LISTS.bin OUT.mp4 [SECONDS]
#
# A video of a plugin's run as the console shows it. Headless MAME plays
# the lists the plugin sent (test/host/host.c's lists.bin: test/run.sh
# leaves one in each test's folder) to the SDK's real Z80 kernel, each no
# sooner than the time the model sent it (the ms in its record), and
# records the TV (tools/mame-replay.sh with MAME_AVI and PC_PACE=1). Then
# ffmpeg makes OUT.mp4 from it: MAME's picture (280x216, the console's
# 256x192 and its border) at 3x with nearest neighbour, so the pixels stay
# square and sharp, 59.94 frames a second, H.264, yuv420p, no sound.
# VIDEO_SOUND=1 records the sound too (MAME_WAV, tools/mame-replay.sh) and
# puts it in the video as AAC: the console's sound chip, which a frame
# plugin sends in its lists (a screen plugin's sound.bin beside lists.bin).
#
# The video starts with MAME (a second or so of the console starting) and
# ends at SECONDS. Without SECONDS it ends a second after the last list.
# A frame plugin's lists are one a TV frame already, so they play at the
# model's pace without the pacing.
#
#   test/run.sh myplugin
#   tools/mame-video.sh "${TMPDIR:-/tmp}/parrotcart-test/myplugin/lists.bin" myplugin.mp4 30
#
# For a longer run than the test's, run the model yourself with PC_END
# (test/host/build.sh, then PC_OUT=dir PC_END=ms dir/run; test/host/host.c
# lists the other PC_ settings).
#
# Needs mame, sjasmplus, ffmpeg and the ColecoVision BIOS (MAME_ROMPATH=dir
# holding coleco.zip; tools/mame/bios.sh says what it is). MAME runs
# headless, as tools/mame-replay.sh runs it: no window, no sound, as fast as
# it goes, and a time limit so it can't hang.
set -e
kit=$(cd "$(dirname "$0")/.." && pwd)
usage="usage: tools/mame-video.sh LISTS.bin OUT.mp4 [SECONDS]"
lists=${1:?$usage}
video=${2:?$usage}
secs=$3
[ -f "$lists" ] || { echo "mame-video: no file $lists" >&2; exit 2; }
command -v ffmpeg >/dev/null 2>&1 || { echo "mame-video: ffmpeg isn't installed" >&2; exit 1; }

# MAME's limit: SECONDS and a little, or the lists' time and the console's start
if [ -z "$secs" ]; then
    span=$(python3 -I -c '
import struct, sys
d = open(sys.argv[1], "rb").read(); p = 0; first = last = 0
while p + 9 <= len(d):
    n = struct.unpack_from("<H", d, p + 3)[0]; ms = d[p + 5] | d[p + 6] << 8 | d[p + 7] << 16
    first = first or ms; last = ms; p += 9 + n
print((last - first + 999) // 1000)' "$lists")
    mame_secs=$((span + 4))
else
    mame_secs=$(python3 -I -c 'import math, sys; print(math.ceil(float(sys.argv[1])) + 1)' "$secs")
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/mame-video.XXXXXX")
trap 'rm -rf "$work"' EXIT
wav=
[ "${VIDEO_SOUND:-0}" = 1 ] && wav=$work/sound.wav
PC_PACE=1 MAME_AVI=video.avi MAME_WAV=$wav "$kit/tools/mame-replay.sh" "$lists" "$work" "$mame_secs" >/dev/null
# (MAME writes the AVI in its snapshot folder)
[ -f "$work/mame/video.avi" ] || { echo "mame-video: MAME recorded no video" >&2; exit 1; }
if [ -n "$wav" ] && [ -f "$wav" ]; then
    ffmpeg -v error -y -i "$work/mame/video.avi" -i "$wav" ${secs:+-t "$secs"} \
        -vf 'scale=iw*3:ih*3:flags=neighbor,fps=60000/1001' \
        -c:v libx264 -crf 18 -pix_fmt yuv420p -c:a aac -b:a 128k -shortest "$video"
else
    ffmpeg -v error -y -i "$work/mame/video.avi" ${secs:+-t "$secs"} \
        -vf 'scale=iw*3:ih*3:flags=neighbor,fps=60000/1001' \
        -c:v libx264 -crf 18 -pix_fmt yuv420p -an "$video"
fi
echo "mame-video: $video"
