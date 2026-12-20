// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// draw.c -- the picture: sky, far hills, then the road from the farthest
// point in sight to the nearest, each 4 m strip with what stands beside it
// and the cars on it (the painter's order), all flat-shaded polygons into
// lib/poly's canvas. The camera keeps its horizon level and turns smoothly.
#include <string.h>

#include "game.h"

// ---- the views ---------------------------------------------------------------------------
typedef struct {
    int32_t back, up;                           // behind the car and above the road, 1/256 m
    int16_t pitch;                              // looking down, fx3 angle units
    int16_t horizon;                            // the horizon's row: on the 8-pixel grid, in the top third
    int32_t focal;
    int follow;                                 // how quickly the camera turns after the car (1/n a step)
} view_t;

// The horizon of a level world is on the same row whatever the car does
// (the camera never rolls), so each view puts it on a cell row, with the
// far hills above it in the top third of the screen: the middle third has
// the far road and the scenery, and needs its tiles for them.
static const view_t views[VIEWS] = {
    {-M / 8, 115 * M / 100, FX3_DEG(1), 64, 180, 3},       // the cockpit
    {65 * M / 10, 28 * M / 10, FX3_DEG(6), 64, 150, 7},     // low, behind
    {12 * M, 65 * M / 10, FX3_DEG(14), 56, 150, 8},         // high, behind
    {26 * M, 18 * M, FX3_DEG(26), 48, 160, 9},              // far above
};

void camera_follow(camera_t *cam, const car_t *c, bool jump) {
    const uint32_t want = c->spin ? c->vdir : c->head;
    if (jump || !cam->set) {
        cam->yaw = want;
        cam->y = c->y;
        cam->set = true;
        return;
    }
    int32_t step = (int32_t)(want - cam->yaw) / views[cam->view].follow;
    const int32_t most = (int32_t)(4294967296LL * 3 / 360);    // 3 degrees a step at most
    if (step > most) step = most;
    if (step < -most) step = -most;
    cam->yaw += (uint32_t)step;
    cam->y += (c->y - cam->y) / 6;
}

// ---- shading -----------------------------------------------------------------------------
// each colour lit from above, on the sunny side, and in the shade
static const uint8_t shade[16][3] = {
    {1, 1, 1},    {1, 1, 1},    {3, 2, 12},   {3, 3, 2},  {5, 4, 4},    {7, 5, 4},  {8, 6, 6},    {7, 7, 5},
    {9, 8, 6},    {9, 9, 8},    {11, 10, 10}, {11, 11, 10}, {2, 12, 12}, {13, 13, 6}, {15, 14, 14}, {15, 15, 14},
};
#define C_BODY 0xF0
#define C_TRIM 0xF1

// ---- models: frustums (a box whose top can be smaller or moved) --------------------------
// 5 cm units, model space: x right, y up, z ahead
typedef struct {
    int16_t x0, x1, z0, z1, y0;                 // the bottom
    int16_t tx0, tx1, tz0, tz1, y1;             // the top
    uint8_t colour;
} part_t;

#define BOX(x0, x1, y0, y1, z0, z1, c) {x0, x1, z0, z1, y0, x0, x1, z0, z1, y1, c}
#define PYR(x0, x1, z0, z1, y0, y1, c) {x0, x1, z0, z1, y0, ((x0) + (x1)) / 2, ((x0) + (x1)) / 2, ((z0) + (z1)) / 2, ((z0) + (z1)) / 2, y1, c}

// an open-wheel car, about 4.6 m long and 2 m wide
static const part_t car_parts[] = {
    BOX(-18, 18, 1, 4, 36, 46, C_TRIM),                                 // front wing
    {-6, 6, 24, 44, 3, -4, 4, 24, 40, 9, C_BODY},                       // nose
    {-8, 8, -12, 24, 2, -7, 7, -12, 20, 14, C_BODY},                    // the tub
    {-16, 16, -20, 10, 2, -15, 15, -18, 6, 10, C_BODY},                 // sidepods
    {-6, 6, -36, -12, 2, -4, 4, -32, -12, 18, C_BODY},                  // engine cover
    BOX(-3, 3, 14, 20, -6, 0, C_TRIM),                                  // helmet
    BOX(-13, 13, 16, 21, -46, -38, C_TRIM),                             // rear wing
    BOX(12, 20, 0, 12, 22, 34, 1), BOX(-20, -12, 0, 12, 22, 34, 1),     // front wheels
    BOX(12, 21, 0, 14, -34, -20, 1), BOX(-21, -12, 0, 14, -34, -20, 1), // rear wheels
};
static const part_t car_far[] = {
    BOX(-16, 16, 2, 10, -40, 40, C_BODY),
    BOX(-20, 20, 0, 12, -34, -20, 1), BOX(-20, 20, 0, 12, 22, 34, 1),
};
// what the driver sees of their own car
static const part_t car_cockpit[] = {
    BOX(-18, 18, 1, 4, 36, 46, C_TRIM),
    {-6, 6, 24, 44, 3, -4, 4, 24, 40, 9, C_BODY},
    {-8, 8, 2, 24, 2, -7, 7, 2, 20, 14, C_BODY},
    BOX(12, 20, 0, 12, 22, 34, 1), BOX(-20, -12, 0, 12, 22, 34, 1),
};

