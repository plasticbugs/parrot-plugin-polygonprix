// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// test/handling.c -- how the car drives and how the rivals race, on this
// computer, with no pictures. test/run.sh racer-handling builds and runs it:
//
//   cc -std=c11 -O2 -Ilib -Isrc test/handling.c src/car.c src/track.c lib/fix3d/fix3d.c -o handling
//
// 1. An average driver round each course: the stick's push on or off
//    (with a reaction of 0.1 s), or an analog stick, or a wheel turned in
//    steps, aiming at the middle of the road, the throttle flat but for a
//    lift and a brake before the slower turns. On Meadow Ring laps 2 and 3
//    must stay on the road and never slide. On the harder courses they
//    may run wide onto the sand when they come into a tight turn too fast,
//    but never far, and never into the barrier.
// 2. Races against the 11 rivals, for a poor, an average and a good
//    driver, with the game's clock. The poor one must still have cars to
//    pass and the leader in reach, the average one must finish, and the
//    good one must win.
#include <stdio.h>
#include <string.h>

#include "game.h"

static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { printf("  FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

typedef struct {
    int delay;                                  // frames between seeing and steering
    int lift, brake;                            // % of a rival's pace (scaled to 23 m/s/s corners) where it lifts, brakes
    bool line;                                  // aims at the racing line, not the middle
    int input;                                  // 0 the stick's push, 1 an analog stick, 2 a wheel in steps
} driver_t;

typedef struct {
    int32_t hist[64];
    int32_t wheel;
} mind_t;

static void think(const driver_t *dr, mind_t *m, const car_t *p, int f, drive_t *d) {
    const int32_t look = 16 * M + p->v * 4 / 10;
    const seg_t *ga = &course.seg[seg_at(p->s + look)];
    fx3_v a;
    uint16_t h;
    track_pos(p->s + look, dr->line ? ga->line * (M / 8) : 0, &a, &h);
    const uint16_t want = fx3_atan2(a.x - p->x, a.z - p->z);
    m->hist[f & 63] = (int16_t)(want - (uint16_t)(p->head >> 16));
    const int32_t e = m->hist[(f - dr->delay) & 63];
    memset(d, 0, sizeof *d);
    int32_t t = e * 9;
    if (t > 32767) t = 32767;
    if (t < -32767) t = -32767;
    if (dr->input == 0) {
        d->steer = (int16_t)(e > 364 ? 32767 : e < -364 ? -32767 : 0);     // past 2 degrees
    } else if (dr->input == 1) {
        d->steer = (int16_t)t;
        d->steer_abs = true;
    } else {
        if (m->wheel < t - 2600) m->wheel += 5200;
        else if (m->wheel > t + 2600) m->wheel -= 5200;
        if (m->wheel > 32767) m->wheel = 32767;
        if (m->wheel < -32767) m->wheel = -32767;
        d->steer = (int16_t)m->wheel;
        d->steer_abs = true;
    }
    // its sense of a turn's speed: a rival's, as if they cornered at 23 m/s/s
    const int32_t vt = (int32_t)((int64_t)course.seg[seg_at(p->s + 30 * M)].vmax * M *
                                 fx3_isqrt((uint64_t)23 * 4096 / course.info->rival_a) / 64);
    d->throttle = 255;
    if (p->v > vt * dr->lift / 100) {
        d->throttle = 0;
        d->brake = p->v > vt * dr->brake / 100 ? 255 : 0;
    }
}

static void lap_test(const char *name, int input, int which) {
    const driver_t dr = {6, 125, 140, false, input};
    mind_t m;
    memset(&m, 0, sizeof m);
    course_build(which);
    cars_grid(0);
    car_t *p = &cars[0];
    int off = 0, slide = 0, hits = 0, lapf = 0;
    int32_t worst = -9999, kmh = 0, n = 0;
    float laps[3] = {0};
    for (int f = 0; f < 60 * 200 && p->lap < 3; f++) {
        drive_t d;
        think(&dr, &m, p, f, &d);
        const int lap0 = p->lap;
        car_drive(p, &d, false);
        if (p->lap >= 1) {
            const int32_t ad = p->d < 0 ? -p->d : p->d, over = ad - HALF(&course.seg[p->seg]);
            if (over > worst) worst = over;
            off += p->surface >= 2;
            slide += p->slide > 40;
            hits += p->hit > 20;
            kmh += car_kmh(p);
            n++;
        }
        if (p->lap != lap0 && p->lap > 0 && p->lap <= 3) {
            laps[p->lap - 1] = (float)((f - lapf) / 59.94);
            lapf = f;
        }
    }
    printf("  %s: laps %.2f %.2f s, %d km/h on average, off the road %d frames, sliding %d, hits %d, "
           "closest to the edge %.1f m %s\n",
           name, laps[1], laps[2], (int)(n ? kmh / n : 0), off, slide, hits, worst < 0 ? -worst / 256.0 : worst / 256.0,
           worst < 0 ? "inside" : "outside");
    if (which == 0) CHECK(off == 0 && slide == 0 && hits == 0, "%s: an average driver left the road or slid", name);
    else CHECK(hits == 0 && worst < 3 * M, "%s: an average driver hit the barrier or ran far wide", name);
}

typedef struct {
    int place, gained;
    int32_t leader;                             // m the best rival is ahead at the end (- behind)
    int left, least;                            // seconds on the clock at the end, and the fewest on the way
    bool finished;
} result_t;

static result_t race(const char *name, const driver_t *dr, int which) {
    mind_t m;
    memset(&m, 0, sizeof m);
    course_build(which);
    cars_grid(11);
    cars_order();
    car_t *p = &cars[0];
    const course_info_t *ci = course.info;
    result_t r = {0};
    int last = p->place;
    int32_t clock = ci->time0 * HZ, least = clock, maxp = p->progress;
    for (int f = 0; f < 60 * 600 && p->lap < ci->laps && clock > 0; f++) {
        drive_t d;
        think(dr, &m, p, f, &d);
        if (f < 240) d.throttle = 0;            // the lights
        car_drive(p, &d, false);
        if (f >= 240)
            for (int i = 1; i < ncars; i++) car_ai(&cars[i], p);
        cars_touch();
        cars_order();
        if (p->place < last) r.gained += last - p->place;
        last = p->place;
        // the clock, as the game keeps it: the checkpoints and the line add time
        if (f >= 240) {
            clock--;
            for (int k = 0; k < ci->laps; k++) {
                for (int c = 0; c < course.ncheck - 1; c++) {
                    const int32_t at = k * course.len + course.check[c] * SEG_LEN;
                    if (maxp < at && p->progress >= at) clock += ci->check_time[c] * HZ;
                }
                const int32_t line = (k + 1) * course.len;
                if (k + 1 < ci->laps && maxp < line && p->progress >= line) clock += ci->check_time[course.ncheck - 1] * HZ;
            }
            if (p->progress > maxp) maxp = p->progress;
            if (clock < least) least = clock;
        }
    }
    int32_t lead = -0x7FFFFFFF;
    for (int i = 1; i < ncars; i++)
        if (cars[i].progress > lead) lead = cars[i].progress;
    r.place = p->place;
    r.leader = (lead - p->progress) / M;
    r.finished = p->lap >= ci->laps;
    r.left = clock / HZ;
    r.least = least / HZ;
    printf("  %s driver: %s, place %d of %d, %d places gained on the way, the best rival %+d m at the end, "
           "%d s left on the clock (%d at the least)\n",
           name, r.finished ? "finished" : "TIME OVER", r.place, ncars, r.gained, (int)r.leader, r.left, r.least);
    return r;
}

int main(void) {
    printf("handling: an average driver, laps 2 and 3 of %s\n", course_info(0)->name);
    lap_test("the stick's push", 0, 0);
    lap_test("an analog stick", 1, 0);
    lap_test("a wheel in steps", 2, 0);
    for (int which = 1; which < course_count(); which++) {
        printf("handling: an average driver, laps 2 and 3 of %s\n", course_info(which)->name);
        lap_test("the stick's push", 0, which);
        lap_test("an analog stick", 1, which);
    }
    static const driver_t poor = {14, 100, 112, false, 0}, avg = {6, 112, 125, false, 0}, good = {4, 128, 140, true, 0};
    for (int which = 0; which < course_count(); which++) {
        printf("handling: %s, races with 11 rivals\n", course_info(which)->name);
        result_t r = race("a poor", &poor, which);
        CHECK(r.gained >= 3 && r.leader < 250, "the poor driver had no cars to pass, or the leader got away");
        r = race("an average", &avg, which);
        CHECK(r.finished, "the average driver ran out of time");
        CHECK(r.gained >= 5, "the average driver passed too few");
        r = race("a good", &good, which);
        CHECK(r.place == 1, "the good driver didn't win");
    }
    printf(fails ? "handling: %d FAILED\n" : "handling: ok\n", fails);
    return fails != 0;
}
