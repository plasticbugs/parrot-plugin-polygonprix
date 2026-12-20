// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// g2buf.h -- a whole picture drawn on the cart, shown on the console in
// Graphics II without tearing, for a frame plugin (cvframes.h). The plugin
// draws each picture into a 256x192 canvas, a colour a byte (lib/poly);
// g2buf turns it into the console's tiles and writes them where the TV
// can't see them yet, over as many TV frames as they take, then shows the
// whole picture at once in a vertical blank.
//
// How: the console keeps two name tables, at $1800 (shown with VDP
// register 2 = 6) and $1C00 (7). Each third of the screen has 256 tiles
// (slots) in the pattern and colour tables, shared by both name tables.
// A new picture goes into the name table that isn't shown, and only into
// slots the shown table doesn't use, so nothing on the TV changes until
// the list that sets register 2. Slots 0-15 of each third are one colour
// each and stay so: a cell of one colour costs a name byte. A cell that
// hasn't changed since the last picture keeps its slot in both tables. A
// cell that changes takes the slot it had two pictures ago, when the shown
// table doesn't use it, and only the bytes that differ are written: an
// edge that moves costs its pattern bytes, as in a plain bitmap. Each 8x1
// run of a cell gets two colours, the ones it has; with three or more, the
// two most common, the rest drawn as the nearer of them. When a third runs
// out of slots, a cell gets the nearest look it can without one (counted
// in g2buf_stats.overflow): as it was in the last picture, a neighbour's
// slot, or its most common colour. The rows get their slots in the order
// g2buf_order() gives (top to bottom unless it's called), so a plugin puts
// what matters most first: its score line, then the near parts of a 3D
// picture before the far ones at the horizon.
//
//   static g2buf_t g2;
//   static uint8_t canvas[2][POLY_W * POLY_H];      // this picture and the last
//   g2buf_init(&g2);                                 // after cvf_start(): the frame kernel's VRAM
//   each TV frame, when making the next list:
//     if (g2buf_idle(&g2)) { draw canvas[k]; g2buf_picture(&g2, canvas[k], canvas[k ^ 1]); k ^= 1; }
//     cost = G2_START_T;  len = 0;
//     g2buf_vblank(&g2, list, &len, &cost, G2_BLANK_LIMIT - G2_END_T);  // writes at 23 T, then the switch
//     list[len++] = 0;  cost += G2_END_T;
//     ... PSG bytes (2, n, ...) ...
//     g2buf_active(&g2, list, &len, &cost, G2_LIST_LIMIT - G2_END_T);  // writes at 31 T
//     list[len++] = 0;
//     offer it with cvf_publish() until it's taken (never drop one: g2buf counts on every list)
//   (the limits less G2_END_T: the end byte each part needs)
//
// A picture is on the TV from the frame whose list switched to it
// (g2buf_vblank() returns true then). Every list is safe to run twice, as
// the frame kernel needs: absolute writes and a register.
//
// The kernel's VRAM: patterns $0000, colours $2000, names $1800 (and
// $1C00 here), sprites off at $1B00. Plain C, the same on the cart and
// the computer.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// what the frame kernel's commands cost, in Z80 cycles (gbkernel.asm's header)
#define G2_FRAME_T   (262 * 228)
#define G2_BLANK_T   (70 * 228)
#define G2_START_T   480                     // the frame's start (660 with CONTROLLER2)
#define G2_RUN_T     106
#define G2_VBYTE_T   23
#define G2_ABYTE_T   31
#define G2_REG_T     114
#define G2_END_T     54
#define G2_PSG_T(n)  (75 + 52 * (n))
#define G2_BLANK_LIMIT (G2_BLANK_T - 2000)  // the first part ends inside the blank
#define G2_LIST_LIMIT  (G2_FRAME_T - 4000)  // and the list well inside its frame

#define G2_SOLIDS 16                         // slots 0-15 of each third: colour n, all of it

enum { G2_IDLE, G2_WRITE, G2_FLIP };

typedef struct {
    uint32_t cells_solid;                    // cells of one colour (a name byte)
    uint32_t cells_kept;                     // cells as they were (nothing)
    uint32_t cells_drawn;                    // cells written into a slot
    uint32_t overflow;                       // cells drawn in one colour for want of a slot
    uint32_t bytes;                          // VRAM bytes the picture needs written
    uint32_t runs;                           // and the runs they went in
    uint32_t lists;                          // lists the picture took, to the one that showed it
} g2buf_stats;

typedef struct {
    // the console's VRAM as it will be once every list given out has run
    uint8_t pat[6144], col[6144];            // slot s of third t: bytes (t * 256 + s) * 8 ...
    uint8_t names[2][768];                   // $1800 and $1C00
    uint16_t ref[2][768];                    // names in each table that point at each slot
    uint16_t claim[768];                     // a slot's picture number while this picture has it
    uint16_t gen;
    uint32_t dirty[432];                     // a bit a byte: patterns, names $1800, names $1C00, colours
    uint32_t cursor;                         // where the writes have got to
    uint16_t freeslot[3][256];               // slots the shown table doesn't use, this picture's
    int nfree[3], freeat[3];
    int front;                               // the table on the TV: 0 ($1800) or 1 ($1C00)
    int state;                               // G2_IDLE, G2_WRITE or G2_FLIP
    uint8_t dist[16][16];                    // how far apart two colours look
    uint8_t order[24];                       // the rows of cells in the order they get slots
    bool hold;                               // the plugin's: a picture that's written waits for its switch
    g2buf_stats last, now;                   // the last picture shown, and the one being written
} g2buf_t;

void g2buf_init(g2buf_t *g);
static inline bool g2buf_idle(const g2buf_t *g) { return g->state == G2_IDLE; }

// the canvas (POLY_W x POLY_H, a colour 0-15 a byte) as the next picture,
// into the table that isn't shown; prev is the canvas of the picture on the
// TV now (its unchanged cells keep their slots), or NULL. Only when idle.
void g2buf_picture(g2buf_t *g, const uint8_t *canvas, const uint8_t *prev);

// The list's vertical-blank part: the switch if it's due, then writes at
// 23 T until *cost would pass limit (or the list's 4K), then the switch if
// they're all done. True when this list switches the TV to the picture.
// While g->hold is set, a picture whose writes are done waits for its
// switch: a plugin that wants its pictures a steady time apart (say every
// other frame, each shown two frames after it was drawn) holds it until
// then, so one that was quick to write doesn't come early and leave the
// next one to look late.
bool g2buf_vblank(g2buf_t *g, uint8_t *list, size_t *len, uint32_t *cost, uint32_t limit);
// The active-display part: writes at 31 T. The switch comes at the next
// list's start when they're done.
void g2buf_active(g2buf_t *g, uint8_t *list, size_t *len, uint32_t *cost, uint32_t limit);

// the order the 24 rows of cells get their slots in (each row once)
void g2buf_order(g2buf_t *g, const uint8_t rows[24]);

// the bytes still to write for the picture being sent
uint32_t g2buf_pending(const g2buf_t *g);
