// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// car.c -- the cars: the player's, driven by the controls through an engine,
// six gears, tyres that grip and then slide, grass and sand, and barriers
// that bounce it back onto the road; and the rivals, who drive a racing
// line at their own speeds, pass, and can be bumped.
#include <string.h>

#include "game.h"

car_t cars[CARS_MAX];
int ncars;

#define TURN 4294967296LL                       // a turn in heading units
#define DEG(d) ((int64_t)((d) * TURN / 360))
#define Q16 65536

static const int32_t gear_top[GEARS] = {KMH(95), KMH(140), KMH(182), KMH(222), KMH(262), KMH(300)};
static const int32_t gear_acc[GEARS] = {   // peak m/s/s, Q16
    (int32_t)(11.0 * Q16), (int32_t)(8.6 * Q16), (int32_t)(6.9 * Q16), (int32_t)(5.6 * Q16), (int32_t)(4.6 * Q16),
    (int32_t)(3.9 * Q16)};
#define REDLINE 12500
#define WHEELBASE 3                             // metres
#ifndef FULL_LOCK_A
#define FULL_LOCK_A 31                          // m/s/s a full turn of the wheel asks for at speed
#endif
#ifndef ASSIST
#define ASSIST 45                               // % of the road's turn given when steering into it
#endif
#ifndef SKILL_TOP
#define SKILL_TOP 990                           // the fastest rival's pace, per mille of the speed table
#endif
#ifndef SKILL_STEP
#define SKILL_STEP 20                           // each one after a little slower
#endif
// the rubber band: no pull within BAND_NEAR m of the player, then up to
// BAND_EASE % slower ahead or BAND_PUSH % faster behind, BAND_FAR m on
#ifndef BAND_NEAR
#define BAND_NEAR 20
#endif
#ifndef BAND_FAR
#define BAND_FAR 180
#endif
#ifndef BAND_EASE
#define BAND_EASE 25
#endif
#ifndef BAND_PUSH
#define BAND_PUSH 8
#endif
#ifndef STEER_RATE
#define STEER_RATE 3600                         // how fast a stick's push turns the wheel, a frame (Q15)
#endif

int32_t car_kmh(const car_t *c) { return (int32_t)((int64_t)c->v * 3600 / 1000 / M); }

static int32_t isin(uint32_t a) { return fx3_sin((uint16_t)(a >> 16)); }
static int32_t icos(uint32_t a) { return fx3_cos((uint16_t)(a >> 16)); }

// where a car is on the road: its point, s and d
static void locate(car_t *c) {
    int i = c->seg;
    for (int tries = 0; tries < 16; tries++) {
        const seg_t *g = &course.seg[i];
        const int32_t dx = c->x - g->x, dz = c->z - g->z;
        const int32_t sn = fx3_sin(g->head), cs = fx3_cos(g->head);
        const int32_t along = (int32_t)(((int64_t)dx * sn + (int64_t)dz * cs) >> 15);
        if (along >= SEG_LEN) { i = (i + 1) % course.n; continue; }
        if (along < 0) { i = (i + course.n - 1) % course.n; continue; }
        c->seg = i;
        c->s = i * SEG_LEN + along;
        c->d = (int32_t)(((int64_t)dx * cs - (int64_t)dz * sn) >> 15);
        const seg_t *h = &course.seg[(i + 1) % course.n];
        c->y = g->y + (int32_t)((int64_t)(h->y - g->y) * along / SEG_LEN);
        return;
    }
}

static void place_on_track(car_t *c) {
    fx3_v p;
    uint16_t h;
    track_pos(c->s, c->d, &p, &h);
    c->x = p.x;
    c->y = p.y;
    c->z = p.z;
    c->seg = seg_at(c->s);
}

static void track_progress(car_t *c, int32_t old_s) {
    // a wrap of s is a lap, either way
    if (old_s > course.len * 3 / 4 && c->s < course.len / 4) c->lap++;
    else if (old_s < course.len / 4 && c->s > course.len * 3 / 4) c->lap--;
    c->progress = c->lap * course.len + c->s;
}

