// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// track.c -- the courses: a few lines of pieces each (a length, a turn, a
// climb, a width), made into a road point every 4 m when the course is
// picked, with its racing line, the speeds the rivals take, the kerbs and
// the scenery beside it.
#include <string.h>

#include "game.h"

static course_t courses[3];
static bool built[3];
course_t *course_p = &courses[0];

typedef struct {
    int16_t len;                                // metres
    int16_t turn;                               // degrees, + right
    int8_t climb;                               // metres up over the piece
    uint8_t half;                               // half the road's width, metres
    uint8_t look;                               // L_*: what stands beside it
} piece_t;

enum {
    L_FIELDS,                                   // Meadow Ring's own mix
    L_SEA, L_CITY, L_PARK, L_DOCKS,             // Harbour City: water to the right on the sea and the docks
    L_VALLEY, L_FOREST, L_ROCKS, L_RIDGE,       // Summit Pass
};

// Meadow Ring, the beginner course: 2,232 m, clockwise, a fast sweeper, a
// crest on the back straight, a tight right and a gentle pair of esses.
static const piece_t meadow[] = {
    {300, 0, 0, 7, 0},   {200, 90, 0, 7, 0},  {160, 0, 6, 7, 0},  {100, -30, 0, 7, 0}, {180, 120, 0, 7, 0},
    {380, 0, 4, 7, 0},   {140, 0, -8, 7, 0},  {80, 90, 0, 7, 0},  {172, 0, -2, 7, 0},  {100, -40, 0, 7, 0},
    {100, 40, 0, 7, 0},  {160, 90, 0, 7, 0},  {160, 0, 0, 7, 0},
};

// Harbour City, the intermediate course: 2,940 m, anticlockwise. Up the
// seafront, two square corners between the blocks, a long climb past the
// park to a tight left at the top, down a long boulevard to the docks and
// along the water, a kink, and back to the sea. 24 m from bottom to top.
static const piece_t harbour[] = {
    {240, 0, 0, 7, L_SEA},     {96, -90, 0, 6, L_CITY},   {140, 0, 4, 6, L_CITY},    {64, 90, 0, 6, L_CITY},
    {100, 0, 6, 6, L_CITY},    {64, -90, 0, 6, L_CITY},   {364, 0, 12, 6, L_PARK},   {120, -140, 0, 6, L_PARK},
    {180, 0, -12, 6, L_CITY},  {80, 70, 0, 6, L_CITY},    {496, 0, -12, 6, L_CITY},  {100, -110, 0, 6, L_DOCKS},
    {260, 0, 0, 6, L_DOCKS},   {72, -45, 0, 6, L_DOCKS},  {72, 45, 0, 6, L_DOCKS},   {180, 0, 2, 7, L_DOCKS},
    {110, -90, 0, 7, L_SEA},   {200, 0, 0, 7, L_SEA},
};

// Summit Pass, the expert course: 2,464 m, clockwise. Out of the valley
// and up the mountain on two hairpins, over the ridge in a set of esses,
// a long fall to a tight right, a chicane in the valley and a long
// right onto the straight. 30 m of climb, and the hairpins want 90 km/h.
static const piece_t summit[] = {
    {120, 0, 0, 7, L_VALLEY},  {100, 90, 0, 6, L_VALLEY}, {240, 0, 6, 6, L_FOREST},  {76, -180, 0, 6, L_ROCKS},
    {180, 0, 12, 6, L_FOREST}, {76, 180, 0, 6, L_ROCKS},  {260, 0, 12, 6, L_FOREST}, {90, 90, 0, 6, L_RIDGE},
    {72, -45, 0, 6, L_RIDGE},  {72, 90, 0, 6, L_RIDGE},   {72, -45, 0, 6, L_RIDGE},  {240, 0, -12, 6, L_FOREST},
    {70, 90, 0, 6, L_ROCKS},   {100, 0, -12, 6, L_VALLEY}, {56, -75, 0, 6, L_VALLEY}, {56, 75, 0, 6, L_VALLEY},
    {52, 0, 0, 6, L_VALLEY},   {100, -40, -6, 6, L_VALLEY}, {100, 130, 0, 6, L_VALLEY}, {328, 0, 0, 7, L_VALLEY},
};

