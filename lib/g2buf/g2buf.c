// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// g2buf.c -- see g2buf.h.
#include "g2buf.h"

#include <string.h>

#include "tms9918_rgb.h"

// the bytes g2buf writes, as one space in VRAM's order
#define AT_NAMES0 6144                       // names at $1800
#define AT_NAMES1 (6144 + 768)               // names at $1C00
#define AT_COL    (6144 + 1536)              // colours at $2000
#define SPACE     (AT_COL + 6144)
#define LIST_ROOM (4096 - 32)                // of a list's 4K: the rest is the plugin's (ends, sound)

static inline void mark(g2buf_t *g, uint32_t i) {
    const uint32_t b = 1u << (i & 31);
    if (!(g->dirty[i >> 5] & b)) g->now.bytes++;
    g->dirty[i >> 5] |= b;
}
static inline bool marked(const g2buf_t *g, uint32_t i) { return g->dirty[i >> 5] >> (i & 31) & 1; }

static uint32_t next_marked(const g2buf_t *g, uint32_t i) {
    while (i < SPACE) {
        const uint32_t w = g->dirty[i >> 5] >> (i & 31);
        if (w) return i + (uint32_t)__builtin_ctz(w);
        i = (i | 31) + 1;
    }
    return SPACE;
}

static void region(const g2buf_t *g, uint32_t i, uint32_t *end, uint16_t *addr, const uint8_t **src) {
    if (i < AT_NAMES0) { *end = AT_NAMES0; *addr = (uint16_t)i; *src = g->pat + i; }
    else if (i < AT_NAMES1) { *end = AT_NAMES1; *addr = (uint16_t)(0x1800 + i - AT_NAMES0); *src = g->names[0] + (i - AT_NAMES0); }
    else if (i < AT_COL) { *end = AT_COL; *addr = (uint16_t)(0x1C00 + i - AT_NAMES1); *src = g->names[1] + (i - AT_NAMES1); }
    else { *end = SPACE; *addr = (uint16_t)(0x2000 + i - AT_COL); *src = g->col + (i - AT_COL); }
}

void g2buf_init(g2buf_t *g) {
    memset(g, 0, sizeof *g);
    for (int r = 0; r < 24; r++) g->order[r] = (uint8_t)r;
    // the kernel clears all of VRAM: names 0, so every cell shows slot 0,
    // colour 0 (the backdrop: black)
    for (int k = 0; k < 2; k++)
        for (int t = 0; t < 3; t++) g->ref[k][t * 256] = 256;
    for (int t = 0; t < 3; t++)
        for (int c = 1; c < G2_SOLIDS; c++)
            for (int l = 0; l < 8; l++) {
                const uint32_t i = (uint32_t)((t * 256 + c) * 8 + l);
                g->col[i] = (uint8_t)(c << 4 | c);
                mark(g, AT_COL + i);
            }
    for (int a = 0; a < 16; a++)
        for (int b = 0; b < 16; b++) {
            const int ca = a ? a : 1, cb = b ? b : 1;      // 0 shows as black
            int d = 0;
            for (int k = 0; k < 3; k++) {
                const int e = (int)tms9918_rgb[ca][k] - (int)tms9918_rgb[cb][k];
                d += e * e;
            }
            d >>= 10;
            g->dist[a][b] = (uint8_t)(d > 255 ? 255 : d);
        }
    g->gen = 1;
    g->state = G2_WRITE;                     // the solid slots' colours, then a switch to $1C00 (black too)
}

void g2buf_order(g2buf_t *g, const uint8_t rows[24]) { memcpy(g->order, rows, sizeof g->order); }

// ---- a cell's 8x1 runs ---------------------------------------------------------------
// A bit for each of the 8 pixels (two words, little-endian) that equals
// c4's byte: the first pixel is 0x80, as in a pattern byte. A byte is zero
// in w ^ c4 where it matched; the bit trick finds those bytes, and the
// multiply gathers their flags into a nibble.
static inline uint32_t eqmask(uint32_t w0, uint32_t w1, uint32_t c4) {
    uint32_t x = w0 ^ c4, y = w1 ^ c4;
    x = ~(((x & 0x7F7F7F7Fu) + 0x7F7F7F7Fu) | x | 0x7F7F7F7Fu);
    y = ~(((y & 0x7F7F7F7Fu) + 0x7F7F7F7Fu) | y | 0x7F7F7F7Fu);
    return ((x >> 7) * 0x80402010u) >> 28 << 4 | ((y >> 7) * 0x80402010u) >> 28;
}