void cars_grid(int rivals) {
    static const uint8_t liveries[][2] = {{4, 15}, {11, 1}, {2, 15}, {13, 15}, {15, 4}, {7, 4},
                                          {10, 1}, {5, 1},  {6, 15}, {3, 1},   {1, 11}, {12, 15}};
    static const uint8_t numbers[] = {3, 11, 7, 22, 5, 16, 9, 14, 27, 4, 18, 31};
    memset(cars, 0, sizeof cars);
    ncars = rivals + 1;
    for (int k = 0; k < ncars; k++) {
        // slot k from the front; the player starts at the back (car 0)
        car_t *c = k == ncars - 1 ? &cars[0] : &cars[k + 1];
        c->s = course.len - (12 + 7 * k) * M;
        c->d = (k & 1 ? 3 : -3) * M;
        c->lap = -1;
        c->gear = 1;
        c->rpm = 2500;
        place_on_track(c);
        uint16_t h;
        fx3_v p;
        track_pos(c->s, c->d, &p, &h);
        c->head = c->vdir = (uint32_t)h << 16;
        c->progress = c->lap * course.len + c->s;
        if (c != &cars[0]) {
            const int r = (int)(c - cars) - 1;
            c->ai = true;
            c->colour = liveries[r % 12][0];
            c->trim = liveries[r % 12][1];
            c->number = numbers[r % 12];
            // the pace: the front of the grid the quickest, the field close
            c->skill = (uint16_t)(4096 * (SKILL_TOP - SKILL_STEP * r) / 1000);
            c->want_d = c->d;
        } else {
            c->colour = 8;
            c->trim = 15;
            c->number = 1;
        }
    }
}

// what the tyres hold before they slide, m/s/s: arcade grip on the road
// and kerbs, so a full turn of the wheel (at most FULL_LOCK_A) never
// slides there; much less on sand and grass
#ifndef GRIP_ROAD
#define GRIP_ROAD 38
#endif
static int32_t grip_of(int surface) {
    static const int32_t g[4] = {GRIP_ROAD * Q16, (GRIP_ROAD - 5) * Q16, 15 * Q16, 17 * Q16};
    return g[surface];
}

static void engine(car_t *c, int throttle, bool manual, bool up, bool down, int32_t *acc) {
    if (manual) {
        if (up && c->gear < GEARS) c->gear++;
        if (down && c->gear > 1) c->gear--;
    }
    int32_t rpm = (int32_t)((int64_t)REDLINE * c->v / gear_top[c->gear - 1]);
    if (!manual) {
        if (rpm > 12100 && c->gear < GEARS && throttle > 0) c->gear++;
        else if (rpm < 6400 && c->gear > 1) c->gear--;
        rpm = (int32_t)((int64_t)REDLINE * c->v / gear_top[c->gear - 1]);
    }
    if (rpm < 2600) rpm = 2600 + throttle * 12;  // the clutch slips off the line
    // the engine's pull: more in the middle of the revs, none past the limiter
    const int32_t q = (int32_t)((int64_t)rpm * 4096 / REDLINE);
    int32_t f = 2540 + q * 45 / 100;            // Q12: 0.62 + 0.45 q
    if (f > 4096) f = 4096;
    if (rpm > REDLINE + 150) f = 0;
    *acc = (int32_t)((int64_t)gear_acc[c->gear - 1] * f / 4096 * throttle / 255);
    c->rpm += (rpm - c->rpm) / 3;
    if (c->rpm > REDLINE + 300) c->rpm = REDLINE + 300;
}