static const part_t m_tree[] = {
    BOX(-3, 3, 0, 40, -3, 3, 6),
    {-14, 14, -14, 14, 30, -36, 36, -36, 36, 70, 2},
    PYR(-36, 36, -36, 36, 70, 140, 2),
};
static const part_t m_pine[] = {
    BOX(-3, 3, 0, 24, -3, 3, 6),
    PYR(-40, 40, -40, 40, 20, 190, 12),
};
static const part_t m_house[] = {
    BOX(-80, 80, 0, 90, -70, 70, 15),
    {-88, 88, -78, 78, 90, -88, 88, -4, 4, 140, 6},
};
static const part_t m_stand[] = {
    {-80, 80, -300, 300, 0, 40, 80, -300, 300, 120, 4},
    BOX(30, 90, 120, 132, -300, 300, 14),
};
static const part_t m_gantry[] = {
    BOX(-200, -190, 0, 140, -5, 5, 14), BOX(190, 200, 0, 140, -5, 5, 14),
    BOX(-200, 200, 120, 150, -5, 5, 8),
};
static const part_t m_arrow[] = {
    BOX(-2, 2, 0, 16, -1, 1, 14), BOX(-30, 30, 14, 42, -2, 2, 11),
};
static const part_t m_tower[] = {
    BOX(-10, 10, 0, 200, -10, 10, 14),
    BOX(-50, 50, 200, 300, -50, 50, 15),
    PYR(-50, 50, -50, 50, 300, 350, 8),
};
static const part_t m_tent[] = {
    PYR(-70, 70, -70, 70, 0, 90, 13),
};
// Harbour City (+x is toward the road)
static const part_t m_block[] = {                // a tower, 22 m
    BOX(-120, 120, 0, 440, -100, 100, 15),
    BOX(-80, 80, 440, 500, -60, 60, 14),
};
static const part_t m_flats[] = {                // a low block of flats
    BOX(-150, 150, 0, 200, -180, 180, 9),
};
static const part_t m_shed[] = {
    BOX(-120, 120, 0, 120, -220, 220, 14),
    {-130, 130, -230, 230, 120, 0, 0, -230, 230, 190, 6},
};
static const part_t m_crane[] = {
    BOX(-100, -80, 0, 420, -15, 15, 10), BOX(80, 100, 0, 420, -15, 15, 10),
    BOX(-100, 100, 400, 440, -20, 20, 10),
    BOX(-560, -100, 380, 410, -10, 10, 8),
};
static const part_t m_beacon[] = {
    BOX(-110, 110, 0, 40, -110, 110, 14),
    {-70, 70, -70, 70, 40, -40, 40, -40, 40, 560, 15},
    BOX(-50, 50, 560, 620, -50, 50, 8),
    PYR(-60, 60, -60, 60, 620, 680, 1),
};
// Summit Pass
static const part_t m_rock[] = {
    {-90, 90, -70, 70, 0, -50, 40, -40, 50, 80, 14},
    {-50, 40, -40, 50, 80, -20, 10, -10, 20, 120, 14},
};
static const part_t m_cliff[] = {
    {-80, 80, -240, 240, 0, -30, 40, -200, 180, 240, 14},
    {-30, 40, -200, 180, 240, 0, 20, -140, 120, 290, 14},
};
static const part_t m_hut[] = {
    BOX(-100, 100, 0, 100, -80, 80, 10),
    {-120, 120, -100, 100, 100, 0, 0, -100, 100, 180, 15},
};
static const part_t m_fir[] = {
    BOX(-3, 3, 0, 24, -3, 3, 6),
    PYR(-40, 40, -40, 40, 20, 190, 12),
    PYR(-18, 18, -18, 18, 120, 200, 15),
};

