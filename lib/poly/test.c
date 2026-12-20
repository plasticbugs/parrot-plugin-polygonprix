// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// lib/poly's smoke test (the kit's own), run by lib/test.sh: polygons
// against a plain pixel-by-pixel test of each pixel's centre, and a fan of
// triangles that share edges, which must fill each pixel once.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "poly/poly.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint32_t rnd = 99;
static int rn(int n) { rnd = rnd * 1103515245u + 12345u; return (int)((rnd >> 8) % (unsigned)n); }

static uint8_t pix[POLY_W * POLY_H], count[POLY_W * POLY_H];

// the pixel (x, y)'s centre in polygon v (convex, clockwise on the screen),
// with the top-left rule: on a left or top edge in, on a right or bottom one out
static int inside(const poly_v *v, int n, int x, int y) {
    const int64_t px = x * POLY_SUB + POLY_SUB / 2, py = y * POLY_SUB + POLY_SUB / 2;
    for (int i = 0; i < n; i++) {
        const poly_v a = v[i], b = v[(i + 1) % n];
        const int64_t e = (int64_t)(b.x - a.x) * (py - a.y) - (int64_t)(b.y - a.y) * (px - a.x);
        if (e < 0) return 0;
        if (e == 0) {
            // on the edge: in if it's a top edge (level, going right) or a left one (going up)
            const int top = a.y == b.y && b.x > a.x, left = b.y < a.y;
            if (!top && !left) return 0;
        }
    }
    return 1;
}

// a centre within 1/256 pixel of an edge can go either way: the edges are
// stepped in fixed point. Shared edges still agree (the fan below).
static int on_edge(const poly_v *v, int n, int x, int y) {
    for (int i = 0; i < n; i++) {
        const poly_v a = v[i], b = v[(i + 1) % n];
        int64_t e = (int64_t)(b.x - a.x) * (y * POLY_SUB + POLY_SUB / 2 - a.y) -
                    (int64_t)(b.y - a.y) * (x * POLY_SUB + POLY_SUB / 2 - a.x);
        const int64_t len = llabs((int64_t)b.x - a.x) + llabs((int64_t)b.y - a.y);
        if (llabs(e) * POLY_SUB < len) return 1;
    }
    return 0;
}

int main(void) {
    poly_canvas c;
    poly_init(&c, pix);
    int bad = 0;
    // random convex quads and triangles, clockwise, partly off the screen
    for (int k = 0; k < 300; k++) {
        const int cx = rn(400) - 72, cy = rn(300) - 54, r = 2 + rn(120), n = 3 + rn(2);
        poly_v v[4];
        for (int i = 0; i < n; i++) {
            const int a = i * 360 / n + rn(360 / n / 2);
            // a circle's points by table-free integer steps: a square's corners turned
            static const int dx[8] = {0, 7, 10, 7, 0, -7, -10, -7}, dy[8] = {-10, -7, 0, 7, 10, 7, 0, -7};
            const int s = a * 8 / 360;
            v[i].x = cx * POLY_SUB + dx[s] * r * POLY_SUB / 10 + rn(POLY_SUB);
            v[i].y = cy * POLY_SUB + dy[s] * r * POLY_SUB / 10 + rn(POLY_SUB);
        }
        if (poly_area2(v, n) <= 0) continue;
        memset(pix, 0, sizeof pix);
        poly_fill(&c, v, n, 7);
        for (int y = 0; y < POLY_H; y++)
            for (int x = 0; x < POLY_W; x++)
                if ((pix[y * POLY_W + x] == 7) != inside(v, n, x, y) && !on_edge(v, n, x, y)) bad++;
    }
    CHECK(bad == 0, "%d pixels differ from the centre test", bad);
    // a fan: a 12-sided polygon cut into triangles from its centre, both windings
    for (int w = 0; w < 2; w++) {
        memset(pix, 0, sizeof pix);
        memset(count, 0, sizeof count);
        const poly_v o = {128 * 16 + 5, 96 * 16 + 3};
        static const int px[12] = {0, 45, 78, 90, 78, 45, 0, -45, -78, -90, -78, -45};
        static const int py[12] = {-90, -78, -45, 0, 45, 78, 90, 78, 45, 0, -45, -78};
        for (int i = 0; i < 12; i++) {
            const int j = (i + 1) % 12;
            poly_v t[3] = {o, {o.x + px[i] * 16 + 7, o.y + py[i] * 16 + 1}, {o.x + px[j] * 16 + 7, o.y + py[j] * 16 + 1}};
            if (w) { const poly_v s = t[1]; t[1] = t[2]; t[2] = s; }
            memset(pix, 0, sizeof pix);
            poly_fill(&c, t, 3, 1);
            for (int p = 0; p < POLY_W * POLY_H; p++) count[p] += pix[p];
        }
        int twice = 0;
        for (int p = 0; p < POLY_W * POLY_H; p++) twice += count[p] > 1;
        CHECK(twice == 0, "the fan (winding %d) filled %d pixels twice", w, twice);
    }
    // far off the screen: cut to the guard band, no overflow (the checker watches)
    memset(pix, 0, sizeof pix);
    const poly_v far[3] = {{-2000000000, 50 * 16}, {2000000000, 60 * 16}, {0, 1000000000}};
    poly_fill(&c, far, 3, 3);
    CHECK(pix[100 * POLY_W + 128] == 3, "a huge triangle");
    // almost level edges far across the screen, starting above the clip
    c.y0 = 16;
    for (int k = 0; k < 200; k++) {
        const poly_v t[3] = {{-8000 * 16 + rn(4000), 16 * 16 - rn(64)}, {8000 * 16 - rn(4000), 16 * 16 - rn(64) + 1},
                             {rn(256) * 16, 200 * 16}};
        poly_fill(&c, t, 3, 5);
    }
    c.y0 = 0;
    // the clip rectangle
    memset(pix, 0, sizeof pix);
    c.y0 = 16;
    poly_clear(&c, 4);
    CHECK(pix[15 * POLY_W] == 0 && pix[16 * POLY_W] == 4, "the clip rectangle");
    printf(fails ? "lib/poly: %d FAILED\n" : "lib/poly: ok\n", fails);
    return fails != 0;
}
