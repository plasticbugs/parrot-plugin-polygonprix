# Polygon Prix: A 3D racing game: three courses, four views, a field of rivals.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/RACER.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(polygon_prix C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-12-20).
set(BUILD_EPOCH 1797724800)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

add_executable(polygon_prix src/main.c src/game.c src/track.c src/car.c src/draw.c src/hud.c src/sound.c
               lib/poly/poly.c lib/g2buf/g2buf.c lib/fix3d/fix3d.c)
parrotcart_frames(polygon_prix SPINNER)       # the frame kernel, with controller 2 (the Driving
                                              # Module's gears) and the spinner on port 1

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   MIDI_TIMED                    with MIDI_IN or MIDI_OUT: MIDI sent on time
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvcart_features(polygon_prix PADS ANALOG)     # USB pads, with their triggers' travel

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v.
cvcart_plugin(polygon_prix ID parrotcart.racer NAME "Polygon Prix" VERSION 0.1.1 BY "Parrot Cart"
              ICON src/icon.txt README README.md FILE RACER.CVP)