// q: 8 pixels; op, oc: the slot's bytes now. The new bytes keep as much of
// the old as the pixels allow, so a run whose colours didn't change only
// writes its pattern, and an unchanged run writes nothing.
static inline void strip(const g2buf_t *g, const uint8_t *q, uint8_t op, uint8_t oc, uint8_t *np, uint8_t *nc) {
    uint32_t w0, w1;
    memcpy(&w0, q, 4);
    memcpy(&w1, q + 4, 4);
    uint8_t a = (uint8_t)(w0 & 15), b;
    uint32_t ma = eqmask(w0, w1, a * 0x01010101u), mb;
    const uint8_t ofg = oc >> 4, obg = oc & 15;
    if (ma == 0xFF) {
        if (ofg == a && obg == a) { *np = op; *nc = oc; }
        else if (obg == a) { *np = 0; *nc = oc; }
        else if (ofg == a) { *np = 0xFF; *nc = oc; }
        else { *np = op; *nc = (uint8_t)(a * 0x11); }
        return;
    }
    b = q[__builtin_clz(~ma << 24)];
    mb = eqmask(w0, w1, b * 0x01010101u);
    if ((ma | mb) != 0xFF) {
        // three or more: the two most common, the rest as the nearer
        uint8_t cnt[16] = {0};
        for (int i = 0; i < 8; i++) cnt[q[i] & 15]++;
        int x = -1, y = -1;
        for (int c = 0; c < 16; c++) {
            if (!cnt[c]) continue;
            if (x < 0 || cnt[c] > cnt[x]) { y = x; x = c; }
            else if (y < 0 || cnt[c] > cnt[y]) y = c;
        }
        a = (uint8_t)x;
        b = (uint8_t)y;
        ma = 0;
        for (int i = 0; i < 8; i++) {
            const int c = q[i] & 15;
            if (c == a || (c != b && g->dist[c][a] <= g->dist[c][b])) ma |= 0x80u >> i;
        }
        mb = ~ma & 0xFF;
    }
    if (ofg == a && obg == b) { *np = (uint8_t)ma; *nc = oc; }
    else if (ofg == b && obg == a) { *np = (uint8_t)mb; *nc = oc; }
    else if (ofg == a || obg == b) { *np = (uint8_t)ma; *nc = (uint8_t)(a << 4 | b); }
    else if (ofg == b || obg == a) { *np = (uint8_t)mb; *nc = (uint8_t)(b << 4 | a); }
    else if (__builtin_popcount(ma) <= 4) { *np = (uint8_t)ma; *nc = (uint8_t)(a << 4 | b); }
    else { *np = (uint8_t)mb; *nc = (uint8_t)(b << 4 | a); }
}

static void encode(g2buf_t *g, const uint8_t *cell, unsigned gs) {
    for (int l = 0; l < 8; l++) {
        const uint32_t i = gs * 8u + (uint32_t)l;
        uint8_t np, nc;
        strip(g, cell + l * 256, g->pat[i], g->col[i], &np, &nc);
        if (np != g->pat[i]) { g->pat[i] = np; mark(g, i); }
        if (nc != g->col[i]) { g->col[i] = nc; mark(g, AT_COL + i); }
    }
}

// how many of a cell's 64 pixels a slot (its bytes now) would show wrong;
// a solid slot (s < 16) is that colour everywhere
static int misses(const g2buf_t *g, const uint8_t *cell, int t, int s) {
    int bad = 0;
    for (int l = 0; l < 8; l++) {
        uint32_t w0, w1;
        memcpy(&w0, cell + l * 256, 4);
        memcpy(&w1, cell + l * 256 + 4, 4);
        uint32_t fg, bg, p;
        if (s < G2_SOLIDS) { fg = bg = (uint32_t)s; p = 0; }
        else {
            const uint32_t i = (uint32_t)(t * 256 + s) * 8u + (uint32_t)l;
            fg = g->col[i] >> 4;
            bg = g->col[i] & 15u;
            p = g->pat[i];
        }
        const uint32_t ok = (p & eqmask(w0, w1, fg * 0x01010101u)) | (~p & 0xFFu & eqmask(w0, w1, bg * 0x01010101u));
        bad += 8 - __builtin_popcount(ok);
    }
    return bad;
}

