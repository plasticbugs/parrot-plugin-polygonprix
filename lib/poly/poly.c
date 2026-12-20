// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// poly.c -- see poly.h.
#include "poly.h"

#include <string.h>

#define GUARD (8192 * POLY_SUB)                 // past this, cut to it first: the sums stay in 32 bits

void poly_init(poly_canvas *c, uint8_t *pix) {
    c->pix = pix;
    c->x0 = 0;
    c->x1 = POLY_W;
    c->y0 = 0;
    c->y1 = POLY_H;
    poly_counts_clear(c);
}

// n bytes of the colour from p: words where it can (the M33 stores a word a
// cycle, and takes a word at any address)
static inline void span(uint8_t *p, int n, uint8_t colour, uint32_t c4) {
    if (n >= 32) {
        memset(p, colour, (size_t)n);           // newlib's: aligned, unrolled
        return;
    }
    uint8_t *const e = p + n;
    for (; p + 8 <= e; p += 8) {
        memcpy(p, &c4, 4);
        memcpy(p + 4, &c4, 4);
    }
    if (p + 4 <= e) {
        memcpy(p, &c4, 4);
        p += 4;
    }
    while (p < e) *p++ = colour;
}

void poly_rect(poly_canvas *c, int x, int y, int w, int h, uint8_t colour) {
    int x1 = x + w, y1 = y + h;
    if (x < c->x0) x = c->x0;
    if (y < c->y0) y = c->y0;
    if (x1 > c->x1) x1 = c->x1;
    if (y1 > c->y1) y1 = c->y1;
    if (x >= x1) return;
    for (; y < y1; y++) span(c->pix + y * POLY_W + x, x1 - x, colour, colour * 0x01010101u);
}

void poly_clear(poly_canvas *c, uint8_t colour) {
    if (c->x0 == 0 && c->x1 == POLY_W) memset(c->pix + c->y0 * POLY_W, colour, (size_t)(c->y1 - c->y0) * POLY_W);
    else poly_rect(c, c->x0, c->y0, c->x1 - c->x0, c->y1 - c->y0, colour);
}

int64_t poly_area2(const poly_v *v, int n) {
    int64_t a = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) a += (int64_t)v[j].x * v[i].y - (int64_t)v[i].x * v[j].y;
    return a;
}

// ---- the guard band ----------------------------------------------------------------
// Sutherland-Hodgman against one side: keep where s * (coord - at) <= 0
static int cut(const poly_v *in, int n, poly_v *out, int axis, int32_t at, int s) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        const poly_v *a = &in[i], *b = &in[(i + 1) % n];
        const int32_t pa = axis ? a->y : a->x, pb = axis ? b->y : b->x;
        const bool ina = s * (int64_t)(pa - at) <= 0, inb = s * (int64_t)(pb - at) <= 0;
        if (ina) out[m++] = *a;
        if (ina != inb) {
            const int64_t t_num = (int64_t)at - pa, t_den = (int64_t)pb - pa;
            poly_v p;
            if (axis) {
                p.y = at;
                p.x = (int32_t)(a->x + ((int64_t)(b->x - a->x) * t_num) / t_den);
            } else {
                p.x = at;
                p.y = (int32_t)(a->y + ((int64_t)(b->y - a->y) * t_num) / t_den);
            }
            out[m++] = p;
        }
    }
    return m;
}

// ---- the fill ------------------------------------------------------------------------
// The first row whose centre is at or below y (1/16 pixel): ceil((y - 8) / 16)
static inline int row_of(int32_t y) { return (y + 7) >> 4; }

typedef struct {
    int32_t x, dx;                              // 16.16 pixels at the current row, and a row's step
    int end;                                    // the first row past this edge
    int i;                                      // the corner the edge ends at
} edge_t;

// the edge a -> b (a above b), for rows r on
static inline void edge_set(edge_t *e, const poly_v *a, const poly_v *b, int r) {
    const int32_t dy = b->y - a->y;
    e->end = row_of(b->y);
    if (dy <= 0) { e->dx = 0; e->x = a->x * 4096; return; }
    const uint32_t recip = 0xFFFFFFFFu / (uint32_t)dy;
    const int64_t dx = ((int64_t)(b->x - a->x) * recip) >> 16;
    const int64_t off = (int64_t)r * POLY_SUB + POLY_SUB / 2 - a->y;     // from a to the row's centre
    // an edge less than a pixel high covers a row at most, so a start or a
    // step past the guard band (an almost level edge) can be cut short
    const int64_t x = (int64_t)a->x * 4096 + ((off * dx) >> 4);
    e->x = (int32_t)(x > (1 << 30) ? (1 << 30) : x < -(1 << 30) ? -(1 << 30) : x);
    e->dx = (int32_t)(dx > (1 << 30) ? (1 << 30) : dx < -(1 << 30) ? -(1 << 30) : dx);
}

