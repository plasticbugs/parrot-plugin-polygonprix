// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// hud.c -- text and panels drawn straight into the canvas, on the 8-pixel
// grid, so each run of 8 has just the text's two colours.
#include <stdio.h>

#include "font8.h"
#include "game.h"

static int glyph(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch < 32 || ch > 95) ch = '?';
    return ch - 32;
}

void text(uint8_t *pix, int col, int row, const char *s, uint8_t fg, uint8_t bg) {
    for (; *s && col < 32; s++, col++) {
        if (col < 0) continue;
        const uint8_t *g = font8[glyph(*s)];
        for (int r = 0; r < 8; r++) {
            uint8_t *p = pix + (row * 8 + r) * POLY_W + col * 8;
            for (int b = 0; b < 8; b++) p[b] = g[r] >> (7 - b) & 1 ? fg : bg;
        }
    }
}

void text2(uint8_t *pix, int col, int row, const char *s, uint8_t fg, uint8_t bg) {
    for (; *s && col < 31; s++, col += 2) {
        if (col < 0) continue;
        const uint8_t *g = font8[glyph(*s)];
        for (int r = 0; r < 16; r++) {
            uint8_t *p = pix + (row * 8 + r) * POLY_W + col * 8;
            for (int b = 0; b < 16; b++) p[b] = g[r / 2] >> (7 - b / 2) & 1 ? fg : bg;
        }
    }
}

void panel(uint8_t *pix, int col, int row, int cols, int rows, uint8_t colour) {
    for (int y = row * 8; y < (row + rows) * 8 && y < POLY_H; y++)
        for (int x = col * 8; x < (col + cols) * 8 && x < POLY_W; x++) pix[y * POLY_W + x] = colour;
}

void fmt_time(char *out, uint32_t frames) {
    const uint32_t cs = (uint32_t)((uint64_t)frames * 100 * 1001 / 60000);     // 59.94 frames a second
    snprintf(out, 12, "%u'%02u.%02u", (unsigned)(cs / 6000 % 10), (unsigned)(cs / 100 % 60), (unsigned)(cs % 100));
}