static int dominant(const uint8_t *cell) {
    uint8_t cnt[16] = {0};
    for (int l = 0; l < 8; l++)
        for (int x = 0; x < 8; x++) cnt[cell[l * 256 + x] & 15]++;
    int best = 0;
    for (int c = 1; c < 16; c++)
        if (cnt[c] > cnt[best]) best = c;
    return best;
}

static inline bool uniform(const uint8_t *cell, uint32_t *c4) {
    const uint32_t *w = (const uint32_t *)(const void *)cell;
    const uint32_t v = w[0];
    if (v != (v & 0xFF) * 0x01010101u) return false;
    for (int l = 0; l < 8; l++)
        if (w[l * 64] != v || w[l * 64 + 1] != v) return false;
    *c4 = v;
    return true;
}

static inline bool same(const uint8_t *a, const uint8_t *b) {
    const uint32_t *x = (const uint32_t *)(const void *)a, *y = (const uint32_t *)(const void *)b;
    for (int l = 0; l < 8; l++)
        if (x[l * 64] != y[l * 64] || x[l * 64 + 1] != y[l * 64 + 1]) return false;
    return true;
}

static int alloc(g2buf_t *g, int t) {
    while (g->freeat[t] < g->nfree[t]) {
        const int s = g->freeslot[t][g->freeat[t]++];
        if (g->claim[t * 256 + s] != g->gen) return s;
    }
    return -1;
}

void g2buf_picture(g2buf_t *g, const uint8_t *cv, const uint8_t *prev) {
    if (g->state != G2_IDLE) return;
    const int F = g->front, T = F ^ 1;
    if (++g->gen == 0) {
        memset(g->claim, 0, sizeof g->claim);
        g->gen = 1;
    }
    memset(&g->now, 0, sizeof g->now);
    // the slots the shown table doesn't use: those neither table uses first
    for (int t = 0; t < 3; t++) {
        int n = 0;
        for (int pass = 0; pass < 2; pass++)
            for (int s = G2_SOLIDS; s < 256; s++) {
                const int gs = t * 256 + s;
                if (g->ref[F][gs] == 0 && (g->ref[T][gs] == 0) == (pass == 0)) g->freeslot[t][n++] = (uint16_t)s;
            }
        g->nfree[t] = n;
        g->freeat[t] = 0;
    }
    uint8_t *names = g->names[T];
    const uint8_t *shown = g->names[F];
    uint8_t done[768];
    memset(done, 0, sizeof done);
    for (int k = 0; k < 768; k++) {
        const int idx = g->order[k >> 5] * 32 + (k & 31);
        const int t = idx >> 8, p = idx & 255;
        const size_t off = (size_t)(t * 64 + (p >> 5) * 8) * 256 + (size_t)(p & 31) * 8;
        const uint8_t *cell = cv + off;
        int s;
        uint32_t c4;
        if (uniform(cell, &c4)) {
            s = (int)(c4 & 15);
            g->now.cells_solid++;
        } else if (prev && shown[idx] >= G2_SOLIDS && same(cell, prev + off)) {
            s = shown[idx];                  // as it is on the TV: both tables share its slot
            g->claim[t * 256 + s] = g->gen;
            g->now.cells_kept++;
        } else {
            s = names[idx];
            if (s < G2_SOLIDS || g->ref[F][t * 256 + s] || g->claim[t * 256 + s] == g->gen) s = alloc(g, t);
            if (s < 0) {
                // no slot left: the nearest of what the TV will have anyway, the
                // cell as it is now, its neighbours' slots, or its main colour
                int cand[6], nc = 0;
                cand[nc++] = dominant(cell);
                if (shown[idx] >= G2_SOLIDS) cand[nc++] = shown[idx];
                if ((idx & 31) && done[idx - 1]) cand[nc++] = names[idx - 1];
                if ((idx & 31) != 31 && done[idx + 1]) cand[nc++] = names[idx + 1];
                if ((idx & 255) >= 32 && done[idx - 32]) cand[nc++] = names[idx - 32];
                if ((idx & 255) < 224 && done[idx + 32]) cand[nc++] = names[idx + 32];
                int best = cand[0], bm = 65;
                for (int k = 0; k < nc; k++) {
                    const int m = misses(g, cell, t, cand[k]);
                    if (m < bm) { bm = m; best = cand[k]; }
                }
                s = best;
                if (s >= G2_SOLIDS) g->claim[t * 256 + s] = g->gen;
                g->now.overflow++;
            } else {
                g->claim[t * 256 + s] = g->gen;
                encode(g, cell, (unsigned)(t * 256 + s));
                g->now.cells_drawn++;
            }
        }
        if (names[idx] != s) {
            g->ref[T][t * 256 + names[idx]]--;
            g->ref[T][t * 256 + s]++;
            names[idx] = (uint8_t)s;
            mark(g, (uint32_t)((T ? AT_NAMES1 : AT_NAMES0) + idx));
        }
        done[idx] = 1;
    }
    g->cursor = 0;
    g->state = G2_WRITE;
}