typedef struct {
    const part_t *parts;
    int n;
    int16_t reach;                              // metres it's drawn to
} model_t;
#define MODEL(a, r) {a, (int)(sizeof a / sizeof a[0]), r}
static const model_t models[OBJ_KINDS] = {
    MODEL(m_tree, 150), MODEL(m_pine, 170), MODEL(m_house, 220), MODEL(m_stand, 300), MODEL(m_gantry, 400),
    MODEL(m_arrow, 120), MODEL(m_arrow, 120), MODEL(m_tower, 400), MODEL(m_tent, 160),
    MODEL(m_block, 260), MODEL(m_flats, 220), MODEL(m_shed, 240), MODEL(m_crane, 240), MODEL(m_beacon, 420),
    MODEL(m_rock, 150), MODEL(m_cliff, 280), MODEL(m_hut, 200), MODEL(m_fir, 170),
};

// the faces of a frustum, each going round clockwise seen from outside
static const uint8_t faces[5][4] = {
    {0, 4, 5, 1},                               // back (-z)
    {2, 6, 7, 3},                               // front (+z)
    {3, 7, 4, 0},                               // left (-x)
    {1, 5, 6, 2},                               // right (+x)
    {4, 7, 6, 5},                               // top
};
// each face's outward direction in model space, x and z, for the shading
static const int8_t face_nx[5] = {0, 0, -1, 1, 0}, face_nz[5] = {-1, 1, 0, 0, 0};
static const int32_t sun_x = -18000, sun_z = -26000;    // toward the sun: the south-west, Q15

typedef struct {
    fx3_v t;                                    // the model's origin in the camera's space
    int32_t r[3][3];                            // model -> camera, Q14
    int32_t sn, cs;                             // the model's heading, for the shading
    uint8_t body, trim;
} placed_t;

static void place(placed_t *pl, const fx3_cam *fc, fx3_v at, uint16_t yaw) {
    pl->t = fx3_to_cam(fc, at);
    const int32_t s = fx3_sin(yaw) >> 1, c = fx3_cos(yaw) >> 1;    // Q14
    // model -> world: x' = x c + z s, z' = -x s + z c
    for (int i = 0; i < 3; i++) {
        pl->r[i][0] = (fc->m[i][0] * c - fc->m[i][2] * s) >> 14;
        pl->r[i][1] = fc->m[i][1];
        pl->r[i][2] = (fc->m[i][0] * s + fc->m[i][2] * c) >> 14;
    }
    pl->sn = s;
    pl->cs = c;
}

static inline fx3_v xform(const placed_t *pl, int32_t x, int32_t y, int32_t z) {
    // 5 cm units to 1/256 m: * 64 / 5
    x = x * 64 / 5;
    y = y * 64 / 5;
    z = z * 64 / 5;
    fx3_v r;
    r.x = pl->t.x + (int32_t)(((int64_t)pl->r[0][0] * x + (int64_t)pl->r[0][1] * y + (int64_t)pl->r[0][2] * z) >> 14);
    r.y = pl->t.y + (int32_t)(((int64_t)pl->r[1][0] * x + (int64_t)pl->r[1][1] * y + (int64_t)pl->r[1][2] * z) >> 14);
    r.z = pl->t.z + (int32_t)(((int64_t)pl->r[2][0] * x + (int64_t)pl->r[2][1] * y + (int64_t)pl->r[2][2] * z) >> 14);
    return r;
}

static void draw_part(poly_canvas *pc, const fx3_cam *fc, const placed_t *pl, const part_t *p) {
    fx3_v v[8];
    v[0] = xform(pl, p->x0, p->y0, p->z0);
    v[1] = xform(pl, p->x1, p->y0, p->z0);
    v[2] = xform(pl, p->x1, p->y0, p->z1);
    v[3] = xform(pl, p->x0, p->y0, p->z1);
    v[4] = xform(pl, p->tx0, p->y1, p->tz0);
    v[5] = xform(pl, p->tx1, p->y1, p->tz0);
    v[6] = xform(pl, p->tx1, p->y1, p->tz1);
    v[7] = xform(pl, p->tx0, p->y1, p->tz1);
    int behind = 0;
    for (int i = 0; i < 8; i++) behind += v[i].z < fc->near;
    if (behind == 8) return;
    const uint8_t base = p->colour == C_BODY ? pl->body : p->colour == C_TRIM ? pl->trim : p->colour;
    poly_v sv[8];
    if (!behind)
        for (int i = 0; i < 8; i++) fx3_project(fc, v[i], &sv[i]);
    for (int f = 0; f < 5; f++) {
        poly_v out[8];
        int n;
        if (!behind) {
            for (int k = 0; k < 4; k++) out[k] = sv[faces[f][k]];
            n = 4;
        } else {
            fx3_v q[4];
            for (int k = 0; k < 4; k++) q[k] = v[faces[f][k]];
            n = fx3_face(fc, q, 4, out);
            if (n < 3) continue;
        }
        if (poly_area2(out, n) <= 0) continue;          // facing away (or edge on)
        uint8_t col;
        if (f == 4) col = shade[base][0];
        else {
            // the face's direction in the world, against the sun's
            const int32_t nx = face_nx[f] * pl->cs + face_nz[f] * pl->sn;
            const int32_t nz = -face_nx[f] * pl->sn + face_nz[f] * pl->cs;
            col = shade[base][(int64_t)nx * sun_x + (int64_t)nz * sun_z > 0 ? 1 : 2];
        }
        poly_fill(pc, out, n, col);
    }
}

