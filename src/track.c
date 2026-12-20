// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// track.c -- the courses: a few lines of pieces each (a length, a turn, a
// climb, a width), made into a road point every 4 m when the course is
// picked, with its racing line, the speeds the rivals take, the kerbs and
// the scenery beside it.
#include <string.h>

#include "game.h"

course_t course;

typedef struct {
    int16_t len;                                // metres, a multiple of 4
    int16_t turn;                               // degrees, + right
    int8_t climb;                               // metres up over the piece
    uint8_t half;                               // half the road's width, metres
} piece_t;

// Meadow Ring, the beginner course: 2,232 m, clockwise, a fast sweeper, a
// crest on the back straight, a tight right and a gentle pair of esses.
static const piece_t meadow[] = {
    {300, 0, 0, 7},   {200, 90, 0, 7},  {160, 0, 6, 7},  {100, -30, 0, 7}, {180, 120, 0, 7},
    {380, 0, 4, 7},   {140, 0, -8, 7},  {80, 90, 0, 7},  {172, 0, -2, 7},  {100, -40, 0, 7},
    {100, 40, 0, 7},  {160, 90, 0, 7},  {160, 0, 0, 7},
};

static const course_info_t infos[] = {
    {"MEADOW RING", 5, 50, {22, 22, 0}, 5, 2, 4},
    {"HARBOUR CITY", 5, 50, {24, 24, 0}, 7, 12, 4},
    {"SUMMIT PASS", 5, 50, {22, 22, 0}, 5, 12, 14},
};
#define COURSES 3

int course_count(void) { return COURSES; }
const course_info_t *course_info(int which) { return &infos[which]; }

static uint32_t rnd;
static int rn(int n) {
    rnd = rnd * 1103515245u + 12345u;
    return (int)((rnd >> 8) % (unsigned)n);
}

static void add_obj(int seg, int side, int kind) {
    if (course.nobj >= (int)(sizeof course.obj / sizeof course.obj[0])) return;
    obj_t *o = &course.obj[course.nobj++];
    o->seg = (uint16_t)((seg % course.n + course.n) % course.n);
    o->side = (int8_t)side;
    o->kind = (uint8_t)kind;
}

static int obj_cmp_seg(const obj_t *a, const obj_t *b) { return a->seg - b->seg; }

static void sort_objs(void) {
    for (int i = 1; i < course.nobj; i++) {
        const obj_t t = course.obj[i];
        int j = i - 1;
        while (j >= 0 && obj_cmp_seg(&course.obj[j], &t) > 0) { course.obj[j + 1] = course.obj[j]; j--; }
        course.obj[j + 1] = t;
    }
    int k = 0;
    for (int s = 0; s <= course.n; s++) {
        while (k < course.nobj && course.obj[k].seg < s) k++;
        course.obj_first[s] = (uint16_t)k;
    }
}

// a side's free space: no scenery inside the barrier, none on the start's stands
static void scenery(const piece_t *p, int np) {
    (void)p;
    (void)np;
    rnd = 0x5EED;
    const int n = course.n;
    // the start: a gantry over the line, stands on the left, pit garages on the right
    add_obj(0, 0, OBJ_GANTRY);
    for (int s = -14; s <= 14; s += 7) add_obj(s, -26, OBJ_STAND);
    for (int s = -12; s <= 12; s += 4) add_obj(s, 22, OBJ_HOUSE);
    // boards before the corners, on the outside
    for (int i = 0; i < n; i++) {
        const int c0 = course.seg[i].curve, c1 = course.seg[(i + 1) % n].curve;
        const int a0 = c0 < 0 ? -c0 : c0, a1 = c1 < 0 ? -c1 : c1;
        if (a0 < 330 && a1 >= 330) {
            const int right = c1 > 0;
            for (int k = 1; k <= 3; k++)
                add_obj(i - k * 6, right ? -(course.seg[i].half / 8 + 6) : course.seg[i].half / 8 + 6,
                        right ? OBJ_ARROW_R : OBJ_ARROW_L);
        }
    }
    // trees and the rest, in groups, both sides
    for (int i = 20; i < n - 18; i += 3 + rn(3)) {
        const int sg = course.seg[i].flags & (SEG_KERB_L | SEG_KERB_R);
        const int edge = course.seg[i].half / 8 + RUNOFF / M + 4;
        const int zone = i * 8 / n;                     // the course in eighths: each its own look
        int kind = zone == 2 || zone == 5 ? OBJ_PINE : OBJ_TREE;
        if (zone == 4 && rn(4) == 0) kind = OBJ_TENT;
        if (zone == 6 && rn(3) == 0) kind = OBJ_HOUSE;
        const int side = rn(2) ? 1 : -1;
        if (sg && kind == OBJ_HOUSE) kind = OBJ_TREE;
        add_obj(i, side * (edge + rn(22)), kind);
        if (rn(3) == 0) add_obj(i + 1, -side * (edge + 2 + rn(26)), zone == 3 ? OBJ_PINE : OBJ_TREE);
    }
    add_obj(n * 3 / 8, -60, OBJ_TOWER);
    add_obj(n * 5 / 8 + 10, 55, OBJ_TOWER);
    sort_objs();
}

