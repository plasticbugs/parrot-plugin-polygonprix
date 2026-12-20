// lib/g2buf's smoke test (the kit's own), run by lib/test.sh: polygons
// filled with lib/poly, each picture through g2buf, its lists played into
// a model of the console's VRAM. The TV must show the last picture until
// the list that switches, then the new one, never a mix, and each 8x1 run
// of it as the canvas has it (two colours or fewer: exactly).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "g2buf/g2buf.h"
#include "poly/poly.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint8_t vram[16384], reg2 = 0x06;

// the screen the VRAM shows (Graphics II, the kernel's tables)
static void show(uint8_t *out) {
    const unsigned names = (unsigned)(reg2 & 0x0F) << 10;
    for (int y = 0; y < 192; y++)
        for (int cx = 0; cx < 32; cx++) {
            const unsigned ch = vram[names + (unsigned)(y >> 3) * 32 + (unsigned)cx];
            const unsigned t = ((unsigned)(y >> 6) << 8 | ch) * 8 + (unsigned)(y & 7);
            const uint8_t bits = vram[t], col = vram[0x2000 + t];
            for (int b = 0; b < 8; b++) {
                uint8_t c = bits >> (7 - b) & 1 ? col >> 4 : col & 15;
                out[y * 256 + cx * 8 + b] = c ? c : 1;      // 0 is the backdrop, black
            }
        }
}

static uint8_t want_shown[256 * 192], now[256 * 192];
static int runs_off(const uint8_t *shown, const uint8_t *cv);
static int switches;

// one part of a list; after each command, the screen must be what it was,
// but at a switch. Returns the cost by the kernel's table.
static const uint8_t *run_part(const uint8_t *p, int blank, uint32_t *cost, const uint8_t *next_pic) {
    for (;;) {
        const uint8_t op = *p++;
        if (op == 0) { *cost += G2_END_T; return p; }
        if (op == 1) {
            unsigned a = (unsigned)(p[0] | (p[1] & 0x3F) << 8), n = p[2];
            CHECK(p[1] & 0x40, "a write without the write bit");
            CHECK(n >= 1, "an empty run");
            p += 3;
            for (unsigned i = 0; i < n; i++) vram[(a + i) & 0x3FFF] = *p++;
            *cost += G2_RUN_T + (blank ? G2_VBYTE_T : G2_ABYTE_T) * n;
        } else if (op == 2) {
            unsigned n = *p++;
            p += n;
            *cost += G2_PSG_T(n);
        } else if (op == 3) {
            CHECK(blank, "a register in the active part");
            CHECK(p[1] == 0x82, "a register other than 2");
            show(now);
            if (memcmp(now, want_shown, sizeof now)) CHECK(0, "the TV changed before a switch");
            reg2 = p[0];
            p += 2;
            *cost += G2_REG_T;
            if (next_pic) memcpy(want_shown, next_pic, sizeof want_shown);
            else memset(want_shown, 1, sizeof want_shown);
            switches++;
            show(now);
            if (next_pic && runs_off(now, next_pic)) CHECK(0, "a switch to a picture not as drawn");
            memcpy(want_shown, now, sizeof now);
        } else {
            CHECK(0, "bad command %d", op);
            return p;
        }
    }
}

static void check_still(void) {
    show(now);
    if (memcmp(now, want_shown, sizeof now)) {
        CHECK(0, "the TV changed outside a switch");
        memcpy(want_shown, now, sizeof now);         // once
    }
}

static uint32_t rnd = 12345;
static int rn(int n) { rnd = rnd * 1103515245u + 12345u; return (int)((rnd >> 8) % (unsigned)n); }

static uint8_t canvas[2][256 * 192], expect[256 * 192];
static g2buf_t g;

// what the TV should show for a canvas: runs of two colours or fewer as they are
static int runs_off(const uint8_t *shown, const uint8_t *cv) {
    int bad = 0;
    for (int i = 0; i < 256 * 192; i += 8) {
        int n = 0;
        uint8_t seen[8];
        for (int k = 0; k < 8; k++) {
            int j = 0;
            while (j < n && seen[j] != cv[i + k]) j++;
            if (j == n) seen[n++] = cv[i + k];
        }
        if (n <= 2 && memcmp(shown + i, cv + i, 8)) bad++;
    }
    return bad;
}