// a model's parts in order (stacked things: bottom first) or far to near (cars)
static void draw_model(poly_canvas *pc, const fx3_cam *fc, const placed_t *pl, const part_t *parts, int n, bool sort) {
    if (!sort) {
        for (int i = 0; i < n; i++) draw_part(pc, fc, pl, &parts[i]);
        return;
    }
    int order[16];
    int32_t depth[16];
    for (int i = 0; i < n; i++) {
        const part_t *p = &parts[i];
        depth[i] = xform(pl, (p->x0 + p->x1) / 2, (p->y0 + p->y1) / 2, (p->z0 + p->z1) / 2).z;
        int j = i - 1;
        while (j >= 0 && depth[order[j]] < depth[i]) { order[j + 1] = order[j]; j--; }
        order[j + 1] = i;
    }
    for (int i = 0; i < n; i++) draw_part(pc, fc, pl, &parts[order[i]]);
}

void draw_car_model(poly_canvas *pc, const fx3_cam *fc, fx3_v at, uint16_t yaw, uint8_t colour, uint8_t trim,
                    int detail) {
    placed_t pl;
    place(&pl, fc, at, yaw);
    pl.body = colour;
    pl.trim = trim;
    if (pl.t.z < -8 * M) return;
    if (detail < 0) draw_model(pc, fc, &pl, car_cockpit, (int)(sizeof car_cockpit / sizeof car_cockpit[0]), true);
    else if (detail == 0) draw_model(pc, fc, &pl, car_far, (int)(sizeof car_far / sizeof car_far[0]), true);
    else draw_model(pc, fc, &pl, car_parts, (int)(sizeof car_parts / sizeof car_parts[0]), true);
}

// ---- the far hills -----------------------------------------------------------------------
typedef struct { uint16_t az, w; int16_t h; uint8_t near; } peak_t;
#define PEAKS 22
static peak_t peaks[PEAKS];
static bool peaks_made;

static void make_peaks(void) {
    uint32_t r = 0xC0FFEE;
    for (int i = 0; i < PEAKS; i++) {
        r = r * 1103515245u + 12345u;
        const bool nearer = i & 1;
        peaks[i].az = (uint16_t)(i * 65536 / PEAKS + (int)(r >> 20 & 1023) - 512);
        peaks[i].w = (uint16_t)(FX3_DEG(nearer ? 9 : 13) + (r >> 8 & 1023));
        peaks[i].h = (int16_t)(nearer ? 90 + (r >> 12 & 63) : 170 + (r >> 4 & 127));   // tan of its height, Q12
        peaks[i].near = nearer;
    }
    peaks_made = true;
}