static void barrier(car_t *c) {
    const seg_t *g = &course.seg[c->seg];
    const int32_t wall = HALF(g) + RUNOFF - M;  // the car's half width from the barrier
    if (c->d < wall && c->d > -wall) return;
    const int side = c->d > 0 ? 1 : -1;
    // the velocity along the road and across it
    uint16_t th;
    fx3_v p;
    track_pos(c->s, 0, &p, &th);
    const int32_t rel = (int32_t)(c->vdir - ((uint32_t)th << 16));
    const int64_t along = (int64_t)c->v * fx3_cos((uint16_t)((uint32_t)rel >> 16)) >> 15;
    int64_t across = (int64_t)c->v * fx3_sin((uint16_t)((uint32_t)rel >> 16)) >> 15;
    c->d = side * (wall - 8);
    if (across * side <= 0) {                   // already going back in
        place_on_track(c);
        return;
    }
    const int32_t impact = (int32_t)(across < 0 ? -across : across);    // 1/256 m/s
    across = -across / 4;
    int64_t along2 = along * (256 - (impact > 60 * M ? 150 : impact * 150 / (60 * M))) / 256;
    if (along2 < 0) along2 = 0;
    c->v = (int32_t)fx3_isqrt((uint64_t)(along2 * along2 + across * across));
    const uint16_t a = fx3_atan2((int32_t)across, (int32_t)along2);     // from the road's heading
    c->vdir = ((uint32_t)th << 16) + ((uint32_t)a << 16);
    // quick recovery: the car turns most of the way back to the road
    const int32_t beta = (int32_t)(c->head - c->vdir);
    c->head = c->vdir + (uint32_t)(beta / 3);
    c->hit = (uint8_t)(impact / 24 > 255 ? 255 : impact / 24);
    if (impact > 20 * M && !c->spin) {
        c->spin = 70;
        c->spin_rate = (int16_t)(side * 1100);
    }
    place_on_track(c);
}

