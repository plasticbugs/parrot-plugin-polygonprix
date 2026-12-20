// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// sound.c -- the console's SN76489. The player's engine is two sounds: a
// soft whine on voice 0, its pitch on the revs, and under it a low rumble,
// the noise channel's periodic noise clocked by voice 2 (a pulse at a
// fifteenth of voice 2's pitch, 30 to 80 Hz, far below the chip's lowest
// tone). Voice 2 stays silent: only its pitch counts. Voice 1 is the
// nearest rival's engine, and the jingles and beeps when they play. The
// noise turns white for the tyres' skid and the knocks, and back to the
// rumble after. No music: it would fight the engine.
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

// the engine's sound, each part's loudness as the chip's attenuation (2 dB
// a step, 15 off)
#ifndef WHINE_VOL
#define WHINE_VOL 7                             // the whine, at low revs (a step louder high up)
#endif
#ifndef RUMBLE_VOL
#define RUMBLE_VOL 0                            // the rumble, as loud as the chip goes
#endif

enum { NOISE_RUMBLE = 0xE3, NOISE_WHITE = 0xE4 };   // periodic from voice 2, or white at N/512

static const note_t *jp;                        // the note playing
static int jleft;
static uint16_t tone[3];                        // dividers
static uint8_t vol[4] = {15, 15, 15, 15};       // attenuation, 15 off
static uint8_t noise = NOISE_RUMBLE, noise_sent;    // the noise's kind, and what the chip has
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
    // the jingle, on voice 1
    bool jingle = false;
    if (jp && jp->frames) {
        jingle = true;
        if (jp->hz) {
            tone[1] = divider(jp->hz);
            vol[1] = 1;
        } else vol[1] = 15;
        if (--jleft <= 0) {
            jp++;
            jleft = jp->frames;
        }
    } else jp = 0;
    vol[2] = 15;                                // voice 2 only clocks the rumble
    if (!engines || !player) {
        vol[0] = vol[3] = 15;
        if (!jingle) vol[1] = 15;
        knock = 0;
        noise = NOISE_RUMBLE;
        return;
    }
    // the whine: 140 Hz at idle up to 300 at the limiter, soft
    const int32_t rpm = player->rpm < 2000 ? 2000 : player->rpm;
    tone[0] = divider(100 + rpm / 62);
    vol[0] = (uint8_t)(rpm > 9000 ? WHINE_VOL - 1 : WHINE_VOL);
    // the rumble: periodic noise at voice 2's pitch / 15, 33 Hz at idle up
    // to 74 Hz at the limiter
    const int32_t rumble_hz = 24 + rpm / 250;
    int32_t n = CLOCK / (32 * 15 * rumble_hz);
    if (n > 1023) n = 1023;
    tone[2] = (uint16_t)n;
    // a rival close by, unless a jingle has the voice
    if (!jingle) {
        if (near) {
            const int32_t dx = (near->x - player->x) / M, dz = (near->z - player->z) / M;
            const int32_t dd = dx * dx + dz * dz;
            tone[1] = divider(104 + near->rpm / 64);
            vol[1] = (uint8_t)(dd < 100 ? 7 : dd < 400 ? 9 : dd < 1600 ? 11 : 15);
        } else vol[1] = 15;
    }
    // the tyres and the knocks: white noise on the rumble's channel
    if (player->hit > knock) knock = player->hit;
    int k = 15;
    if (player->slide > 30) k = 11 - player->slide / 40;
    if (player->surface >= 2 && player->v > 4 * M) k = k < 9 ? k : 9;
    if (knock > 20) {
        const int kk = 10 - knock / 20;
        if (kk < k) k = kk;
    }
    if (k < 2) k = 2;
    if (k < 15) {
        noise = NOISE_WHITE;
        vol[3] = (uint8_t)k;
    } else {
        noise = NOISE_RUMBLE;
        vol[3] = RUMBLE_VOL;
    }
    knock = knock > 12 ? knock - 12 : 0;
}

// the chip's bytes for this list: tones and volumes, and the noise's kind
// when it changes (writing it restarts the noise, so not in every list)
int sound_regs_out(uint8_t *out) {
    int n = 0;
    for (int v = 0; v < 3; v++) {
        out[n++] = (uint8_t)(0x80 | v << 5 | (tone[v] & 15));
        out[n++] = (uint8_t)(tone[v] >> 4 & 63);
        out[n++] = (uint8_t)(0x90 | v << 5 | (vol[v] & 15));
    }
    if (noise != noise_sent) {
        out[n++] = noise;
        noise_sent = noise;
    }
    out[n++] = (uint8_t)(0xF0 | (vol[3] & 15));
    return n;
}

void sound_regs(uint8_t psg[10]) { (void)sound_regs_out(psg); }