void poly_fill(poly_canvas *c, const poly_v *v, int n, uint8_t colour) {
    if (n < 3) return;
    poly_v buf[2][POLY_MAXV + 8];
    // far off the screen: cut to the guard band (rare: a near face of a big model)
    bool far = false;
    for (int i = 0; i < n; i++)
        if (v[i].x < -GUARD || v[i].x > GUARD || v[i].y < -GUARD || v[i].y > GUARD) far = true;
    if (far) {
        if (n > POLY_MAXV) return;
        n = cut(v, n, buf[0], 0, -GUARD, -1);
        n = cut(buf[0], n, buf[1], 0, GUARD, 1);
        n = cut(buf[1], n, buf[0], 1, -GUARD, -1);
        n = cut(buf[0], n, buf[1], 1, GUARD, 1);
        if (n < 3) return;
        v = buf[1];
    }
    const int64_t area = poly_area2(v, n);
    if (area == 0) return;
    int top = 0, bot = 0;
    for (int i = 1; i < n; i++) {
        if (v[i].y < v[top].y) top = i;
        if (v[i].y > v[bot].y) bot = i;
    }
    int r = row_of(v[top].y), re = row_of(v[bot].y);
    if (r < c->y0) r = c->y0;
    if (re > c->y1) re = c->y1;
    if (r >= re) return;
    c->faces++;
    // clockwise on the screen (area > 0): the next corners go down the right side
    const int rdir = area > 0 ? 1 : n - 1, ldir = n - rdir;
    edge_t L = {0, 0, row_of(v[top].y), top}, R = L;
    const int x0 = c->x0, x1 = c->x1;
    const uint32_t c4 = colour * 0x01010101u;
    // a band of rows at a time: those between two corners, where both edges hold
    while (r < re) {
        int guard = n;
        while (L.end <= r && guard--) {
            const int a = L.i;
            L.i = (L.i + ldir) % n;
            edge_set(&L, &v[a], &v[L.i], r);
        }
        guard = n;
        while (R.end <= r && guard--) {
            const int a = R.i;
            R.i = (R.i + rdir) % n;
            edge_set(&R, &v[a], &v[R.i], r);
        }
        int band = re;
        if (L.end < band) band = L.end;
        if (R.end < band) band = R.end;
        int rows = band - r;
        if (rows <= 0) break;
        c->spans += (uint32_t)rows;
        int32_t xl = L.x, xr = R.x;
        const int32_t dl = L.dx, dr = R.dx;
        uint8_t *row = c->pix + r * POLY_W;
        // inside the clip across the whole band? (the edges are straight: their ends say)
        const int64_t xl_end = xl + (int64_t)dl * (rows - 1), xr_end = xr + (int64_t)dr * (rows - 1);
        const int32_t lo = x0 * 65536 - 0x7FFF, hi = x1 * 65536 - 0x7FFF;
        if (xl >= lo && xl_end >= lo && xr <= hi && xr_end <= hi) {
            for (; rows; rows--, row += POLY_W, xl = (int32_t)((uint32_t)xl + (uint32_t)dl), xr = (int32_t)((uint32_t)xr + (uint32_t)dr)) {
                const int a = (xl + 0x7FFF) >> 16, b = (xr + 0x7FFF) >> 16;
                if (a < b) span(row + a, b - a, colour, c4);
            }
        } else {
            for (; rows; rows--, row += POLY_W, xl = (int32_t)((uint32_t)xl + (uint32_t)dl), xr = (int32_t)((uint32_t)xr + (uint32_t)dr)) {
                int a = (xl + 0x7FFF) >> 16, b = (xr + 0x7FFF) >> 16;
                if (a < x0) a = x0;
                if (b > x1) b = x1;
                if (a < b) span(row + a, b - a, colour, c4);
            }
        }
        L.x = xl;
        R.x = xr;
        r = band;
    }
}