static void draw_peaks(poly_canvas *pc, const fx3_cam *fc, uint8_t far_c, uint8_t near_c, uint8_t caps, bool skyline) {
    if (!peaks_made) make_peaks();
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < PEAKS; i++) {
            const peak_t *k = &peaks[i];
            if (k->near != pass) continue;
            if (skyline && !pass) {
                // a far town: two towers in place of each far peak
                for (int t = 0; t < 2; t++) {
                    const uint16_t a0 = (uint16_t)(k->az - k->w / 2 + t * k->w * 3 / 5), a1 = (uint16_t)(a0 + k->w * 2 / 5);
                    const int16_t top = (int16_t)(t ? k->h / 2 : k->h * 2 / 3);
                    fx3_v d[4] = {
                        {fx3_sin(a0) >> 3, -40, fx3_cos(a0) >> 3},
                        {fx3_sin(a0) >> 3, top, fx3_cos(a0) >> 3},
                        {fx3_sin(a1) >> 3, top, fx3_cos(a1) >> 3},
                        {fx3_sin(a1) >> 3, -40, fx3_cos(a1) >> 3},
                    };
                    for (int j = 0; j < 4; j++) d[j] = fx3_dir_to_cam(fc, d[j]);
                    poly_v s[8];
                    const int n = fx3_face(fc, d, 4, s);
                    if (n >= 3) poly_fill(pc, s, n, far_c);
                }
                continue;
            }
            const uint16_t a0 = (uint16_t)(k->az - k->w), a1 = (uint16_t)(k->az + k->w);
            fx3_v d[3] = {
                {fx3_sin(a0) >> 3, -40, fx3_cos(a0) >> 3},
                {fx3_sin(k->az) >> 3, k->h, fx3_cos(k->az) >> 3},
                {fx3_sin(a1) >> 3, -40, fx3_cos(a1) >> 3},
            };
            for (int j = 0; j < 3; j++) d[j] = fx3_dir_to_cam(fc, d[j]);
            poly_v s[6];
            const int n = fx3_face(fc, d, 3, s);
            if (n >= 3) poly_fill(pc, s, n, pass ? near_c : far_c);
            if (caps && !pass) {
                // snow on the top 40% of a far peak
                const uint16_t c0 = (uint16_t)(k->az - k->w * 2 / 5), c1 = (uint16_t)(k->az + k->w * 2 / 5);
                const int16_t hc = (int16_t)(-40 + (k->h + 40) * 3 / 5);
                fx3_v e[3] = {
                    {fx3_sin(c0) >> 3, hc, fx3_cos(c0) >> 3},
                    {fx3_sin(k->az) >> 3, k->h, fx3_cos(k->az) >> 3},
                    {fx3_sin(c1) >> 3, hc, fx3_cos(c1) >> 3},
                };
                for (int j = 0; j < 3; j++) e[j] = fx3_dir_to_cam(fc, e[j]);
                const int m = fx3_face(fc, e, 3, s);
                if (m >= 3) poly_fill(pc, s, m, caps);
            }
        }
}

// ---- the road ----------------------------------------------------------------------------
enum { P_GRASS_L, P_WALL_L, P_KERB_L, P_EDGE_L, P_LINE_L, P_LINE_R, P_EDGE_R, P_KERB_R, P_WALL_R, P_GRASS_R,
       P_TOP_L, P_TOP_R, P_DASH_L, P_DASH_R, P_SHORE_R, NP };
#define QUAY (12 * M)                           // from the barrier to the water
#define WATER 4                                 // its colour

typedef struct {
    int seg;
    fx3_v c[NP];
    poly_v s[NP];
    uint16_t front;                             // a bit for each point at or past the near plane
} section_t;

#define SECTIONS 72
static section_t sec[SECTIONS];
static bool plain;                              // kerbs and barriers in one colour, no dashes (the views from up high)
static bool cam_far;                            // the far view: no corner boards
#define BACK_SECTIONS 27                        // 108 points, 432 m
static section_t back[BACK_SECTIONS];

static void make_section(section_t *x, const fx3_cam *fc, int seg) {
    const int n = course.n;
    seg = (seg % n + n) % n;
    x->seg = seg;
    const seg_t *g = &course.seg[seg], *pv = &course.seg[(seg + n - 1) % n];
    const uint16_t h = (uint16_t)(pv->head + (int16_t)(g->head - pv->head) / 2);
    const int32_t rx = fx3_cos(h), rz = -fx3_sin(h);           // to the right, Q15
    const int32_t half = HALF(g);
    // the ground to each side stops short of any other part of the road
    const int32_t gl = g->clear_l * M, gr = g->clear_r * M;
    const int32_t shore = half + RUNOFF + QUAY < gr ? half + RUNOFF + QUAY : gr;
    const int32_t off[NP] = {
        -gl, -(half + RUNOFF), -(half + KERB), -half, -half + M / 2, half - M / 2, half, half + KERB,
        half + RUNOFF, gr, -(half + RUNOFF), half + RUNOFF, -M / 5, M / 5, shore,
    };
    x->front = 0;
    for (int i = 0; i < NP; i++) {
        fx3_v w = {g->x + (int32_t)((int64_t)off[i] * rx >> 15), g->y, g->z + (int32_t)((int64_t)off[i] * rz >> 15)};
        if (i == P_TOP_L || i == P_TOP_R) w.y += M;
        if (i == P_GRASS_L || i == P_GRASS_R || i == P_SHORE_R) w.y -= M / 4;
        x->c[i] = fx3_to_cam(fc, w);
        if (x->c[i].z >= fc->near) {
            x->front |= (uint16_t)(1u << i);
            fx3_project(fc, x->c[i], &x->s[i]);
        }
    }
}