void car_drive(car_t *c, const drive_t *in, bool manual) {
    const int32_t old_s = c->s;
    c->hit = 0;
    // the wheel: a stick's push ramps it, slower at speed; a wheel or an analog stick sets it
    if (in->steer_abs) {
        c->steer = (int16_t)((c->steer + in->steer) / 2);
    } else {
        const int32_t rate = STEER_RATE - (int32_t)((int64_t)c->v * 1300 / KMH(300));
        const int32_t back = 5200;
        int32_t s = c->steer, t = in->steer;
        if (t == 0) s = s > back ? s - back : s < -back ? s + back : 0;
        else if (t > s) s = s + rate > t ? t : s + rate;
        else s = s - rate < t ? t : s - rate;
        c->steer = (int16_t)s;
    }
    int32_t acc = 0;
    int throttle = in->throttle, brake = in->brake;
    if (c->spin) throttle = brake = 0;
    engine(c, throttle, manual, in->shift_up, in->shift_down, &acc);
    // what slows it: air, the tyres rolling, the brakes, the ground
    const int64_t v = c->v;
    int32_t drag = (int32_t)(v * v * 45 / 100000);
    if (c->draft) drag = drag * 6 / 10;
    int32_t slow = drag + (v > 0 ? 19661 : 0) + brake * (13 * Q16 / 255);
    if (c->surface == 3) slow += (int32_t)(3.5 * Q16) + (int32_t)(v * Q16 * 4 / 100 / M);
    if (c->surface == 2) slow += 6 * Q16 + (int32_t)(v * Q16 * 6 / 100 / M);
    if (c->spin) slow += 9 * Q16;
    int32_t nv = c->v + (acc - slow) / (M * HZ);
    if (nv < 0) nv = 0;
    c->v = nv;
    // the turn the wheel asks for, and what the tyres give
    const int32_t grip = grip_of(c->surface);
    // the wheel's angle at full lock: less at speed, so a full turn of the
    // wheel asks the tyres for FULL_LOCK_A m/s/s at any speed (a wide
    // turn at 300, a tight one at 100)
    int64_t dmax = (int64_t)FULL_LOCK_A * WHEELBASE * Q16 * Q16 / ((int64_t)c->v * c->v + Q16);   // rad, Q16
    if (dmax > 27525) dmax = 27525;                                             // 0.42 rad
    const int64_t delta = dmax * c->steer / 32767;
    const int64_t w_dem = (int64_t)c->v * delta / (M * WHEELBASE);              // rad/s, Q16
    const int64_t a_dem = (int64_t)c->v * (w_dem < 0 ? -w_dem : w_dem) / M;    // m/s/s, Q16
    int64_t w_v = w_dem, w_h = w_dem;
    // the cornering help: steering into a bend, the car also turns with the
    // road by part of its turn (more the further the wheel is turned), for
    // free: the tyres don't pay for it
    const int32_t rc = course.seg[c->seg].curve;
    int64_t w_help = 0;
    if (!c->spin && c->surface <= 1 && (int64_t)rc * c->steer > 0) {
        const int32_t as = c->steer < 0 ? -c->steer : c->steer;
        const int64_t w_road = (int64_t)rc * c->v * 6283 / (4 * 256 * 1000);   // the road's turn, rad/s Q16
        w_help = w_road * ASSIST / 100 * (as > 20000 ? 20000 : as) / 20000;
    }
    int32_t beta = (int32_t)(c->head - c->vdir);
    if (c->spin) {
        c->head += (uint32_t)((int64_t)c->spin_rate * 130000);
        c->spin_rate = (int16_t)(c->spin_rate * 15 / 16);
        if (--c->spin == 0) {
            // facing the way the road goes again, slowly
            uint16_t th;
            fx3_v p;
            track_pos(c->s, 0, &p, &th);
            c->head = c->vdir = (uint32_t)th << 16;
        }
        c->slide = 200;
    } else if (a_dem > grip && c->v > 4 * M) {
        w_v = (int64_t)grip * M / c->v * (w_dem < 0 ? -1 : 1);
        w_h = w_v + (w_dem - w_v) / 2;
        const int64_t over = a_dem - grip;
        c->v -= (int32_t)(over * 15 / 100 / (M * HZ) + 1);
        c->slide = (uint8_t)(over / Q16 * 20 > 255 ? 255 : over / Q16 * 20 + 40);
    } else {
        c->head -= (uint32_t)(beta / 8);
        c->vdir += (uint32_t)(beta / 16);
        c->slide = c->slide > 24 ? c->slide - 24 : 0;
    }
    if (!c->spin) {
        c->head += (uint32_t)((w_h + w_help) * 17384 / 100);
        c->vdir += (uint32_t)((w_v + w_help) * 17384 / 100);
        beta = (int32_t)(c->head - c->vdir);
        const int32_t ab = beta < 0 ? -beta : beta;
        // a slide scrubs speed, and a wild one becomes a spin
        c->v -= (int32_t)((int64_t)c->v * (ab >> 16) * 9 / (10430LL * 10 * HZ));
        if (c->v < 0) c->v = 0;
        if (ab > DEG(50) && c->v > 8 * M) {
            c->spin = 70;
            c->spin_rate = (int16_t)(beta > 0 ? 900 : -900);
        }
    }
    // move
    const int32_t step = c->v / HZ;
    c->x += (int32_t)((int64_t)step * isin(c->vdir) >> 15);
    c->z += (int32_t)((int64_t)step * icos(c->vdir) >> 15);
    locate(c);
    // what's under the wheels
    const seg_t *g = &course.seg[c->seg];
    const int32_t ad = c->d < 0 ? -c->d : c->d, half = HALF(g);
    const bool kerbs = g->flags & (c->d < 0 ? SEG_KERB_L : SEG_KERB_R);
    c->surface = ad <= half ? 0 : ad <= half + KERB && kerbs ? 1 : kerbs ? 2 : 3;
    barrier(c);
    track_progress(c, old_s);
}