// ---- the lists ---------------------------------------------------------------------
// Runs of the bytes still to write, in VRAM's order, at per cycles a byte,
// until limit; a gap of up to `gap` bytes already right is written over
// rather than starting a new run. True when none are left.
static bool emit(g2buf_t *g, uint8_t *list, size_t *len, uint32_t *cost, uint32_t limit, uint32_t per, uint32_t gap) {
    for (;;) {
        const uint32_t i = next_marked(g, g->cursor);
        if (i >= SPACE) {
            g->cursor = SPACE;
            return true;
        }
        g->cursor = i;
        if (*cost + G2_RUN_T + per > limit || *len + 5 > LIST_ROOM) return false;
        uint32_t end;
        uint16_t addr;
        const uint8_t *src;
        region(g, i, &end, &addr, &src);
        uint32_t last = i;
        for (uint32_t j = i + 1; j < end && j - i < 255; j++) {
            if (marked(g, j)) last = j;
            else if (j - last > gap) break;
        }
        uint32_t n = last - i + 1;
        const uint32_t room = (limit - *cost - G2_RUN_T) / per, lroom = (uint32_t)(LIST_ROOM - *len - 4);
        if (n > room) n = room;
        if (n > lroom) n = lroom;
        uint8_t *o = list + *len;
        o[0] = 1;
        o[1] = (uint8_t)addr;
        o[2] = (uint8_t)(addr >> 8 | 0x40);
        o[3] = (uint8_t)n;
        memcpy(o + 4, src, n);
        *len += 4 + n;
        *cost += G2_RUN_T + per * n;
        for (uint32_t k = i; k < i + n; k++) g->dirty[k >> 5] &= ~(1u << (k & 31));
        g->now.runs++;
        g->cursor = i + n;
    }
}

static void flip(g2buf_t *g, uint8_t *list, size_t *len, uint32_t *cost) {
    const int T = g->front ^ 1;
    list[(*len)++] = 3;
    list[(*len)++] = (uint8_t)(T ? 0x07 : 0x06);   // names at $1C00 or $1800
    list[(*len)++] = 0x82;
    *cost += G2_REG_T;
    g->front = T;
    g->state = G2_IDLE;
    g->last = g->now;
}

bool g2buf_vblank(g2buf_t *g, uint8_t *list, size_t *len, uint32_t *cost, uint32_t limit) {
    if (g->state == G2_IDLE) return false;
    g->now.lists++;
    if (g->state == G2_WRITE) {
        if (!emit(g, list, len, cost, limit - G2_REG_T, G2_VBYTE_T, 4)) return false;
        g->state = G2_FLIP;
    }
    if (g->hold) return false;
    flip(g, list, len, cost);
    return true;
}

void g2buf_active(g2buf_t *g, uint8_t *list, size_t *len, uint32_t *cost, uint32_t limit) {
    if (g->state == G2_WRITE && emit(g, list, len, cost, limit, G2_ABYTE_T, 3)) g->state = G2_FLIP;
}

uint32_t g2buf_pending(const g2buf_t *g) {
    uint32_t n = 0;
    for (int i = 0; i < 432; i++) n += (uint32_t)__builtin_popcount(g->dirty[i]);
    return n;
}
