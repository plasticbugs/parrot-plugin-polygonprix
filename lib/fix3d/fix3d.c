// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// fix3d.c -- see fix3d.h.
#include "fix3d.h"

// sin over a quarter turn, 256 steps and the end, Q15
static const int16_t quarter[257] = {
    0, 201, 402, 603, 804, 1005, 1206, 1407, 1608, 1809, 2009, 2210,
    2410, 2611, 2811, 3012, 3212, 3412, 3612, 3811, 4011, 4210, 4410, 4609,
    4808, 5007, 5205, 5404, 5602, 5800, 5998, 6195, 6393, 6590, 6786, 6983,
    7179, 7375, 7571, 7767, 7962, 8157, 8351, 8545, 8739, 8933, 9126, 9319,
    9512, 9704, 9896, 10087, 10278, 10469, 10659, 10849, 11039, 11228, 11417, 11605,
    11793, 11980, 12167, 12353, 12539, 12725, 12910, 13094, 13279, 13462, 13645, 13828,
    14010, 14191, 14372, 14553, 14732, 14912, 15090, 15269, 15446, 15623, 15800, 15976,
    16151, 16325, 16499, 16673, 16846, 17018, 17189, 17360, 17530, 17700, 17869, 18037,
    18204, 18371, 18537, 18703, 18868, 19032, 19195, 19357, 19519, 19680, 19841, 20000,
    20159, 20317, 20475, 20631, 20787, 20942, 21096, 21250, 21403, 21554, 21705, 21856,
    22005, 22154, 22301, 22448, 22594, 22739, 22884, 23027, 23170, 23311, 23452, 23592,
    23731, 23870, 24007, 24143, 24279, 24413, 24547, 24680, 24811, 24942, 25072, 25201,
    25329, 25456, 25582, 25708, 25832, 25955, 26077, 26198, 26319, 26438, 26556, 26674,
    26790, 26905, 27019, 27133, 27245, 27356, 27466, 27575, 27683, 27790, 27896, 28001,
    28105, 28208, 28310, 28411, 28510, 28609, 28706, 28803, 28898, 28992, 29085, 29177,
    29268, 29358, 29447, 29534, 29621, 29706, 29791, 29874, 29956, 30037, 30117, 30195,
    30273, 30349, 30424, 30498, 30571, 30643, 30714, 30783, 30852, 30919, 30985, 31050,
    31113, 31176, 31237, 31297, 31356, 31414, 31470, 31526, 31580, 31633, 31685, 31736,
    31785, 31833, 31880, 31926, 31971, 32014, 32057, 32098, 32137, 32176, 32213, 32250,
    32285, 32318, 32351, 32382, 32412, 32441, 32469, 32495, 32521, 32545, 32567, 32589,
    32609, 32628, 32646, 32663, 32678, 32692, 32705, 32717, 32728, 32737, 32745, 32752,
    32757, 32761, 32765, 32766, 32767,
};

int32_t fx3_sin(uint16_t a) {
    const unsigned q = a >> 14, i = a & 0x3FFF;             // the quarter, and where in it
    const unsigned k = q & 1 ? 0x4000 - i : i;              // 0 .. 16384, mirrored in the 2nd and 4th
    const unsigned j = k >> 6, f = k & 63;
    int32_t s = quarter[j];
    if (f) s += (int32_t)(((quarter[j + 1] - quarter[j]) * (int32_t)f) >> 6);
    return q & 2 ? -s : s;
}

uint16_t fx3_atan2(int32_t y, int32_t x) {
    if (!x && !y) return 0;
    const int64_t ax = x < 0 ? -(int64_t)x : x, ay = y < 0 ? -(int64_t)y : y;
    // atan of t = small / big in 0..1, as a polynomial: a 45-degree octant is 8192
    const int64_t big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    const int32_t t = (int32_t)((small << 15) / big);       // Q15, 0..32768
    // atan(t) / (pi/4) ~= t + t (1 - t) (0.31157 + 0.08442 t) for t in 0..1, within 0.09
    // degree; 8192 an octant
    const int64_t u = (int64_t)t * (32768 - t) >> 15;
    const int32_t a = (int32_t)((t + (u * (10210 + ((2766LL * t) >> 15)) >> 15)) >> 2);
    int32_t ang = ax > ay ? a : 16384 - a;                  // in the first quadrant
    if (x < 0) ang = 32768 - ang;
    if (y < 0) ang = -ang;
    return (uint16_t)ang;
}