// a quad between the far section a (points ia, ib) and the near one b (jb, ja)
static void quad(poly_canvas *pc, const fx3_cam *fc, const section_t *a, int ia, int ib, const section_t *b, int jb,
                 int ja, uint8_t col) {
    const unsigned fa = a->front, fb = b->front;
    const bool all = (fa >> ia & 1) && (fa >> ib & 1) && (fb >> jb & 1) && (fb >> ja & 1);
    if (all) {
        const poly_v v[4] = {a->s[ia], a->s[ib], b->s[jb], b->s[ja]};
        poly_fill(pc, v, 4, col);
        return;
    }
    if (!(fa >> ia & 1) && !(fa >> ib & 1) && !(fb >> jb & 1) && !(fb >> ja & 1)) return;
    const fx3_v q[4] = {a->c[ia], a->c[ib], b->c[jb], b->c[ja]};
    poly_v out[8];
    const int n = fx3_face(fc, q, 4, out);
    if (n >= 3) poly_fill(pc, out, n, col);
}

#define NO_GRASS 0xFF                           // (draw_strip's ground: leave the grass out)
static void draw_strip(poly_canvas *pc, const fx3_cam *fc, const section_t *a, const section_t *b, int step,
                       uint8_t ground, int32_t dist) {
    const seg_t *g = &course.seg[b->seg];
    const bool corner = g->flags & (SEG_KERB_L | SEG_KERB_R);
    const bool fine = step == 1;
    if (ground != NO_GRASS) quad(pc, fc, a, P_GRASS_L, P_GRASS_R, b, P_GRASS_R, P_GRASS_L, ground);
    if (g->flags & SEG_WATER_R) quad(pc, fc, a, P_SHORE_R, P_GRASS_R, b, P_GRASS_R, P_SHORE_R, WATER);
    if (corner) {
        quad(pc, fc, a, P_WALL_L, P_KERB_L, b, P_KERB_L, P_WALL_L, 10);
        quad(pc, fc, a, P_KERB_R, P_WALL_R, b, P_WALL_R, P_KERB_R, 10);
        const uint8_t k = plain ? 8 : dist < 40 * M ? (b->seg & 1 ? 15 : 8) : fine ? (b->seg & 2 ? 15 : 8) : 8;
        quad(pc, fc, a, P_KERB_L, P_EDGE_L, b, P_EDGE_L, P_KERB_L, k);
        quad(pc, fc, a, P_EDGE_R, P_KERB_R, b, P_KERB_R, P_EDGE_R, k);
    }
    if (g->flags & SEG_START) {
        quad(pc, fc, a, P_EDGE_L, P_EDGE_R, b, P_EDGE_R, P_EDGE_L, 15);
    } else {
        quad(pc, fc, a, P_EDGE_L, P_EDGE_R, b, P_EDGE_R, P_EDGE_L, 14);
        if (dist < 48 * M) {
            quad(pc, fc, a, P_EDGE_L, P_LINE_L, b, P_LINE_L, P_EDGE_L, 15);
            quad(pc, fc, a, P_LINE_R, P_EDGE_R, b, P_EDGE_R, P_LINE_R, 15);
        }
        if (fine && !plain && b->seg % 3 == 0) quad(pc, fc, a, P_DASH_L, P_DASH_R, b, P_DASH_R, P_DASH_L, 15);
    }
    if (dist < 150 * M) {
        const uint8_t w = corner && fine && !plain ? (b->seg & 2 ? 15 : 8) : 15;
        quad(pc, fc, a, P_TOP_L, P_WALL_L, b, P_WALL_L, P_TOP_L, w);
        quad(pc, fc, a, P_WALL_R, P_TOP_R, b, P_TOP_R, P_WALL_R, w);
    }
}

static void draw_object(poly_canvas *pc, const fx3_cam *fc, const obj_t *o, const fx3_v *eye) {
    const model_t *m = &models[o->kind];
    if (cam_far && (o->kind == OBJ_ARROW_L || o->kind == OBJ_ARROW_R)) return;     // (the corners are in sight from up there)
    fx3_v at;
    uint16_t h;
    track_pos(o->seg * SEG_LEN, o->side * M, &at, &h);
    const int32_t dx = (at.x - eye->x) / M, dz = (at.z - eye->z) / M;
    if (dx * dx + dz * dz > m->reach * m->reach) return;
    if (o->side > 0 && o->kind != OBJ_GANTRY) h = (uint16_t)(h + 32768);
    placed_t pl;
    place(&pl, fc, at, h);
    if (pl.t.z < -40 * M) return;
    pl.body = pl.trim = 15;
    draw_model(pc, fc, &pl, m->parts, m->n, false);
}

