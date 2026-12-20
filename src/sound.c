// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// sound.c -- the console's SN76489: voice 0 is the player's engine, its
// pitch on the revs, voice 1 the nearest rival's, voice 2 the jingles and
// beeps, and the noise the tyres' skid and the knocks. No music: it would
// fight the engine.
#include "game.h"

#define CLOCK 3579545

typedef struct { uint16_t hz; uint8_t frames; } note_t;

static const note_t j_count[] = {{440, 14}, {0, 0}};
static const note_t j_go[] = {{880, 40}, {0, 0}};
static const note_t j_check[] = {{660, 7}, {880, 7}, {1320, 14}, {0, 0}};
static const note_t j_lap[] = {{523, 7}, {659, 7}, {784, 14}, {0, 0}};
static const note_t j_final[] = {{784, 8}, {0, 3}, {784, 8}, {0, 3}, {1047, 20}, {0, 0}};
static const note_t j_finish[] = {{523, 8}, {659, 8}, {784, 8}, {1047, 12}, {784, 8}, {1047, 36}, {0, 0}};
static const note_t j_over[] = {{392, 14}, {330, 14}, {262, 14}, {196, 30}, {0, 0}};
static const note_t j_move[] = {{1200, 3}, {0, 0}};
static const note_t j_pick[] = {{900, 4}, {1350, 8}, {0, 0}};
static const note_t *const jingles[] = {0, j_count, j_go, j_check, j_lap, j_final, j_finish, j_over, j_move, j_pick};

static const note_t *jp;                        // the note playing
static int jleft;
static uint16_t tone[3];                        // dividers
static uint8_t vol[4];                          // attenuation, 15 off
static uint8_t knock;                           // a hit's noise, fading

void sound_jingle(int which) {
    jp = jingles[which];
    jleft = jp ? jp->frames : 0;
}

static uint16_t divider(int32_t hz) {
    if (hz < 110) hz = 110;                     // the chip's lowest is 109 Hz
    int32_t n = CLOCK / (32 * hz);
    if (n > 1023) n = 1023;
    if (n < 1) n = 1;
    return (uint16_t)n;
}

void sound_step(const car_t *player, const car_t *near, bool engines) {
    // the jingle
    if (jp && jp->frames) {
        if (jp->hz) {
            tone[2] = divider(jp->hz);
            vol[2] = 1;
        } else vol[2] = 15;
        if (--jleft <= 0) {
            jp++;
            jleft = jp->frames;
        }
    } else {
        jp = 0;
        vol[2] = 15;
    }
    if (!engines || !player) {
        vol[0] = vol[1] = vol[3] = 15;
        knock = 0;
        return;
    }
    // the engine: 140 Hz at idle up to 330 at the limiter
    tone[0] = divider(110 + player->rpm / 57);
    vol[0] = (uint8_t)(player->rpm > 9000 ? 2 : player->rpm > 5000 ? 3 : 4);
    // a rival close by
    if (near) {
        const int32_t dx = (near->x - player->x) / M, dz = (near->z - player->z) / M;
        const int32_t dd = dx * dx + dz * dz;
        tone[1] = divider(112 + near->rpm / 60);
        vol[1] = (uint8_t)(dd < 100 ? 6 : dd < 400 ? 8 : dd < 1600 ? 10 : 15);
    } else vol[1] = 15;
    // the tyres and the knocks
    if (player->hit > knock) knock = player->hit;
    int n = 15;
    if (player->slide > 30) n = 11 - player->slide / 40;
    if (player->surface >= 2 && player->v > 4 * M) n = n < 9 ? n : 9;
    if (knock > 20) {
        const int k = 10 - knock / 20;
        if (k < n) n = k;
    }
    if (n < 2) n = 2;
    vol[3] = (uint8_t)n;
    knock = knock > 12 ? knock - 12 : 0;
}

// the chip's bytes for this list: tones and volumes, and the noise's kind
// (white, the fastest) only while it's silent, since writing it restarts
// the noise
int sound_regs_out(uint8_t *out) {
    int n = 0;
    for (int v = 0; v < 3; v++) {
        out[n++] = (uint8_t)(0x80 | v << 5 | (tone[v] & 15));
        out[n++] = (uint8_t)(tone[v] >> 4 & 63);
        out[n++] = (uint8_t)(0x90 | v << 5 | (vol[v] & 15));
    }
    if (vol[3] == 15) out[n++] = 0xE4;
    out[n++] = (uint8_t)(0xF0 | (vol[3] & 15));
    return n;
}

void sound_regs(uint8_t psg[10]) { (void)sound_regs_out(psg); }
