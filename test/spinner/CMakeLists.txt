# test/spinner: a plugin for test/run.sh and sim/test.sh (main.c says what
# it does), with the frame kernel's SPINNER and the pads' ANALOG triggers.
# Its CMakeLists.txt is what test/host/plugin.cmake reads to build it for
# this computer; it builds for the cart too, from a CMakeLists.txt that
# adds this folder.
add_executable(spintest main.c)
parrotcart_frames(spintest SPINNER)
cvcart_features(spintest PADS ANALOG)
cvcart_plugin(spintest ID parrotcart.spintest NAME "Spinner Test" VERSION 1.0.0 BY "Parrot Cart"
              FILE SPINTEST.CVP)
