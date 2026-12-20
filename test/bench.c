// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// test/bench.c -- what a race costs the cart, for tools/armcount: the game
// as the cart runs it (game_frame(): the steps, a picture every other
// frame, the list), the car driven by its autopilot with the full field,
// in one view on one course. Build a view with -DVIEW=n (0 cockpit, 1 low,
// 2 high, 3 far) and a course with -DCOURSE=n (0 the first):
//
//   tools/armcount/build.sh /tmp/racer1.elf test/bench.c src/game.c src/track.c src/car.c \
//       src/draw.c src/hud.c src/sound.c lib/poly/poly.c lib/g2buf/g2buf.c lib/fix3d/fix3d.c \
//       -- -O3 -Isrc -Isdk/firmware/revc/midihello -DVIEW=1
//   ~/armcount-venv/bin/python3 tools/armcount/armcount.py /tmp/racer1.elf --lists 1800 --from 2 \
//       --print pictures --print slips --print bytes --print bytes_max --print overflow --profile
#include <stdint.h>
#include <string.h>

#include "benchclock.h"
#include "game.h"

#ifndef VIEW
#define VIEW 1
#endif
#ifndef COURSE
#define COURSE 0
#endif

uint8_t bench_data[4];
uint32_t pictures, slips, bytes, bytes_max, overflow, list_bytes_max;

static uint8_t list[4096];

#ifdef BENCH_HOST
#include <stdio.h>
#include <stdlib.h>
void bench_mark(void) {
    static uint32_t lists;
    if (++lists >= 1800) {
        printf("pictures %u slips %u bytes %u overflow %u\n", pictures, slips, bytes, overflow);
        exit(0);
    }
}
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
#endif

int main(void) {
    bench_load(bench_data, sizeof bench_data);
    game_init();
#ifdef PAGES
    // the course page instead: down and up through the courses, each one
    // built as it's picked (-DPAGES, --lists 400)
    {
        inputs_t in;
        memset(&in, 0, sizeof in);
        in.key = in.key2 = -1;
        bench_mark();
        for (uint32_t k = 0;; k++) {
            in.held = k == 10 ? K_FIRE_L : k % 40 == 20 ? K_DOWN : k % 80 == 60 ? K_UP : 0;
            size_t len;
            game_frame(&in, 1, list, &len);
            if (len > list_bytes_max) list_bytes_max = (uint32_t)len;
            pictures = game_stats.pictures;
            bench_mark();
        }
    }
#endif
    game_quick_race(COURSE, VIEW, true);
    inputs_t in;
    memset(&in, 0, sizeof in);
    in.key = in.key2 = -1;
    bench_mark();                               // the start: its own list
    for (;;) {
        size_t len;
        game_frame(&in, 1, list, &len);
        if (len > list_bytes_max) list_bytes_max = (uint32_t)len;
        pictures = game_stats.pictures;
        slips = game_stats.slips;
        bytes = game_stats.bytes;
        bytes_max = game_stats.bytes_max;
        overflow = game_stats.overflow;
        bench_mark();
    }
}

#ifndef BENCH_HOST
extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) {
    __asm volatile("ldr sp, =__stack_top\n bl main\n b .");
}
void *_sbrk(int n) { (void)n; return (void *)-1; }
#endif