// ---- the rivals -------------------------------------------------------------------------
void car_ai(car_t *c, const car_t *player) {
    const int32_t old_s = c->s;
    const seg_t *g = &course.seg[seg_at(c->s + 12 * M)];
    // its pace: the course's speed for the turn ahead, its skill, and a
    // rubber band to the player
    int32_t vt = (int32_t)((int64_t)g->vmax * M * c->skill / 4096);
    // The rubber band: a rival well ahead of the player eases off, one well
    // behind pushes on, so a player who drives badly still has cars near
    // to race, and one who drives well still pulls away (the push is less
    // than a good lap's margin). Its place is still where it really is.
    const int32_t gap = (c->progress - player->progress) / M;   // metres ahead of the player
    int band = 4096;
    if (gap > BAND_NEAR) {
        const int32_t g2 = gap - BAND_NEAR > BAND_FAR ? BAND_FAR : gap - BAND_NEAR;
        band = 4096 - g2 * (4096 * BAND_EASE / 100) / BAND_FAR;
    } else if (gap < -BAND_NEAR) {
        const int32_t g2 = -gap - BAND_NEAR > BAND_FAR ? BAND_FAR : -gap - BAND_NEAR;
        band = 4096 + g2 * (4096 * BAND_PUSH / 100) / BAND_FAR;
    }
    if (c->finished) band = 3300;
    vt = (int32_t)((int64_t)vt * band / 4096);
    const int32_t ad = c->d < 0 ? -c->d : c->d;
    if (ad > HALF(&course.seg[c->seg]) + M / 2 && vt > 30 * M) vt = 30 * M;   // on the grass
    // where it wants to be across the road: its line, or past someone
    const int32_t lim = HALF(g) - M - M / 4;
    int32_t want = g->line * (M / 8);
    int32_t ahead = 0x7FFFFFFF, cap = 0x7FFFFFFF;
    for (int k = 0; k < ncars; k++) {
        const car_t *o = &cars[k];
        if (o == c) continue;
        const int32_t ds = s_diff(o->s, c->s), dd = o->d - c->d;
        if (ds <= 0 || ds > 30 * M) continue;
        const int32_t add = dd < 0 ? -dd : dd;
        if (add > 26 * M / 10 || c->v < o->v - M) continue;
        if (ds < ahead) {
            ahead = ds;
            int32_t pass = o->d > c->d ? o->d - 33 * M / 10 : o->d + 33 * M / 10;
            if (pass > lim || pass < -lim) pass = o->d > c->d ? o->d + 33 * M / 10 : o->d - 33 * M / 10;
            if (pass > lim || pass < -lim) {
                if (ds < 10 * M) cap = o->v - M / 2;            // no room: wait behind
                pass = c->d;
            }
            want = pass;
        }
    }
    if (want > lim) want = lim;
    if (want < -lim) want = -lim;
    c->want_d = want;
    if (vt > cap) vt = cap;
    // the throttle and the brakes
    if (c->v < vt) {
        int32_t a = 10 * M - c->v * 9 / 100;                    // m/s/s, as 1/256 m/s
        if (a < 2 * M) a = 2 * M;
        int32_t dv = a / HZ;
        if (c->v + dv > vt) dv = vt - c->v;
        c->v += dv;
    } else {
        int32_t dv = (RIVAL_BRAKE + 2) * M / HZ;
        if (c->v - dv < vt) dv = c->v - vt;
        c->v -= dv;
    }
    if (c->v < 0) c->v = 0;
    // steer across, at 4 m/s at most
    int32_t dd = (c->want_d - c->d) * 2 / HZ;
    const int32_t maxd = 4 * M / HZ;
    if (dd > maxd) dd = maxd;
    if (dd < -maxd) dd = -maxd;
    c->d += dd;
    c->s = s_wrap(c->s + c->v / HZ);
    // where that is, and its heading: the road's, turned by its move across
    fx3_v p;
    uint16_t h;
    track_pos(c->s, c->d, &p, &h);
    c->x = p.x;
    c->y = p.y;
    c->z = p.z;
    c->seg = seg_at(c->s);
    const int32_t turn = c->v > M ? (int32_t)((int64_t)dd * HZ * 10430 / c->v) : 0;   // radians as 16-bit angle
    c->head = c->vdir = (uint32_t)(h + turn) << 16;
    // its engine, for the sound
    int32_t rpm = (int32_t)((int64_t)REDLINE * c->v / gear_top[c->gear - 1]);
    if (rpm > 12100 && c->gear < GEARS) c->gear++;
    else if (rpm < 6400 && c->gear > 1) c->gear--;
    c->rpm = (int32_t)((int64_t)REDLINE * c->v / gear_top[c->gear - 1]);
    if (c->rpm < 2600) c->rpm = 2600;
    track_progress(c, old_s);
}