// A car in full only when it's one of the nearest few and close; the
// rest as three boxes, and none past CAR_REACH: the field is big, and the
// pictures' bytes are what limit them
#ifndef CARS_FULL
#define CARS_FULL 4
#endif
#ifndef CAR_REACH
#define CAR_REACH (240 * M)
#endif
static void draw_car(poly_canvas *pc, const fx3_cam *fc, const car_t *c, bool full) {
    const fx3_v at = {c->x, c->y, c->z};
    const fx3_v t = fx3_to_cam(fc, at);
    if (t.z < 3 * M || t.z > CAR_REACH) return;       // (one beside the camera would be cut up by the near plane)
    draw_car_model(pc, fc, at, (uint16_t)(c->head >> 16), c->colour, c->trim, full && t.z <= 110 * M ? 1 : 0);
}

void draw_world(poly_canvas *pc, const camera_t *cam, const car_t *player) {
    const view_t *vw = &views[cam->view];
    const course_info_t *ci = course.info;
    const uint16_t yaw = (uint16_t)(cam->yaw >> 16);
    const int32_t sn = fx3_sin(yaw), cs = fx3_cos(yaw);
    fx3_v eye = {player->x - (int32_t)((int64_t)vw->back * sn >> 15), cam->y + vw->up,
                 player->z - (int32_t)((int64_t)vw->back * cs >> 15)};
    if (cam->view == VIEW_COCKPIT) eye.y = player->y + vw->up;
    fx3_cam fc;
    const int32_t cy = vw->horizon * POLY_SUB +
                       (int32_t)((int64_t)vw->focal * POLY_SUB * fx3_sin((uint16_t)vw->pitch) / fx3_cos((uint16_t)vw->pitch));
    fx3_cam_set(&fc, eye, yaw, vw->pitch, 128 * POLY_SUB, cy, vw->focal, M / 2);
    // From up high, the kerbs and barriers are one colour and the road has
    // no dashes: their stripes move in every picture, and the bytes are
    // what the two high views run short of
    plain = cam->view >= VIEW_HIGH;
    cam_far = cam->view == VIEW_FAR;
    // the sky, a haze along the horizon, the far hills, the ground
    const int hy = vw->horizon;
    poly_rect(pc, 0, 0, 256, hy - 8, ci->sky);                  // (the ground below the horizon is drawn once)
    poly_rect(pc, 0, hy - 8, 256, 8, ci->sky == 5 ? 7 : 15);
    draw_peaks(pc, &fc, ci->hills, 12, ci->caps, ci->skyline);
    poly_rect(pc, 0, hy, 256, 192 - hy, ci->ground);
    // the road's sections in sight, near to far, closer together near the camera
    const int n = course.n;
    const int first = player->seg - (vw->back > 0 ? vw->back / SEG_LEN + 2 : 1);
    int count = 0, steps[SECTIONS];
    int32_t dists[SECTIONS];
    int k = first;
    int32_t dist = -(vw->back > 0 ? vw->back : 0);
    while (count < SECTIONS) {
        const int step = dist < 120 * M ? 1 : dist < 240 * M ? 2 : 4;
        make_section(&sec[count], &fc, k);
        steps[count] = step;
        dists[count] = dist;
        count++;
        if (dist > 420 * M) break;
        k += step;
        dist += step * SEG_LEN;
    }
    // which strip each car is drawn after: the one its back is on
    int car_seg[CARS_MAX];
    bool full[CARS_MAX];
    int32_t far[CARS_MAX];
    for (int i = 0; i < ncars; i++) {
        car_seg[i] = seg_at(cars[i].s - 24 * M / 10);
        const int32_t dx = (cars[i].x - eye.x) / M, dz = (cars[i].z - eye.z) / M;
        far[i] = dx * dx + dz * dz;
    }
    for (int i = 0; i < ncars; i++) {
        int nearer = 0;
        for (int j = 0; j < ncars; j++) nearer += far[j] < far[i] || (far[j] == far[i] && j < i);
        full[i] = nearer < (cam->view >= VIEW_HIGH ? CARS_FULL / 2 : CARS_FULL);    // (cars are small from up high)
    }
    // an earlier stretch of road in sight, across a hairpin or the infield:
    // drawn first and coarsely, earliest (farthest ahead of the camera) first
    if (course.seg[player->seg].flags & SEG_BACK) {
        int nb = 0;
        for (int kb = first - 4 * BACK_SECTIONS; kb <= first && nb < BACK_SECTIONS; kb += 4) make_section(&back[nb++], &fc, kb);
        for (int j = 0; j + 1 < nb; j++) {
            const section_t *a = &back[j + 1], *b = &back[j];
            if (!a->front && !b->front) continue;
            // (its grass below the eye is on the ground drawn already, in the same colour)
            const bool low = course.seg[a->seg].y < eye.y && course.seg[b->seg].y < eye.y;
            draw_strip(pc, &fc, a, b, 4, low ? NO_GRASS : ci->ground, 200 * M);
            for (int s = 3; s >= 0; s--) {
                const int sg = (b->seg + s) % n;
                for (int o = course.obj_first[sg]; o < course.obj_first[sg + 1]; o++) draw_object(pc, &fc, &course.obj[o], &eye);
            }
            for (int i = 1; i < ncars; i++) {
                const int rel = ((car_seg[i] - b->seg) % n + n) % n;
                if (rel < 4) draw_car(pc, &fc, &cars[i], false);
            }
        }
    }
    // far to near
    for (int j = count - 2; j >= 0; j--) {
        const section_t *a = &sec[j + 1], *b = &sec[j];
        draw_strip(pc, &fc, a, b, steps[j], ci->ground, dists[j]);
        // what stands beside this stretch, far first
        for (int s = steps[j] - 1; s >= 0; s--) {
            const int sg = (b->seg + s) % n;
            for (int o = course.obj_first[sg]; o < course.obj_first[sg + 1]; o++) draw_object(pc, &fc, &course.obj[o], &eye);
        }
        for (int i = 0; i < ncars; i++) {
            if (cam->view == VIEW_COCKPIT && i == 0) continue;
            const int rel = ((car_seg[i] - b->seg) % n + n) % n;
            if (rel < steps[j]) draw_car(pc, &fc, &cars[i], full[i]);
        }
    }
    if (cam->view == VIEW_COCKPIT) {
        const fx3_v at = {player->x, player->y, player->z};
        draw_car_model(pc, &fc, at, (uint16_t)(player->head >> 16), player->colour, player->trim, -1);
    }
}

