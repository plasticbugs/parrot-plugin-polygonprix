// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// Polygon Prix: a 3D racing game for the ColecoVision. This file is the
// cart's side: it starts the frame kernel, reads the console's two
// controllers, a spinner (the Super Action Controller's wheel, the Driving
// Module, the Roller Controller) and a USB pad, and hands the game a TV
// frame at a time (game.c). The game makes each frame's list, and this loop
// offers it to the console until it is taken.
#include <string.h>

#include "pico/stdlib.h"

#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"
#include "cvusb.h"
#include "game.h"
#include "gbkernel.h"
#include "handoff.h"

static uint8_t list[CVF_LIST_MAX];

static uint8_t bits(uint8_t joy, uint8_t fire) {
    return (uint8_t)((~joy & 0x0F) | (fire & 1 ? 0 : K_FIRE_L) | (fire & 2 ? 0 : K_FIRE_R));
}

static int16_t clamp16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }

static void read_inputs(inputs_t *in) {
    memset(in, 0, sizeof *in);
    uint8_t joy, fire, key;
    cvf_input(&joy, &fire, &key);
    in->held = bits(joy, fire);
    in->key = (int8_t)cvin_decode_key(key);
    // the Super Action Controller's purple and blue buttons: gears
    const int sac = cvin_sac_button(key);
    in->shift_down = sac == CVIN_SAC_PURPLE;
    in->shift_up = sac == CVIN_SAC_BLUE;
    cvf_input2(&joy, &fire, &key);
    in->held2 = bits(joy, fire);
    in->key2 = (int8_t)cvin_decode_key(key);
#ifdef CVF_SPIN_START_T
    static int32_t last;
    static bool moved, started;
    const int32_t now = cvf_spinner();
    if (!started) { last = now; started = true; }
    const int32_t d = now - last;
    last = now;
    if (d) moved = true;
    in->spin = clamp16(d);
    in->spinner = moved;
#endif
    gamepad_t p;
    if (cvusb_pad(0, &p)) {
        const uint32_t b = p.buttons;
        // the d-pad and the face buttons as the controller's; the stick is analog.
        // The left face button brakes (the left fire button), the bottom and right ones are the gas
        in->held |= (uint8_t)((b & GP_UP ? K_UP : 0) | (b & GP_DOWN ? K_DOWN : 0) | (b & GP_LEFT ? K_LEFT : 0) |
                              (b & GP_RIGHT ? K_RIGHT : 0) | (b & GP_WEST ? K_FIRE_L : 0) |
                              (b & (GP_SOUTH | GP_EAST) ? K_FIRE_R : 0));
        in->stick_abs = true;
        in->stick_x = clamp16(p.lx * 16);
        in->stick_y = clamp16(p.ly * 16);
#if CVPAD_ANALOG
        in->pedals = true;
        in->throttle = p.rt;                    // a pad without analog triggers reads 0 or 255
        in->brake = p.lt;
#else
        in->held |= (uint8_t)((b & GP_ZR ? K_FIRE_R : 0) | (b & GP_ZL ? K_FIRE_L : 0));    // right the gas, left the brake
#endif
        in->shift_up |= (b & GP_R) != 0;
        in->shift_down |= (b & GP_L) != 0;
        in->view_next = (b & GP_NORTH) != 0;
        in->pause = (b & GP_PLUS) && !(b & GP_MINUS);    // Select and Start together are the menu's
    }
}

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    cvf_note("Polygon Prix");
    cvusb_start();
    game_init();
    bool pending = false;
    size_t len = 0;
    uint32_t seen = cvf_frames();
    for (;;) {
        cvf_task(time_us_32());
        cvusb_task();
        // never drop a list: the pictures count on every one
        if (pending && cvf_publish(list, len)) pending = false;
        if (pending || cvf_frames() == seen) continue;
        const uint32_t now = cvf_frames();
        int steps = (int)(now - seen);
        if (steps > 4) steps = 4;
        seen = now;
        inputs_t in;
        read_inputs(&in);
        game_frame(&in, steps, list, &len);
        pending = true;
    }
}