// ---- cars that touch, and the slipstream ------------------------------------------------
void cars_touch(void) {
    for (int i = 0; i < ncars; i++) cars[i].draft = false;
    for (int i = 0; i < ncars; i++)
        for (int j = i + 1; j < ncars; j++) {
            car_t *a = &cars[i], *b = &cars[j];
            const int32_t ds = s_diff(b->s, a->s), dd = b->d - a->d;
            const int32_t ads = ds < 0 ? -ds : ds, add = dd < 0 ? -dd : dd;
            // a slipstream: close behind, in line
            if (add < 16 * M / 10 && ads > 4 * M && ads < 35 * M) {
                if (ds > 0) a->draft = true;
                else b->draft = true;
            }
            const int32_t len = 44 * M / 10, wid = 185 * M / 100;
            if (ads >= len || add >= wid) continue;
            car_t *front = ds > 0 ? b : a, *rear = ds > 0 ? a : b;
            if (wid - add < len - ads) {
                // side by side: pushed apart
                const int32_t push = (wid - add) / 2 + 4;
                if (dd > 0) { a->d -= push; b->d += push; }
                else { a->d += push; b->d -= push; }
                const uint8_t hard = 60;
                if (!a->ai) { a->hit = hard; a->head += (uint32_t)(dd > 0 ? -DEG(2) : DEG(2)); a->vdir = a->head; }
                if (!b->ai) { b->hit = hard; b->head += (uint32_t)(dd > 0 ? DEG(2) : -DEG(2)); b->vdir = b->head; }
            } else {
                // from behind: the one behind slows, the one in front is shoved
                const int32_t rv = rear->v;
                if (rear->v > front->v) {
                    rear->v = front->v * 95 / 100;
                    front->v += (rv - front->v) / 3;
                }
                rear->s = s_wrap(rear->s - (len - ads));
                rear->hit = front->hit = 90;
            }
            if (!a->ai) place_on_track(a);
            if (!b->ai) place_on_track(b);
        }
}

void cars_order(void) {
    int order[CARS_MAX];
    for (int i = 0; i < ncars; i++) order[i] = i;
    for (int i = 1; i < ncars; i++) {
        const int t = order[i];
        int j = i - 1;
        for (; j >= 0; j--) {
            const car_t *x = &cars[order[j]], *y = &cars[t];
            bool after;
            if (x->finished != y->finished) after = !x->finished;
            else if (x->finished) after = x->finish_frames > y->finish_frames;
            else after = x->progress < y->progress;
            if (!after) break;
            order[j + 1] = order[j];
        }
        order[j + 1] = t;
    }
    for (int i = 0; i < ncars; i++) cars[order[i]].place = i + 1;
}

// ---- a driver for the player's car: the attract mode's, and the bench's -----------------
void car_autopilot(const car_t *c, drive_t *out) {
    // aim at the racing line 18 m ahead, at the speed a fast rival would take it
    const int32_t look = 18 * M;
    const seg_t *g = &course.seg[seg_at(c->s + look)];
    fx3_v p;
    uint16_t h;
    track_pos(c->s + look, g->line * (M / 8), &p, &h);
    const uint16_t want = fx3_atan2(p.x - c->x, p.z - c->z);
    const int32_t err = (int16_t)(want - (uint16_t)(c->head >> 16));     // + to the right
    int32_t st = err * 12;
    if (st > 32767) st = 32767;
    if (st < -32767) st = -32767;
    out->steer = (int16_t)st;
    out->steer_abs = true;
    const int32_t vt = course.seg[seg_at(c->s + 20 * M)].vmax * M * 102 / 100;
    out->throttle = c->v < vt ? 255 : 0;
    out->brake = c->v > vt + 3 * M ? 255 : 0;
    out->shift_up = out->shift_down = false;
}