static const piece_t *pieces_of(int which, int *np) {
    (void)which;                                // the other two courses come in phase 2
    *np = (int)(sizeof meadow / sizeof meadow[0]);
    return meadow;
}

void course_build(int which) {
    int np;
    const piece_t *p = pieces_of(which, &np);
    memset(&course, 0, sizeof course);
    course.info = &infos[which];
    // walk the pieces a metre at a time, a point every 4 m. A curve eases in
    // and out over its first and last eighth, so the wheel turns smoothly.
    int64_t h = 0, xq = 0, zq = 0;              // heading (2^32 a turn), x and z (Q15 m)
    int32_t y0 = 0;
    int n = 0;
    for (int k = 0; k < np; k++) {
        const int L = p[k].len, rampH = L / 4;  // the ramp, half metres
        const int64_t kmax = p[k].turn ? (int64_t)p[k].turn * 4294967296LL / 360 * 8 / (7 * L) : 0;
        for (int i = 0; i < L; i++) {
            if (i % 4 == 0 && n < SEG_MAX) {
                seg_t *s = &course.seg[n++];
                s->x = (int32_t)(xq * M / 32767);
                s->z = (int32_t)(zq * M / 32767);
                const int32_t c = fx3_cos((uint16_t)((int64_t)i * 32768 / L));   // 1 .. -1 over the piece
                s->y = y0 + (int32_t)((int64_t)p[k].climb * M * (32767 - c) / 65534);
                s->half = (uint8_t)(p[k].half * 8);
            }
            int64_t kk = 0;
            if (kmax) {
                int m = 2 * i + 1;
                if (2 * L - 2 * i - 1 < m) m = 2 * L - 2 * i - 1;
                kk = m < rampH ? kmax * m / rampH : kmax;
            }
            h += kk / 2;
            xq += fx3_sin((uint16_t)(h >> 16));
            zq += fx3_cos((uint16_t)(h >> 16));
            h += kk - kk / 2;
        }
        y0 += p[k].climb * M;
    }
    course.n = n;
    course.len = n * SEG_LEN;
    // close the loop: what's left over, spread along it
    const int64_t ex = xq * M / 32767 - course.seg[0].x, ez = zq * M / 32767 - course.seg[0].z, ey = y0;
    for (int i = 0; i < n; i++) {
        course.seg[i].x -= (int32_t)(ex * i / n);
        course.seg[i].z -= (int32_t)(ez * i / n);
        course.seg[i].y -= (int32_t)(ey * i / n);
    }
    // headings from the points, and the turn at each, smoothed over 5
    int16_t raw[SEG_MAX];
    for (int i = 0; i < n; i++) {
        const seg_t *a = &course.seg[i], *b = &course.seg[(i + 1) % n];
        course.seg[i].head = fx3_atan2(b->x - a->x, b->z - a->z);
    }
    for (int i = 0; i < n; i++) raw[i] = (int16_t)(course.seg[(i + 1) % n].head - course.seg[i].head);
    for (int i = 0; i < n; i++) {
        int t = 0;
        for (int k = -2; k <= 2; k++) t += raw[(i + k + n) % n];
        course.seg[i].curve = (int16_t)(t / 5);
    }
    // kerbs (and sand outside them) where it turns
    for (int i = 0; i < n; i++) {
        int t = 0;
        for (int k = -4; k <= 4; k++) t += course.seg[(i + k + n) % n].curve;
        if (t > 9 * 110) course.seg[i].flags |= SEG_KERB_L | SEG_KERB_R;
        if (t < -9 * 110) course.seg[i].flags |= SEG_KERB_L | SEG_KERB_R;
    }
    // the racing line: toward the inside of the turn ahead, out again after
    for (int i = 0; i < n; i++) {
        int t = 0;
        for (int k = -8; k <= 8; k++) t += course.seg[(i + k + n) % n].curve * (9 - (k < 0 ? -k : k));
        const int lim = course.seg[i].half - 14;            // 1/8 m: 1.75 m inside the edge
        int line = t / 1150;
        if (line > lim) line = lim;
        if (line < -lim) line = -lim;
        course.seg[i].line = (int8_t)line;
    }
    // the speed a rival takes each point: what the grip allows in the
    // turn (RIVAL_A m/s/s across), then braking back from each turn at
    // RIVAL_BRAKE m/s/s
    int32_t v[SEG_MAX];
    for (int i = 0; i < n; i++) {
        int c = course.seg[i].curve < 0 ? -course.seg[i].curve : course.seg[i].curve;
        int32_t vm = 82 * 16;                               // 1/16 m/s
        if (c > 0) {
            // r = 4 m / (c * 2 pi / 65536); v = sqrt(a r)
            const int64_t r256 = (int64_t)4 * 65536 * 256 / ((int64_t)c * 6283 / 1000);
            const int32_t vv = (int32_t)fx3_isqrt((uint64_t)(RIVAL_A * r256));
            if (vv < vm) vm = vv;
        }
        v[i] = vm;
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = n - 1; i >= 0; i--) {
            const int32_t next = v[(i + 1) % n];
            const int32_t lim = (int32_t)fx3_isqrt((uint64_t)((int64_t)next * next + 2 * RIVAL_BRAKE * 4 * 256));
            if (v[i] > lim) v[i] = lim;
        }
    for (int i = 0; i < n; i++) course.seg[i].vmax = (uint8_t)(v[i] / 16 < 255 ? v[i] / 16 : 255);
    // the line, and a checkpoint half way
    course.seg[0].flags |= SEG_START;
    course.ncheck = 2;
    course.check[0] = (uint16_t)(n / 2);
    course.check[1] = 0;
    course.seg[n / 2].flags |= SEG_CHECK;
    scenery(p, np);
}

int seg_at(int32_t s) {
    s = s_wrap(s);
    return s / SEG_LEN;
}

void track_pos(int32_t s, int32_t d, fx3_v *p, uint16_t *head) {
    s = s_wrap(s);
    const int i = s / SEG_LEN, j = (i + 1) % course.n;
    const int32_t f = s - i * SEG_LEN;          // 0 .. SEG_LEN
    const seg_t *a = &course.seg[i], *b = &course.seg[j];
    const int16_t dh = (int16_t)(b->head - a->head);
    const uint16_t h = (uint16_t)(a->head + dh * f / SEG_LEN);
    const int32_t sn = fx3_sin(h), cs = fx3_cos(h);
    p->x = a->x + (int32_t)((int64_t)(b->x - a->x) * f / SEG_LEN) + (int32_t)((int64_t)d * cs >> 15);
    p->z = a->z + (int32_t)((int64_t)(b->z - a->z) * f / SEG_LEN) - (int32_t)((int64_t)d * sn >> 15);
    p->y = a->y + (int32_t)((int64_t)(b->y - a->y) * f / SEG_LEN);
    if (head) *head = h;
}