uint32_t fx3_isqrt(uint64_t v) {
    uint64_t r = 0, b = 1ULL << 62;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return (uint32_t)r;
}

void fx3_cam_set(fx3_cam *c, fx3_v eye, uint16_t yaw, int16_t pitch, int32_t cx, int32_t cy, int32_t focal,
                 int32_t near) {
    const int32_t sy = fx3_sin(yaw) >> 1, cyw = fx3_cos(yaw) >> 1;     // Q14
    const int32_t sp = fx3_sin((uint16_t)pitch) >> 1, cp = fx3_cos((uint16_t)pitch) >> 1;
    // turn by -yaw about y, then look down by pitch about x
    c->m[0][0] = cyw;                 c->m[0][1] = 0;   c->m[0][2] = -sy;
    c->m[1][0] = (sy * sp) >> 14;     c->m[1][1] = cp;  c->m[1][2] = (cyw * sp) >> 14;
    c->m[2][0] = (sy * cp) >> 14;     c->m[2][1] = -sp; c->m[2][2] = (cyw * cp) >> 14;
    c->eye = eye;
    c->cx = cx;
    c->cy = cy;
    c->focal = focal;
    c->near = near;
}

fx3_v fx3_dir_to_cam(const fx3_cam *c, fx3_v d) {
    fx3_v r;
    r.x = (int32_t)(((int64_t)c->m[0][0] * d.x + (int64_t)c->m[0][1] * d.y + (int64_t)c->m[0][2] * d.z) >> 14);
    r.y = (int32_t)(((int64_t)c->m[1][0] * d.x + (int64_t)c->m[1][1] * d.y + (int64_t)c->m[1][2] * d.z) >> 14);
    r.z = (int32_t)(((int64_t)c->m[2][0] * d.x + (int64_t)c->m[2][1] * d.y + (int64_t)c->m[2][2] * d.z) >> 14);
    return r;
}

fx3_v fx3_to_cam(const fx3_cam *c, fx3_v p) {
    const fx3_v d = {p.x - c->eye.x, p.y - c->eye.y, p.z - c->eye.z};
    return fx3_dir_to_cam(c, d);
}

void fx3_project(const fx3_cam *c, fx3_v p, poly_v *s) {
    const int32_t z = p.z > 1 ? p.z : 1;
    const uint32_t r = 0x80000000u / (uint32_t)z;           // 2^31 / z
    const int64_t f16 = (int64_t)c->focal * 16;             // 1/16 pixel
    s->x = c->cx + (int32_t)((p.x * f16 * (int64_t)r) >> 31);
    s->y = c->cy - (int32_t)((p.y * f16 * (int64_t)r) >> 31);
}

int fx3_clip_near(const fx3_cam *c, const fx3_v *in, int n, fx3_v *out) {
    const int32_t zn = c->near;
    int m = 0;
    for (int i = 0; i < n; i++) {
        const fx3_v *a = &in[i], *b = &in[(i + 1) % n];
        const int ina = a->z >= zn, inb = b->z >= zn;
        if (ina) out[m++] = *a;
        if (ina != inb) {
            const int64_t num = (int64_t)zn - a->z, den = (int64_t)b->z - a->z;
            fx3_v p;
            p.x = a->x + (int32_t)(((int64_t)(b->x - a->x) * num) / den);
            p.y = a->y + (int32_t)(((int64_t)(b->y - a->y) * num) / den);
            p.z = zn;
            out[m++] = p;
        }
    }
    return m;
}

int fx3_face(const fx3_cam *c, const fx3_v *v, int n, poly_v *s) {
    int behind = 0;
    for (int i = 0; i < n; i++) behind += v[i].z < c->near;
    if (behind == n) return 0;
    if (behind) {
        fx3_v cut[POLY_MAXV];
        if (n >= POLY_MAXV) return 0;
        n = fx3_clip_near(c, v, n, cut);
        for (int i = 0; i < n; i++) fx3_project(c, cut[i], &s[i]);
        return n;
    }
    for (int i = 0; i < n; i++) fx3_project(c, v[i], &s[i]);
    return n;
}
