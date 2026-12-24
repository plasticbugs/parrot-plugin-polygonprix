// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// lib/fix3d's smoke test (the kit's own), run by lib/test.sh
#define _GNU_SOURCE             // M_PI, with Linux's C library
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "fix3d/fix3d.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

int main(void) {
    double worst = 0;
    for (int a = 0; a < 65536; a += 7) {
        const double e = fabs(fx3_sin((uint16_t)a) / 32767.0 - sin(a * 2 * M_PI / 65536));
        if (e > worst) worst = e;
    }
    CHECK(worst < 0.0002, "sin off by %f", worst);
    worst = 0;
    for (int a = 0; a < 65536; a += 97) {
        const double r = a * 2 * M_PI / 65536;
        const uint16_t got = fx3_atan2((int32_t)(sin(r) * 100000), (int32_t)(cos(r) * 100000));
        double e = abs((int16_t)(uint16_t)(got - a)) * 360.0 / 65536;
        if (e > worst) worst = e;
    }
    CHECK(worst < 0.1, "atan2 off by %f degrees", worst);
    CHECK(fx3_isqrt(1000000) == 1000 && fx3_isqrt(99) == 9 && fx3_isqrt(1ULL << 40) == 1u << 20, "isqrt");
    // a camera at the origin facing east (yaw 90): a point 10 east is ahead, one 10 north is to its left
    fx3_cam c;
    fx3_cam_set(&c, (fx3_v){0, 0, 0}, FX3_DEG(90), 0, 128 * 16, 96 * 16, 128, 16);
    fx3_v p = fx3_to_cam(&c, (fx3_v){2560, 0, 0});
    CHECK(abs(p.x) <= 2 && abs(p.z - 2560) <= 2, "ahead: %d %d %d", p.x, p.y, p.z);
    p = fx3_to_cam(&c, (fx3_v){0, 0, 2560});
    CHECK(abs(p.x + 2560) <= 2 && abs(p.z) <= 2, "left: %d %d %d", p.x, p.y, p.z);
    // projection: 1 right and 1 up at 2 ahead is half the focal length off the centre
    poly_v s;
    fx3_project(&c, (fx3_v){256, 256, 512}, &s);
    CHECK(s.x == 128 * 16 + 64 * 16 && s.y == 96 * 16 - 64 * 16, "project %d %d", s.x, s.y);
    // looking down 30 degrees: a point ahead on the level is above the centre
    fx3_cam_set(&c, (fx3_v){0, 0, 0}, 0, (int16_t)FX3_DEG(30), 128 * 16, 96 * 16, 128, 16);
    p = fx3_to_cam(&c, (fx3_v){0, 0, 2560});
    CHECK(p.y > 1200 && p.y < 1360 && p.z > 2150 && p.z < 2300, "pitch %d %d", p.y, p.z);
    // a quad that crosses the near plane is cut there
    fx3_cam_set(&c, (fx3_v){0, 0, 0}, 0, 0, 128 * 16, 96 * 16, 128, 64);
    const fx3_v q[4] = {{-256, -256, -512}, {256, -256, -512}, {256, -256, 2560}, {-256, -256, 2560}};
    poly_v sq[8];
    const int n = fx3_face(&c, q, 4, sq);
    CHECK(n == 4, "cut quad: %d corners", n);
    for (int i = 0; i < n; i++) CHECK(sq[i].y > 96 * 16, "below the horizon");
    printf(fails ? "lib/fix3d: %d FAILED\n" : "lib/fix3d: ok\n", fails);
    return fails != 0;
}