int main(void) {
    g2buf_init(&g);
    static uint8_t list[4096];
    memset(want_shown, 1, sizeof want_shown);
    uint32_t worst_blank = 0, worst = 0, pictures = 0, lists = 0, bytes = 0;
    int k = 0;
    poly_canvas pc;
    for (int frame = 0; frame < 900; frame++) {
        if (g2buf_idle(&g)) {
            // a scene: sky, ground, a road of quads, some boxes, moving
            poly_init(&pc, canvas[k]);
            poly_rect(&pc, 0, 0, 256, 16, 1);                // a HUD band
            pc.y0 = 16;
            for (int x = 0; x < 64; x++) canvas[k][3 * 256 + 8 + x] = 15;
            poly_clear(&pc, 5);
            const int sh = frame % 160 - 80;
            poly_v ground[4] = {{0, 70 * 16}, {256 * 16, 70 * 16}, {256 * 16, 192 * 16}, {0, 192 * 16}};
            poly_fill(&pc, ground, 4, 12);
            for (int s = 0; s < 12; s++) {
                const int y0 = 70 + s * 10, y1 = y0 + 10, w0 = 4 + s * 12, w1 = w0 + 12, cx = 128 + sh * s / 12;
                poly_v road[4] = {{(cx - w0) * 16, y0 * 16}, {(cx + w0) * 16, y0 * 16}, {(cx + w1) * 16 + 3, y1 * 16}, {(cx - w1) * 16 - 5, y1 * 16}};
                poly_fill(&pc, road, 4, 14);
                poly_v kerb[4] = {{(cx - w0) * 16, y0 * 16}, {(cx - w0 + 2 + s) * 16, y0 * 16}, {(cx - w1 + 2 + s) * 16, y1 * 16}, {(cx - w1) * 16, y1 * 16}};
                poly_fill(&pc, kerb, 4, (s + frame / 3) & 1 ? 15 : 8);
            }
            for (int b = 0; b < 6; b++) {
                const int x = rn(300) - 20, y = 40 + rn(150), w = 4 + rn(40), h = 4 + rn(30);
                poly_v box[3] = {{x * 16, y * 16}, {(x + w) * 16 + rn(16), (y + h / 2) * 16}, {x * 16 + rn(40), (y + h) * 16}};
                poly_fill(&pc, box, 3, (uint8_t)(2 + rn(14)));
            }
            g2buf_picture(&g, canvas[k], pictures ? canvas[k ^ 1] : NULL);
            pictures++;
            bytes += g.now.bytes;
            k ^= 1;
        }
        size_t len = 0;
        uint32_t cost = G2_START_T;
        g2buf_vblank(&g, list, &len, &cost, G2_BLANK_LIMIT - G2_END_T);
        list[len++] = 0;
        cost += G2_END_T;
        static const uint8_t psg[10] = {0x80, 0, 0x9F, 0xA0, 0, 0xBF, 0xC0, 0, 0xDF, 0xFF};
        list[len++] = 2;
        list[len++] = 10;
        memcpy(list + len, psg, 10);
        len += 10;
        cost += G2_PSG_T(10);
        g2buf_active(&g, list, &len, &cost, G2_LIST_LIMIT - G2_END_T);
        list[len++] = 0;
        CHECK(len <= 4096, "a list of %zu bytes", len);
        // the console runs it
        uint32_t c = G2_START_T;
        const uint8_t *pic = pictures ? canvas[k ^ 1] : NULL;
        const uint8_t *p = run_part(list, 1, &c, pic);
        check_still();
        if (c > worst_blank) worst_blank = c;
        p = run_part(p, 0, &c, pic);
        check_still();
        CHECK((size_t)(p - list) == len, "the list's end");
        if (c > worst) worst = c;
        lists++;
    }
    CHECK(worst_blank <= G2_BLANK_LIMIT, "a blank part of %u T", worst_blank);
    CHECK(worst <= G2_LIST_LIMIT, "a list of %u T", worst);
    CHECK(switches == (int)pictures + 1, "%d switches for %u pictures and the start", switches, pictures);
    // the last picture shown: its runs of one or two colours exactly
    show(now);
    const int off = runs_off(now, canvas[k ^ 1]);
    (void)expect;
    CHECK(off == 0, "%d runs of the last picture aren't as drawn", off);
    CHECK(g.last.overflow == 0, "%u cells overflowed", g.last.overflow);
    printf("lib/g2buf: %u pictures in %u lists, %u bytes a picture, worst blank part %u T, list %u T\n",
           pictures, lists, bytes / (pictures ? pictures : 1), worst_blank, worst);
    printf(fails ? "lib/g2buf: %d FAILED\n" : "lib/g2buf: ok\n", fails);
    return fails != 0;
}