// the laps, the seconds at the start, at each checkpoint and at the line
// (test/handling.c races them: a decent driver finishes with time to
// spare, a poor one runs out), and the rivals' cornering (m/s/s)
static const course_info_t infos[] = {
    {"MEADOW RING", 5, 50, {22, 22, 0}, 5, 2, 4, 0, false, RIVAL_A},
    {"HARBOUR CITY", 4, 55, {30, 30, 0}, 7, 12, 14, 0, true, 32},
    {"SUMMIT PASS", 3, 60, {26, 26, 0}, 5, 12, 14, 15, false, 36},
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

static uint8_t look[SEG_MAX];                   // each point's L_*

// ---- what's near what: the points in cells of 32 m ---------------------------------------
#define CELL (32 * M)
#define CELLS 48                                // 1.5 km a side (a course is smaller)
static int16_t cell_first[CELLS * CELLS], cell_next[SEG_MAX];
static int32_t cx0, cz0;

static int cell_of(int32_t x, int32_t z) {
    int cx = (x - cx0) / CELL, cz = (z - cz0) / CELL;
    if (cx < 0) cx = 0;
    if (cz < 0) cz = 0;
    if (cx >= CELLS) cx = CELLS - 1;
    if (cz >= CELLS) cz = CELLS - 1;
    return cz * CELLS + cx;
}

static void cells_make(void) {
    cx0 = cz0 = 0x7FFFFFFF;
    for (int i = 0; i < course.n; i++) {
        if (course.seg[i].x < cx0) cx0 = course.seg[i].x;
        if (course.seg[i].z < cz0) cz0 = course.seg[i].z;
    }
    cx0 -= 2 * CELL;
    cz0 -= 2 * CELL;
    for (int c = 0; c < CELLS * CELLS; c++) cell_first[c] = -1;
    for (int i = course.n - 1; i >= 0; i--) {
        const int c = cell_of(course.seg[i].x, course.seg[i].z);
        cell_next[i] = cell_first[c];
        cell_first[c] = (int16_t)i;
    }
}

// points apart along the road, the short way round
static int seg_apart(int i, int j) {
    int d = i > j ? i - j : j - i;
    return d < course.n - d ? d : course.n - d;
}

// The other parts of the road beside each point: the ground drawn beside
// it stops at their barriers (it would hide them), and a point with an
// earlier stretch of road in sight draws that stretch too.
static void clearances(void) {
    const int n = course.n;
    for (int i = 0; i < n; i++) {
        seg_t *g = &course.seg[i];
        const int32_t rx = fx3_cos(g->head), rz = -fx3_sin(g->head);     // to the right, Q15
        const int32_t fx = fx3_sin(g->head), fz = fx3_cos(g->head);
        int32_t cl = 70 * M, cr = 70 * M;
        const int c0 = cell_of(g->x, g->z), gx = c0 % CELLS, gz = c0 / CELLS;
        for (int dz = -3; dz <= 3; dz++)
            for (int dx = -3; dx <= 3; dx++) {
                const int cx = gx + dx, cz = gz + dz;
                if (cx < 0 || cz < 0 || cx >= CELLS || cz >= CELLS) continue;
                for (int j = cell_first[cz * CELLS + cx]; j >= 0; j = cell_next[j]) {
                    const int apart = seg_apart(i, j);
                    if (apart <= 8) continue;
                    const seg_t *o = &course.seg[j];
                    const int32_t ex = o->x - g->x, ez = o->z - g->z;
                    const int32_t f = (int32_t)(((int64_t)ex * fx + (int64_t)ez * fz) >> 15);
                    const int32_t l = (int32_t)(((int64_t)ex * rx + (int64_t)ez * rz) >> 15);
                    // an earlier stretch in sight, across a hairpin: up to 440 m back
                    // along the road, within 100 m, and less than half as far
                    // as it is along the road (a 90 degree corner is never)
                    const int back = ((i - j) % n + n) % n;
                    const int64_t d2 = (int64_t)ex * ex + (int64_t)ez * ez, road = (int64_t)back * SEG_LEN;
                    if (back > 15 && back < 110 && d2 < (int64_t)(100 * M) * (100 * M) && 4 * d2 < road * road)
                        g->flags |= SEG_BACK;
                    if (f > 16 * M || f < -16 * M) continue;
                    const int32_t room = (l < 0 ? -l : l) - HALF(o) - RUNOFF - M;
                    if (l > 0 && room < cr) cr = room;
                    if (l < 0 && room < cl) cl = room;
                }
            }
        const int32_t least = HALF(g) + RUNOFF + M;
        g->clear_l = (uint8_t)((cl < least ? least : cl) / M);
        g->clear_r = (uint8_t)((cr < least ? least : cr) / M);
    }
}

// how far from its middle a thing reaches, metres: what must keep off
// another part of the road
static const uint8_t room_of[OBJ_KINDS] = {
    4, 4, 5, 16, 0, 2, 2, 3,                    // tree, pine, house, stand, gantry, the arrows, tower
    4,                                          // tent
    9, 10, 16, 6, 4,                            // block, flats, shed, crane, beacon
    5, 14, 6, 4,                                // rock, cliff, hut, fir
};

// no scenery on or by another part of the road
static void keep_off_road(void) {
    int k = 0;
    for (int o = 0; o < course.nobj; o++) {
        const obj_t *b = &course.obj[o];
        bool ok = true;
        if (b->kind != OBJ_GANTRY) {
            fx3_v at;
            track_pos(b->seg * SEG_LEN, b->side * M, &at, 0);
            const int c0 = cell_of(at.x, at.z), gx = c0 % CELLS, gz = c0 / CELLS;
            for (int dz = -2; dz <= 2 && ok; dz++)
                for (int dx = -2; dx <= 2 && ok; dx++) {
                    const int cx = gx + dx, cz = gz + dz;
                    if (cx < 0 || cz < 0 || cx >= CELLS || cz >= CELLS) continue;
                    for (int j = cell_first[cz * CELLS + cx]; j >= 0 && ok; j = cell_next[j]) {
                        if (seg_apart(b->seg, j) <= 10) continue;
                        const seg_t *g = &course.seg[j];
                        const int32_t ex = (g->x - at.x) / M, ez = (g->z - at.z) / M;
                        const int32_t need = HALF(g) / M + RUNOFF / M + room_of[b->kind];
                        if (ex * ex + ez * ez < need * need) ok = false;
                    }
                }
        }
        if (ok) course.obj[k++] = *b;
    }
    course.nobj = k;
}

// ---- the scenery -------------------------------------------------------------------------
static void start_and_boards(bool pits) {
    const int n = course.n;
    // the start: a gantry over the line, stands on the left, pit garages on the right
    add_obj(0, 0, OBJ_GANTRY);
    for (int s = -14; s <= 14; s += 7) add_obj(s, -26, OBJ_STAND);
    if (pits)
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
}

static void scenery_meadow(void) {
    const int n = course.n;
    start_and_boards(true);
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
}

// Harbour City: blocks of flats and towers in the town, trees and houses in
// the park, sheds and cranes on the docks, the water to the right of the
// seafront and the docks, and a beacon at the harbour's mouth
static void scenery_harbour(void) {
    const int n = course.n;
    start_and_boards(false);
    // (buildings are what the pictures' bytes can least afford: few, and back from the road)
    int k = 0;
    for (int i = 18; i < n - 16; i += 6 + rn(3), k++) {
        const int edge = course.seg[i].half / 8 + RUNOFF / M + 4;
        const int side = k & 1 ? 1 : -1;
        switch (look[i]) {
        case L_SEA:
            if (k % 3 == 0) add_obj(i, -(edge + 22 + rn(16)), OBJ_FLATS);
            break;
        case L_CITY:
            if (k % 3 != 2) add_obj(i, side * (edge + 16 + rn(20)), rn(3) ? OBJ_FLATS : OBJ_BLOCK);
            if (rn(4) == 0) add_obj(i + 2, -side * edge, OBJ_TREE);
            break;
        case L_PARK:
            add_obj(i, -(edge + rn(20)), OBJ_TREE);
            add_obj(i + 2, edge + rn(24), rn(4) ? OBJ_TREE : OBJ_HOUSE);
            break;
        case L_DOCKS:
            if (k & 1) add_obj(i, -(edge + 8 + rn(10)), OBJ_SHED);
            if (i % 14 < 6) add_obj(i, edge + 2, OBJ_CRANE);
            break;
        }
    }
    // the beacon, out on the water past the seafront
    add_obj(n - 70, 70, OBJ_BEACON);
}

// Summit Pass: chalets and pines in the valley, firs on the mountain,
// rocks and cliffs by the hairpins, rocks and snowy firs on the ridge
static void scenery_summit(void) {
    const int n = course.n;
    start_and_boards(true);
    int rocks = 0;
    for (int i = 20; i < n - 18; i += 4 + rn(3)) {
        const int edge = course.seg[i].half / 8 + RUNOFF / M + 4;
        const int side = rn(2) ? 1 : -1;
        switch (look[i]) {
        case L_VALLEY:
            add_obj(i, side * (edge + rn(24)), rn(5) ? OBJ_PINE : OBJ_HUT);
            if (rn(3) == 0) add_obj(i + 1, -side * (edge + 2 + rn(26)), OBJ_TREE);
            break;
        case L_FOREST:
            add_obj(i, side * (edge + rn(18)), rn(3) ? OBJ_PINE : OBJ_FIR);
            if (rn(2)) add_obj(i + 1, -side * (edge + 2 + rn(22)), OBJ_PINE);
            break;
        case L_ROCKS: {
            const int out = course.seg[i].curve > 0 ? -1 : 1;     // the outside of the turn
            // (on the outside only, and sparse: the hairpins turn the whole
            // picture, and rocks on top of that cost more than it can send)
            const int r = rocks++;
            if (r & 1) add_obj(i, out * (edge + 4 + rn(6)), r % 4 == 1 ? OBJ_CLIFF : OBJ_ROCK);
            break;
        }
        case L_RIDGE:
            add_obj(i, side * (edge + rn(16)), rn(3) ? OBJ_FIR : OBJ_ROCK);
            if (rn(3) == 0) add_obj(i + 1, -side * (edge + 4 + rn(16)), OBJ_FIR);
            break;
        }
    }
}

static void scenery(int which) {
    rnd = 0x5EED;
    cells_make();
    clearances();
    if (which == 1) scenery_harbour();
    else if (which == 2) scenery_summit();
    else scenery_meadow();
    keep_off_road();
    sort_objs();
}

static const piece_t *pieces_of(int which, int *np) {
    if (which == 1) {
        *np = (int)(sizeof harbour / sizeof harbour[0]);
        return harbour;
    }
    if (which == 2) {
        *np = (int)(sizeof summit / sizeof summit[0]);
        return summit;
    }
    *np = (int)(sizeof meadow / sizeof meadow[0]);
    return meadow;
}

void course_build(int which) {
    course_p = &courses[which];
    if (built[which]) return;
    built[which] = true;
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
                look[n - 1] = p[k].look;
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
    // turn (the course's rival_a m/s/s across), then braking back from each turn at
    // RIVAL_BRAKE m/s/s
    int32_t v[SEG_MAX];
    for (int i = 0; i < n; i++) {
        int c = course.seg[i].curve < 0 ? -course.seg[i].curve : course.seg[i].curve;
        int32_t vm = 82 * 16;                               // 1/16 m/s
        if (c > 0) {
            // r = 4 m / (c * 2 pi / 65536); v = sqrt(a r)
            const int64_t r256 = (int64_t)4 * 65536 * 256 / ((int64_t)c * 6283 / 1000);
            const int32_t vv = (int32_t)fx3_isqrt((uint64_t)(course.info->rival_a * r256));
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
    // the water: to the right of the sea and the docks, not by the pits
    for (int i = 0; i < n; i++)
        if ((look[i] == L_SEA || look[i] == L_DOCKS) && seg_apart(i, 0) > 24) course.seg[i].flags |= SEG_WATER_R;
    scenery(which);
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