// ---- the course from above, for the course page ------------------------------------------
void draw_course_map(poly_canvas *pc, int x, int y, int w, int h, uint8_t colour) {
    int32_t x0 = 0x7FFFFFFF, x1 = -x0, z0 = x0, z1 = -x0;
    for (int i = 0; i < course.n; i++) {
        const seg_t *g = &course.seg[i];
        if (g->x < x0) x0 = g->x;
        if (g->x > x1) x1 = g->x;
        if (g->z < z0) z0 = g->z;
        if (g->z > z1) z1 = g->z;
    }
    int32_t span = x1 - x0 > z1 - z0 ? x1 - x0 : z1 - z0;
    if (span <= 0) return;
    const int32_t sx = (int32_t)((int64_t)(w - 4) * POLY_SUB * 4096 / span);
    const int32_t sz = (int32_t)((int64_t)(h - 4) * POLY_SUB * 4096 / span);
    const int32_t s = sx < sz ? sx : sz;
    const int32_t ox = x * POLY_SUB + (w * POLY_SUB - (int32_t)((int64_t)(x1 - x0) * s / 4096)) / 2;
    const int32_t oy = y * POLY_SUB + (h * POLY_SUB + (int32_t)((int64_t)(z1 - z0) * s / 4096)) / 2;
    for (int i = 0; i < course.n; i += 2) {
        const seg_t *a = &course.seg[i], *b = &course.seg[(i + 2) % course.n];
        const int32_t ax = ox + (int32_t)((int64_t)(a->x - x0) * s / 4096), ay = oy - (int32_t)((int64_t)(a->z - z0) * s / 4096);
        const int32_t bx = ox + (int32_t)((int64_t)(b->x - x0) * s / 4096), by = oy - (int32_t)((int64_t)(b->z - z0) * s / 4096);
        const poly_v q[4] = {{ax - 24, ay - 24}, {ax + 24, ay - 24}, {bx + 24, by + 24}, {bx - 24, by + 24}};
        const poly_v r[4] = {{ax - 24, ay - 24}, {bx - 24, by - 24}, {bx + 24, by + 24}, {ax + 24, ay + 24}};
        poly_fill(pc, q, 4, colour);
        poly_fill(pc, r, 4, colour);
        if (i == 0) {
            const poly_v st[4] = {{ax - 56, ay - 56}, {ax + 56, ay - 56}, {ax + 56, ay + 56}, {ax - 56, ay + 56}};
            poly_fill(pc, st, 4, 8);
        }
    }
}
