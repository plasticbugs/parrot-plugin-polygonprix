// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// fix3d.h -- a small 3D toolkit in fixed point for flat-shaded pictures
// (lib/poly fills them, lib/g2buf shows them): angles, sines, a camera's
// rotation, points into the camera's space, polygons cut at the near
// plane, and points onto the screen in lib/poly's 1/16 pixels.
//
//   fx3_cam cam;                        // where it looks from, and how
//   fx3_cam_set(&cam, eye, yaw, pitch, 128 * 16, 96 * 16, 180);
//   fx3_v p = fx3_to_cam(&cam, world_point);        // x right, y up, z ahead
//   if (p.z >= FX3_NEAR) { poly_v s; fx3_project(&cam, p, &s); }
//   a face partly behind: n = fx3_clip_near(in, n, out); then project each
//
// Units: a point's coordinates are whatever the plugin picks, the same on
// all three axes (a racing game: 1/256 m, which reaches 8,000 km in 32
// bits). Angles are 16 bits a turn (FX3_DEG(90) is 16384); yaw turns
// right from +z (north) toward +x (east), pitch looks down. Sines are Q15,
// the camera's rotation Q14. Products go through 64 bits (one SMULL on the
// cart's M33), and a point costs one 32-bit divide to project. No floats:
// the same picture on the cart and on the computer.
#pragma once
#include <stdint.h>

#include "poly/poly.h"

#define FX3_DEG(d) ((uint16_t)((d) * 65536L / 360))
#define FX3_ONE 16384                   // 1.0 in the rotation's Q14

typedef struct { int32_t x, y, z; } fx3_v;

int32_t fx3_sin(uint16_t a);            // Q15: -32767 .. 32767
static inline int32_t fx3_cos(uint16_t a) { return fx3_sin((uint16_t)(a + 16384)); }
uint16_t fx3_atan2(int32_t y, int32_t x);   // the angle of (x, y): 0 along +x, 16384 along +y
uint32_t fx3_isqrt(uint64_t v);

typedef struct {
    fx3_v eye;                          // where the camera is
    int32_t m[3][3];                    // world -> camera, Q14
    int32_t cx, cy;                     // the screen's centre, 1/16 pixel
    int32_t focal;                      // pixels to a unit sideways at a unit ahead (the field of view)
    int32_t near;                       // nothing nearer than this is drawn (the plugin's units)
} fx3_cam;

// yaw right from +z, pitch down; no roll (the horizon stays level)
void fx3_cam_set(fx3_cam *c, fx3_v eye, uint16_t yaw, int16_t pitch, int32_t cx, int32_t cy, int32_t focal,
                 int32_t near);
fx3_v fx3_to_cam(const fx3_cam *c, fx3_v p);               // a world point in the camera's space
fx3_v fx3_dir_to_cam(const fx3_cam *c, fx3_v d);           // a direction (no move): the sky, far hills
// p.z >= c->near: p on the screen, 1/16 pixel (lib/poly's poly_v)
void fx3_project(const fx3_cam *c, fx3_v p, poly_v *s);
// Sutherland-Hodgman at z = near: the part of the polygon in front, n + 1 corners at most
int fx3_clip_near(const fx3_cam *c, const fx3_v *in, int n, fx3_v *out);
// a polygon in the camera's space onto the screen, cut at the near plane
// first if it needs it: the corners in s, their count returned (0: none of it in front)
int fx3_face(const fx3_cam *c, const fx3_v *v, int n, poly_v *s);
