// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// poly.h -- flat polygons filled into a canvas of colours, a byte a pixel,
// for a picture drawn in painter's order (the far things first) and shown
// on the console with lib/g2buf.
//
//   static uint8_t pix[POLY_W * POLY_H];
//   poly_canvas c;
//   poly_init(&c, pix);                 // all of it; c.y0 = 16 keeps a HUD's rows
//   poly_clear(&c, C_LBLUE);            // the sky
//   poly_v quad[4] = {{x0, y0}, ...};   // in 1/16 pixel, either winding
//   poly_fill(&c, quad, 4, C_DGREEN);
//
// A polygon must be convex. Its corners are in 1/16 of a pixel (POLY_SUB),
// so a slow edge still moves smoothly, and may be far off the screen: past
// a guard band of 8,192 pixels the polygon is cut to it first, so the
// sums stay in 32 bits. A pixel is filled when its centre is inside (to 1/256
// pixel), and the left and top edges are in, the right and bottom ones out, so two
// polygons that share an edge fill each pixel once.
//
// poly_area2() is twice the signed area, > 0 for a polygon that goes
// clockwise on the screen (y down): a face seen from behind is < 0, which
// is how a closed model drops its back faces.
//
// Plain C, no floats: the same pixels on the cart and on the computer.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define POLY_W 256
#define POLY_H 192
#define POLY_SUB 16                     // corners in 1/16 pixel
#define POLY_MAXV 16                    // corners a polygon may have (after the guard band's cut: + 4)

typedef struct { int32_t x, y; } poly_v;

typedef struct {
    uint8_t *pix;                       // POLY_W x POLY_H, a colour (0-15) a byte, row by row
    int x0, x1, y0, y1;                 // what is drawn: x0 <= x < x1, y0 <= y < y1
    uint32_t faces, spans;              // polygons and rows filled, for a bench (poly_counts_clear)
} poly_canvas;

void poly_init(poly_canvas *c, uint8_t *pix);
void poly_clear(poly_canvas *c, uint8_t colour);            // the clip rectangle, one colour
void poly_rect(poly_canvas *c, int x, int y, int w, int h, uint8_t colour);   // whole pixels, clipped
void poly_fill(poly_canvas *c, const poly_v *v, int n, uint8_t colour);
int64_t poly_area2(const poly_v *v, int n);
static inline void poly_counts_clear(poly_canvas *c) { c->faces = c->spans = 0; }
