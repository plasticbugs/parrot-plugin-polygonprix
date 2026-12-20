// test/spinner: the frame kernel's spinner (parrotcart_frames(... SPINNER)),
// the console's controllers with it, and USB pad 1's triggers (cvcart_features(
// ... PADS ANALOG)), each written to the menu's note (cvf_note) as it
// changes, so that a test's log.txt has it.
//
// Not an example to copy: a plugin for test/run.sh and sim/test.sh, whose
// scripts turn the spinner and press things (test/host/host.c: spin=,
// joy=, key=, pad=, ltrig= ...) and look for this in the log:
//
//   note "spin 12 f1 k8 l255 r0 a1"
//
// cvf_spinner()'s count; controller 1's fire buttons as cvf_input() gives
// them (1: the left one, the Driving Module's pedal, held); the Super
// Action Controller's button on the keypad's lines (cvin_sac_button(): 8
// purple, 4 blue, 0 none); pad 1's triggers, 0-255, and whether they are
// the pad's own travel (a1) or its ZL and ZR (a0). The TV's backdrop is the
// count's low 4 bits.
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"            // cvin_sac_button()
#include "cvusb.h"
#include "gbkernel.h"           // made by the build: the frame kernel that counts the spinner
#include "handoff.h"

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    cvusb_start();
    static uint8_t list[8];
    size_t len = 0;
    bool pending = false;
    uint32_t seen = 0;
    char last[64] = "";
    for (;;) {
        cvf_task(time_us_32());
        cvusb_task();
        if (pending && cvf_publish(list, len)) pending = false;
        if (pending || cvf_frames() == seen) continue;
        seen = cvf_frames();

        const int32_t spin = cvf_spinner();
        uint8_t joy, fire, key;
        cvf_input(&joy, &fire, &key);
        gamepad_t p;
        if (!cvusb_pad(0, &p)) memset(&p, 0, sizeof p);
        char now[64];                       // (the note keeps 32: enough for a test's counts)
        snprintf(now, sizeof now, "spin %ld f%d k%d l%d r%d a%d", (long)spin, ~fire & 3, cvin_sac_button(key),
                 p.lt, p.rt, p.analog);
        if (strcmp(now, last)) {
            strcpy(last, now);
            cvf_note(now);
        }
        // the backdrop: the count's low 4 bits (black for 0, so the start is plain)
        len = 0;
        list[len++] = 3;                    // VDP register 7
        list[len++] = (uint8_t)(spin & 15);
        list[len++] = 0x87;
        list[len++] = 0;                    // the blank part's end
        list[len++] = 0;                    // the list's end
        pending = true;
    }
}
