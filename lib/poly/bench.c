// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// lib/poly/bench.c -- what filling polygons and encoding the picture cost
// the cart, for tools/armcount (lib/poly/README.md has the commands and the
// numbers). Build with -DCASE=n:
//
//   1  small faces: 200 quads about 12x12 pixels a list
//   2  medium faces: 60 quads about 48x40
//   3  big faces: 8 quads that cover most of the screen
//   4  a racing scene: sky, hills, ground, a road of 40 segments with
//      kerbs and a centre line, 30 boxes, moving, filled into the canvas
//   5  the same scene, then g2buf_picture() (the encode) and g2buf's
//      lists until the picture is shown; --profile splits the time
//
// --print faces and --print spans (totals: divide by --lists) and, for 5,
// enc_bytes (VRAM bytes the pictures needed) and lists_out.
#include <stdint.h>
#include <string.h>

#include "benchclock.h"
#include "g2buf/g2buf.h"
#include "poly/poly.h"

#ifndef CASE
#define CASE 4
#endif

uint8_t bench_data[4];
uint32_t faces, spans, enc_bytes, enc_cells, lists_out;

static uint8_t pix[2][POLY_W * POLY_H] __attribute__((aligned(4)));
static poly_canvas c;
static g2buf_t g;
static uint8_t list[4096];
static uint32_t frame, rnd = 1;
static int k;

static int rn(int n) { rnd = rnd * 1103515245u + 12345u; return (int)((rnd >> 8) % (unsigned)n); }

static void quads(int count, int w, int h) {
    for (int i = 0; i < count; i++) {
        const int x = rn(256 - w), y = rn(192 - h), s = rn(8);
        poly_v q[4] = {{x * 16 + s, y * 16}, {(x + w) * 16, y * 16 + s}, {(x + w) * 16 - s, (y + h) * 16},
                       {x * 16, (y + h) * 16 - s}};
        poly_fill(&c, q, 4, (uint8_t)(2 + (i & 7)));
    }
}

static void scene(void) {
    poly_clear(&c, 5);                                      // sky
    const int sh = (int)(frame % 200) - 100;
    for (int h = 0; h < 6; h++) {                           // hills
        const int x = h * 56 - 40 + sh / 4;
        poly_v t[3] = {{x * 16, 72 * 16}, {(x + 50) * 16, (52 + (h & 1) * 8) * 16}, {(x + 100) * 16, 72 * 16}};
        poly_fill(&c, t, 3, (uint8_t)(h & 1 ? 12 : 2));
    }
    poly_v ground[4] = {{0, 72 * 16}, {256 * 16, 72 * 16}, {256 * 16, 192 * 16}, {0, 192 * 16}};
    poly_fill(&c, ground, 4, 12);
    for (int s = 0; s < 40; s++) {                          // far to near
        const int y0 = 72 + s * 3, y1 = y0 + 3, w0 = 2 + s * 3, w1 = w0 + 3;
        const int cx0 = 128 + sh * s * s / 1600, cx1 = 128 + sh * (s + 1) * (s + 1) / 1600;
        poly_v road[4] = {{(cx0 - w0) * 16, y0 * 16}, {(cx0 + w0) * 16, y0 * 16}, {(cx1 + w1) * 16, y1 * 16}, {(cx1 - w1) * 16, y1 * 16}};
        poly_fill(&c, road, 4, 14);
        const int k0 = w0 / 8 + 1, k1 = w1 / 8 + 1;
        const uint8_t kc = ((s + (int)frame / 2) & 2) ? 15 : 8;
        poly_v kl[4] = {{(cx0 - w0 - k0) * 16, y0 * 16}, {(cx0 - w0) * 16, y0 * 16}, {(cx1 - w1) * 16, y1 * 16}, {(cx1 - w1 - k1) * 16, y1 * 16}};
        poly_v kr[4] = {{(cx0 + w0) * 16, y0 * 16}, {(cx0 + w0 + k0) * 16, y0 * 16}, {(cx1 + w1 + k1) * 16, y1 * 16}, {(cx1 + w1) * 16, y1 * 16}};
        poly_fill(&c, kl, 4, kc);
        poly_fill(&c, kr, 4, kc);
        if (((s + (int)frame / 2) & 3) == 0) {
            poly_v cl[4] = {{(cx0 - 1) * 16, y0 * 16}, {(cx0 + 1) * 16, y0 * 16}, {(cx1 + 1) * 16, y1 * 16}, {(cx1 - 1) * 16, y1 * 16}};
            poly_fill(&c, cl, 4, 15);
        }
    }
    for (int b = 0; b < 30; b++) {                          // boxes: trees, signs, cars
        const int z = (b * 7 + (int)frame) % 40, y = 72 + z * 3, w = 2 + z, x = (b & 1 ? 40 : 216) + (b % 5 - 2) * 6;
        poly_v q[4] = {{(x - w / 2) * 16, (y - w) * 16}, {(x + w / 2) * 16, (y - w) * 16}, {(x + w / 2) * 16, y * 16}, {(x - w / 2) * 16, y * 16}};
        poly_fill(&c, q, 4, (uint8_t)(b % 3 ? 3 : 6));
    }
}

static void bench_list(void) {
    frame++;
    poly_init(&c, pix[k]);
    switch (CASE) {
    case 1: quads(200, 12, 12); break;
    case 2: quads(60, 48, 40); break;
    case 3: quads(8, 200, 150); break;
    default: scene(); break;
    }
    faces += c.faces;
    spans += c.spans;
#if CASE >= 5
    g2buf_picture(&g, pix[k], pix[k ^ 1]);
    enc_bytes += g.now.bytes;
    enc_cells += g.now.cells_drawn;
    while (!g2buf_idle(&g)) {
        size_t len = 0;
        uint32_t cost = G2_START_T;
        g2buf_vblank(&g, list, &len, &cost, G2_BLANK_LIMIT - G2_END_T);
        list[len++] = 0;
        g2buf_active(&g, list, &len, &cost, G2_LIST_LIMIT - G2_END_T);
        list[len++] = 0;
        lists_out++;
    }
#endif
    k ^= 1;
}

#ifdef BENCH_HOST
#include <stdio.h>
#include <stdlib.h>
void bench_mark(void) {
    static uint32_t lists;
    if (++lists >= 600) {
        printf("faces %u spans %u bytes %u cells %u lists %u\n", faces / lists, spans / lists,
               enc_bytes / lists, enc_cells / lists, lists_out);
        exit(0);
    }
}
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
#endif

int main(void) {
    bench_load(bench_data, sizeof bench_data);
    g2buf_init(&g);
#if CASE >= 5
    while (!g2buf_idle(&g)) {                               // the start's writes
        size_t len = 0;
        uint32_t cost = G2_START_T;
        g2buf_vblank(&g, list, &len, &cost, G2_BLANK_LIMIT - G2_END_T);
        g2buf_active(&g, list, &len, &cost, G2_LIST_LIMIT - G2_END_T);
    }
#endif
    for (;;) {
        bench_list();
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
