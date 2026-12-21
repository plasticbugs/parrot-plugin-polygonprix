// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// game.c -- the pages and the race's rules: the title, the course and the
// gearbox, then the lights, the laps, the clock that checkpoints add to,
// and the results. Each TV frame: the controls, a step of the game, a
// picture every other frame (30 a second), and the list that sends it.
#include <stdio.h>
#include <string.h>

#include "g2buf/g2buf.h"
#include "game.h"

#define RIVALS 11                               // a field of twelve, the player at the back
#define PIC_FRAMES 2                            // a picture every 2 TV frames: 30 a second
// the kernel's frame start with controller 2 and the spinner, and the time
// each list keeps for the spinner's steps (cvframes.h: CVF_SPIN_*)
#define START_T 830
#define VB_LIMIT (G2_BLANK_LIMIT - G2_END_T - 2 * 151)
#define LIST_LIMIT (G2_LIST_LIMIT - G2_END_T - 6 * 151)

enum { ST_TITLE, ST_COURSE, ST_GEARBOX, ST_COUNT, ST_RACE, ST_FINISHED, ST_TIMEOVER, ST_RESULTS };

game_stats_t game_stats;

static g2buf_t g2;
static uint8_t canvas[2][POLY_W * POLY_H] __attribute__((aligned(4)));
static int cur;
static uint32_t frame, next_pic, last_shown, drawn_at, sent_at;
static int state, state_frames;
static camera_t cam;
static int course_no, menu_sel;
static bool manual, paused, autopilot;
static int32_t time_left;                       // frames
static uint32_t race_frames, lap_start, best_lap;
static uint32_t lap_times[8];
static int laps_done;
static int32_t maxp;
static char msg[1][32];
static int msg_frames;
static uint8_t msg_colour;
static int wrong_frames;
static int32_t wheel;                           // a spinner's wheel, Q15
static int wheel_still;
static uint8_t prev_held, prev_held2, prev_menu;
static int8_t prev_key = -1, prev_key2 = -1;
static bool prev_up, prev_down, prev_view, prev_pause;
static bool right_seen;                         // a right fire button was pressed (so not a Driving Module)

static void go(int st) {
    state = st;
    state_frames = 0;
}

// a notice in the band at the bottom of the screen: one short line,
// NOTICE_FRAMES long, steady (nothing over the road while you drive)
#define NOTICE_FRAMES 90
static void say(const char *a, const char *b, int frames, uint8_t colour) {
    size_t n = 0;
    const char *parts[3] = {a, b && *b ? "  " : "", b ? b : ""};
    for (int k = 0; k < 3; k++)
        for (const char *q = parts[k]; *q && n < sizeof msg[0] - 1; q++) msg[0][n++] = *q;
    msg[0][n] = 0;
    msg_frames = frames;
    msg_colour = colour;
}

static void race_start(bool countdown) {
    course_build(course_no);
    cars_grid(RIVALS);
    cars_order();                               // the places on the grid
    cam.set = false;
    camera_follow(&cam, &cars[0], true);
    time_left = course.info->time0 * HZ;
    race_frames = lap_start = best_lap = 0;
    laps_done = 0;
    maxp = cars[0].progress;
    memset(lap_times, 0, sizeof lap_times);
    msg_frames = 0;
    paused = false;
    wrong_frames = 0;
    go(countdown ? ST_COUNT : ST_RACE);
}

void game_quick_race(int course_no_, int view, bool auto_) {
    course_no = course_no_;
    autopilot = auto_;
    cam.view = view;
    race_start(false);
    time_left = 60 * 60 * HZ;
}

void game_init(void) {
    g2buf_init(&g2);
    // the score line first, then each third from the bottom up: near before far
    static const uint8_t rows[24] = {0, 1, 7, 6, 5, 4, 3, 2, 15, 14, 13, 12, 11, 10, 9, 8, 23, 22, 21, 20, 19, 18, 17, 16};
    g2buf_order(&g2, rows);
    cam.view = VIEW_LOW;
    course_no = 0;
    for (int k = course_count() - 1; k >= 0; k--) course_build(k);     // (about 0.13 s, before the first picture)
    go(ST_TITLE);
}

// ---- the controls ------------------------------------------------------------------------
typedef struct {
    drive_t drive;
    uint8_t pressed;                            // K_* that went down
    int key;                                    // a key that went down (either controller), -1
    bool view_next, pause;
} events_t;

static void controls(const inputs_t *in, events_t *e) {
    memset(e, 0, sizeof *e);
    // the pages: either controller's stick and fire buttons (a Driving
    // Module player has controller 2 in hand), or an analog stick's push
    const uint8_t menu = (uint8_t)(in->held | in->held2 | (in->stick_y > 20000 ? K_UP : 0) | (in->stick_y < -20000 ? K_DOWN : 0) |
                                   (in->stick_x > 20000 ? K_RIGHT : 0) | (in->stick_x < -20000 ? K_LEFT : 0));
    e->pressed = (uint8_t)(menu & ~prev_menu);
    prev_menu = menu;
    const uint8_t dig = (uint8_t)(in->held & ~prev_held);
    const uint8_t pressed2 = (uint8_t)(in->held2 & ~prev_held2);
    e->key = in->key >= 0 && in->key != prev_key ? in->key : in->key2 >= 0 && in->key2 != prev_key2 ? in->key2 : -1;
    e->view_next = in->view_next && !prev_view;
    e->pause = (in->pause && !prev_pause) || e->key == KEY_HASH;
    drive_t *d = &e->drive;
    // steering: a spinner's wheel, an analog stick, or the stick's push
    if (in->spinner) {
        if (in->spin) {
            wheel += in->spin * 2600;
            wheel_still = 0;
        } else if (++wheel_still > 30) wheel -= wheel / 48;     // a wheel let go drifts back to the middle, slowly
        if (wheel > 32767) wheel = 32767;
        if (wheel < -32767) wheel = -32767;
    }
    const int16_t sx = in->stick_x;
    if (in->held & (K_LEFT | K_RIGHT)) {
        d->steer = (int16_t)(in->held & K_LEFT ? -32767 : 32767);
        d->steer_abs = false;
    } else if (in->stick_abs && (sx > 2500 || sx < -2500)) {
        // a little dead zone, then a gentle curve: fine near the middle
        int32_t v = sx > 0 ? sx - 2500 : sx + 2500;
        v = v * 32767 / (32767 - 2500);
        v = (int32_t)((int64_t)v * ((v < 0 ? -v : v) + 32767) / 65534);
        d->steer = (int16_t)v;
        d->steer_abs = true;
    } else if (in->spinner) {
        d->steer = (int16_t)wheel;
        d->steer_abs = true;
    } else {
        d->steer = 0;
        d->steer_abs = in->stick_abs;
    }
    // throttle and brake: analog triggers, or the fire buttons, the left
    // one the brake and the right one the gas. The Driving Module's pedal
    // is the left fire button and it has no right one: once a wheel has
    // turned and no right fire button has ever been pressed, the left one
    // is the gas
    if (in->held & K_FIRE_R) right_seen = true;
    if (in->pedals && (in->throttle || in->brake)) {
        d->throttle = in->throttle;
        d->brake = in->brake;
    } else if (in->spinner && !right_seen) {
        d->throttle = in->held & K_FIRE_L ? 255 : 0;
        d->brake = 0;
    } else {
        d->throttle = in->held & K_FIRE_R ? 255 : 0;
        d->brake = in->held & K_FIRE_L ? 255 : 0;
    }
    // gears: the stick (either controller) up and down, or a pad's shoulders
    d->shift_up = (dig & K_UP) || (pressed2 & K_UP) || (in->shift_up && !prev_up);
    d->shift_down = (dig & K_DOWN) || (pressed2 & K_DOWN) || (in->shift_down && !prev_down);
    prev_held = in->held;
    prev_held2 = in->held2;
    prev_key = in->key;
    prev_key2 = in->key2;
    prev_up = in->shift_up;
    prev_down = in->shift_down;
    prev_view = in->view_next;
    prev_pause = in->pause;
}

// ---- the race ----------------------------------------------------------------------------
static void lap_done(int k) {
    const uint32_t t = race_frames - lap_start;
    lap_start = race_frames;
    if (k - 1 < 8) lap_times[k - 1] = t;
    if (!best_lap || t < best_lap) best_lap = t;
    laps_done = k;
    char s[16], b[32];
    fmt_time(s, t);
    if (k >= course.info->laps) {
        cars[0].finished = true;
        cars[0].finish_frames = race_frames;
        sound_jingle(JINGLE_FINISH);
        say("FINISH", s, 240, 11);
        go(ST_FINISHED);
        return;
    }
    time_left += course.info->check_time[1] * HZ;
    const bool best = k > 1 && t == best_lap;
    snprintf(b, sizeof b, "%s %s", best ? "BEST LAP" : "LAP", s);
    char more[16];
    snprintf(more, sizeof more, "+%d SEC", course.info->check_time[1]);
    if (k == course.info->laps - 1) {
        sound_jingle(JINGLE_FINAL);
        char f[32];
        snprintf(f, sizeof f, "FINAL LAP  %s", s);
        say(f, more, NOTICE_FRAMES, 11);
    } else {
        sound_jingle(JINGLE_LAP);
        say(b, more, NOTICE_FRAMES, best ? 7 : 15);
    }
}

static void progress_events(void) {
    const car_t *p = &cars[0];
    const int32_t prog = p->progress;
    if (prog <= maxp) return;
    const int32_t len = course.len;
    for (int k = 1; k <= course.info->laps; k++) {
        const int32_t at = k * len;
        if (maxp < at && prog >= at && state == ST_RACE) lap_done(k);
    }
    for (int k = 0; k < course.info->laps; k++) {
        const int32_t at = k * len + course.check[0] * SEG_LEN;
        if (maxp < at && prog >= at && state == ST_RACE) {
            time_left += course.info->check_time[0] * HZ;
            char b[24];
            snprintf(b, sizeof b, "+%d SEC", course.info->check_time[0]);
            sound_jingle(JINGLE_CHECK);
            say("CHECKPOINT", b, NOTICE_FRAMES, 11);
        }
    }
    maxp = prog;
}

static void race_step(const events_t *e) {
    car_t *p = &cars[0];
    if (state == ST_COUNT) {
        const int f = state_frames;
        if (f == 60 || f == 120 || f == 180) sound_jingle(JINGLE_COUNT);
        if (f == 240) {
            sound_jingle(JINGLE_GO);
            say("GO!", "", 50, 3);
            go(ST_RACE);
        }
        p->rpm += ((e->drive.throttle ? 11000 : 2600) - p->rpm) / 6;
        camera_follow(&cam, p, false);
        return;
    }
    drive_t d = e->drive;
    if (autopilot || state == ST_FINISHED) car_autopilot(p, &d);
    if (state == ST_FINISHED) d.throttle = (uint8_t)(p->v > 30 * M ? 0 : 160);
    if (state == ST_TIMEOVER) { d.throttle = 0; d.brake = 60; }
    car_drive(p, &d, manual && !autopilot && state == ST_RACE);
    for (int i = 1; i < ncars; i++) car_ai(&cars[i], p);
    cars_touch();
    for (int i = 1; i < ncars; i++) {
        car_t *c = &cars[i];
        if (!c->finished && c->lap >= course.info->laps) {
            c->finished = true;
            c->finish_frames = race_frames;
        }
    }
    cars_order();
    race_frames++;
    progress_events();
    if (state == ST_RACE) {
        if (time_left > 0) time_left--;
        if (time_left == 0) {
            sound_jingle(JINGLE_OVER);
            msg_frames = 0;                     // (TIME OVER has its page, below)
            go(ST_TIMEOVER);
        }
        // going the wrong way
        uint16_t th;
        fx3_v q;
        track_pos(p->s, 0, &q, &th);
        const int32_t c = fx3_cos((uint16_t)((p->vdir >> 16) - th));
        wrong_frames = c < -16000 && p->v > 3 * M ? wrong_frames + 1 : 0;
    }
    camera_follow(&cam, p, false);
}

// ---- the pictures ------------------------------------------------------------------------
static poly_canvas pc;

static void hud(uint8_t *pix) {
    const car_t *p = &cars[0];
    char s[32], t[16];
    panel(pix, 0, 0, 32, 2, 1);
    const int secs = (time_left + HZ - 1) / HZ;
    snprintf(s, sizeof s, "TIME %2d", secs > 99 ? 99 : secs);
    text(pix, 2, 0, s, (uint8_t)(secs <= 10 && (frame & 16) ? 9 : 11), 1);
    const int lap = laps_done + 1 > course.info->laps ? course.info->laps : laps_done + 1;
    snprintf(s, sizeof s, "LAP %d/%d", lap, course.info->laps);
    text(pix, 11, 0, s, 15, 1);
    snprintf(s, sizeof s, "POS %d/%d", p->place, ncars);
    text(pix, 21, 0, s, 15, 1);
    fmt_time(t, state == ST_COUNT ? 0 : race_frames - lap_start);
    text(pix, 2, 1, t, 15, 1);
    if (best_lap) {
        fmt_time(t, best_lap);
        snprintf(s, sizeof s, "BEST %s", t);
        text(pix, 11, 1, s, 7, 1);
    }
    snprintf(s, sizeof s, "%3d %d", (int)car_kmh(p), p->gear);
    text(pix, 24, 1, s, 15, 1);
}

// the start lights: three reds come on with the beeps, then the green one
// for a moment after the start, the reds out
static void lights(uint8_t *pix, bool go_now) {
    const int f = state_frames;
    panel(pix, 10, 3, 12, 3, 1);
    for (int i = 0; i < 4; i++) {
        const bool on = go_now ? i == 3 : i < 3 && f >= 60 * (i + 1);
        const uint8_t col = on ? (i < 3 ? 8 : 3) : 14;
        const int cx = 92 + 24 * i, cy = 36;
        const poly_v o[8] = {{(cx - 3) * 16, (cy - 7) * 16}, {(cx + 3) * 16, (cy - 7) * 16}, {(cx + 7) * 16, (cy - 3) * 16},
                             {(cx + 7) * 16, (cy + 3) * 16}, {(cx + 3) * 16, (cy + 7) * 16}, {(cx - 3) * 16, (cy + 7) * 16},
                             {(cx - 7) * 16, (cy + 3) * 16}, {(cx - 7) * 16, (cy - 3) * 16}};
        poly_fill(&pc, o, 8, col);
    }
}

static void message(uint8_t *pix) {
    // not driving: the pause and TIME OVER in the middle
    if (paused) {
        panel(pix, 10, 9, 12, 3, 1);
        text2(pix, 11, 9, "PAUSE", 15, 1);
        text(pix, 11, 11, "# TO GO ON", 14, 1);
        return;
    }
    if (state == ST_TIMEOVER) {
        panel(pix, 6, 9, 20, 2, 1);
        text2(pix, 7, 9, "TIME OVER", 9, 1);
        return;
    }
    // driving: one line at the bottom, on the last row of cells
    const char *line = 0;
    uint8_t col = 15;
    if (wrong_frames > 45) {
        line = "WRONG WAY";
        col = 9;
    } else if (msg_frames > 0) {
        line = msg[0];
        col = msg_colour;
    }
    if (!line) return;
    const int w = (int)strlen(line), c0 = 16 - (w + 2) / 2;
    panel(pix, c0, 23, w + 2, 1, 1);
    text(pix, c0 + 1, 23, line, col, 1);
}

static void draw_race(uint8_t *pix) {
    poly_init(&pc, pix);
    pc.y0 = HUD_ROWS;
    draw_world(&pc, &cam, &cars[0]);
    hud(pix);
    if (state == ST_COUNT) lights(pix, false);
    else if (state == ST_RACE && race_frames < 50 && laps_done == 0) lights(pix, true);
#ifndef NO_NOTICES
    message(pix);
#endif
}

static void draw_title(uint8_t *pix) {
    poly_init(&pc, pix);
    poly_clear(&pc, 4);
    poly_rect(&pc, 0, 120, 256, 72, 12);
    fx3_cam fc;
    fx3_cam_set(&fc, (fx3_v){0, 2 * M + M / 2, -9 * M}, 0, (int16_t)FX3_DEG(14), 128 * 16, 104 * 16, 170, M / 2);
    const poly_v disc[4] = {{40 * 16, 140 * 16}, {216 * 16, 140 * 16}, {236 * 16, 170 * 16}, {20 * 16, 170 * 16}};
    poly_fill(&pc, disc, 4, 14);
    draw_car_model(&pc, &fc, (fx3_v){0, 0, 0}, (uint16_t)(frame * 180), 8, 15, 1);
    panel(pix, 3, 2, 26, 3, 4);
    text2(pix, 4, 2, "POLYGON PRIX", 11, 4);
    if ((frame / 32) & 1) text(pix, 10, 21, "PUSH  FIRE", 15, 12);
}

static void draw_course_page(uint8_t *pix) {
    poly_init(&pc, pix);
    poly_clear(&pc, 1);
    text2(pix, 4, 1, "COURSE", 11, 1);
    static const char *const level[3] = {"BEGINNER", "INTERMEDIATE", "EXPERT"};
    for (int i = 0; i < course_count(); i++) {
        const bool sel = i == menu_sel;
        text(pix, 3, 6 + i * 4, level[i], (uint8_t)(sel ? 11 : 14), 1);
        text(pix, 4, 7 + i * 4, course_info(i)->name, (uint8_t)(sel ? 15 : 14), 1);
        if (sel) text(pix, 2, 6 + i * 4, "*", 11, 1);
    }
    // the picked course from above (course_build() has it)
    panel(pix, 18, 6, 12, 12, 12);
    draw_course_map(&pc, 18 * 8, 6 * 8, 96, 96, 15);
    char s[24];
    const int hm = (int)((course.len / M + 50) / 100);       // (to the nearest 100 m)
    snprintf(s, sizeof s, "%d.%d KM %d LAPS", hm / 10, hm % 10, course.info->laps);
    text(pix, 17, 19, s, 15, 1);
    text(pix, 3, 22, "UP DOWN  FIRE TO PICK", 14, 1);
}

static void draw_gear_page(uint8_t *pix) {
    poly_init(&pc, pix);
    poly_clear(&pc, 1);
    text2(pix, 4, 1, "GEARS", 11, 1);
    text(pix, 4, 7, "AUTOMATIC", (uint8_t)(!manual ? 11 : 14), 1);
    text(pix, 4, 11, "MANUAL", (uint8_t)(manual ? 11 : 14), 1);
    text(pix, 2, !manual ? 7 : 11, "*", 11, 1);
    text(pix, 5, 12, "STICK UP AND DOWN SHIFT", 14, 1);
    text(pix, 5, 13, "(PAD: L AND R)", 14, 1);
    text(pix, 3, 18, "KEYS 1-4 CHANGE THE VIEW", 14, 1);
    text(pix, 3, 19, "# PAUSES", 14, 1);
    text(pix, 3, 22, "UP DOWN  FIRE TO RACE", 14, 1);
}

static void draw_results(uint8_t *pix) {
    poly_init(&pc, pix);
    poly_clear(&pc, 1);
    text2(pix, 6, 1, cars[0].finished ? "RESULTS" : "TIME OVER", 11, 1);
    char s[40], t[16];
    for (int place = 1; place <= ncars; place++)
        for (int i = 0; i < ncars; i++) {
            const car_t *c = &cars[i];
            if (c->place != place) continue;
            if (c->finished) fmt_time(t, c->finish_frames);
            else snprintf(t, sizeof t, "--'--.--");
            if (i == 0) snprintf(s, sizeof s, "%2d  YOU     %s", place, t);
            else snprintf(s, sizeof s, "%2d  CAR %-2d  %s", place, c->number, t);
            text(pix, 4, 3 + place, s, (uint8_t)(i == 0 ? 11 : 15), 1);
        }
    for (int k = 0; k < laps_done && k < 5; k++) {
        fmt_time(t, lap_times[k]);
        snprintf(s, sizeof s, "LAP %d  %s", k + 1, t);
        text(pix, 8, 16 + k, s, (uint8_t)(lap_times[k] == best_lap ? 7 : 14), 1);
    }
    if ((frame / 32) & 1) text(pix, 10, 22, "PUSH  FIRE", 15, 1);
}

static void draw(uint8_t *pix) {
    switch (state) {
    case ST_TITLE: draw_title(pix); break;
    case ST_COURSE: draw_course_page(pix); break;
    case ST_GEARBOX: draw_gear_page(pix); break;
    case ST_RESULTS: draw_results(pix); break;
    default: draw_race(pix); break;
    }
}

// ---- a frame -----------------------------------------------------------------------------
static void step(const events_t *e) {
    const bool fire = e->pressed & (K_FIRE_L | K_FIRE_R);
    switch (state) {
    case ST_TITLE:
        if (fire) { sound_jingle(JINGLE_PICK); menu_sel = course_no; go(ST_COURSE); }
        break;
    case ST_COURSE:
        if (e->pressed & K_UP && menu_sel > 0) { menu_sel--; course_build(menu_sel); sound_jingle(JINGLE_MOVE); }
        if (e->pressed & K_DOWN && menu_sel < course_count() - 1) { menu_sel++; course_build(menu_sel); sound_jingle(JINGLE_MOVE); }
        if (fire) { course_no = menu_sel; sound_jingle(JINGLE_PICK); go(ST_GEARBOX); }
        break;
    case ST_GEARBOX:
        if (e->pressed & (K_UP | K_DOWN | K_LEFT | K_RIGHT)) { manual = !manual; sound_jingle(JINGLE_MOVE); }
        if (fire) {
            race_start(true);
#ifdef RACER_DEMO
            autopilot = true;                   // tests and clips: the car drives itself
#endif
        }
        break;
    case ST_COUNT:
    case ST_RACE:
    case ST_FINISHED:
    case ST_TIMEOVER:
        if (e->key >= 1 && e->key <= 4) cam.view = e->key - 1;
        if (e->view_next) cam.view = (cam.view + 1) % VIEWS;
        if (e->pause && (state == ST_RACE || state == ST_COUNT)) paused = !paused;
        if (paused) return;
        race_step(e);
        if (state == ST_FINISHED && state_frames > 300) { cars_order(); go(ST_RESULTS); }
        if (state == ST_TIMEOVER && state_frames > 240) { cars_order(); go(ST_RESULTS); }
        break;
    case ST_RESULTS:
        if (fire && state_frames > 60) go(ST_TITLE);
        break;
    }
    state_frames++;
    if (msg_frames > 0) msg_frames--;
}

static const car_t *nearest_rival(void) {
    const car_t *best = 0;
    int32_t bd = 0x7FFFFFFF;
    for (int i = 1; i < ncars; i++) {
        const int32_t d = s_diff(cars[i].s, cars[0].s);
        const int32_t a = d < 0 ? -d : d;
        if (a < bd) { bd = a; best = &cars[i]; }
    }
    return bd < 60 * M ? best : 0;
}

static void shown(void) {
    // the picture drawn at drawn_at is on the TV from this list's frame on
    const uint32_t gap = frame - last_shown;
    if (last_shown && gap > PIC_FRAMES) game_stats.slips++;
    last_shown = frame;
    game_stats.latency_frames_sum += frame + 1 - sent_at;
    game_stats.latency_count++;
}

void game_frame(const inputs_t *in, int steps, uint8_t *list, size_t *len) {
    events_t e;
    controls(in, &e);
    for (int i = 0; i < steps; i++) {
        step(&e);
        if (i == 0) { e.pressed = 0; e.key = -1; e.view_next = e.pause = false; e.drive.shift_up = e.drive.shift_down = false; }
        frame++;
    }
    game_stats.frames++;
    const bool racing = state == ST_COUNT || state == ST_RACE || state == ST_FINISHED || state == ST_TIMEOVER;
#ifdef RACER_ENGINE_TEST
    // the engine alone, for a recording: 3 s at idle, in the middle of the
    // revs and high, then runs up through them
    (void)racing;
    static car_t probe;
    const uint32_t t = game_stats.frames;
    probe.rpm = t < 180 ? 2600 : t < 360 ? 7000 : t < 540 ? 12000 : 2600 + (int32_t)((t - 540) % 240) * 40;
    probe.surface = 0;
    sound_step(&probe, 0, true);
#else
    sound_step(racing ? &cars[0] : 0, racing ? nearest_rival() : 0, racing && !paused);
#endif
    size_t n = 0;
    uint32_t cost = START_T;
    // a steady rate: a picture goes on the TV PIC_FRAMES lists after the
    // one it was drawn in (two lists to write it in), or later if its
    // writes take longer, never sooner, and the next is drawn then. So
    // pictures come PIC_FRAMES apart, now and then one more, never less.
    g2.hold = (int32_t)(frame - drawn_at) < PIC_FRAMES;
    if (g2.state == G2_FLIP && g2buf_vblank(&g2, list, &n, &cost, VB_LIMIT)) shown();
    if (g2buf_idle(&g2) && (int32_t)(frame - next_pic) >= 0) {
        draw(canvas[cur]);
        g2buf_picture(&g2, canvas[cur], canvas[cur ^ 1]);
        cur ^= 1;
        next_pic = frame + PIC_FRAMES;
        drawn_at = frame;
        sent_at = frame;
        game_stats.pictures++;
        game_stats.bytes += g2.now.bytes;
        if (game_stats.pictures > 3 && g2.now.bytes > game_stats.bytes_max) game_stats.bytes_max = g2.now.bytes;   // (not the first, all new)
        game_stats.overflow += g2.now.overflow;
        g2.hold = true;
    }
    if (g2buf_vblank(&g2, list, &n, &cost, VB_LIMIT)) shown();
    list[n++] = 0;
    cost += G2_END_T;
    list[n++] = 2;
    const int k = sound_regs_out(list + n + 1);
    list[n++] = (uint8_t)k;
    n += (size_t)k;
    cost += G2_PSG_T(k);
    g2buf_active(&g2, list, &n, &cost, LIST_LIMIT);
    list[n++] = 0;
    *len = n;
#ifdef RACER_DEMO
    if (game_stats.frames % 600 == 0) {
        const car_t *p = &cars[0];
        printf("racer: frame %u state %d lap %d/%d place %d time %d s, %u pictures %u slips, %u bytes a picture, "
               "overflow %u, latency %u.%02u frames; car s %d d %d v %d kmh surface %d\n",
               (unsigned)game_stats.frames, state, laps_done, course.info->laps, p->place, (int)(time_left / HZ),
               (unsigned)game_stats.pictures, (unsigned)game_stats.slips,
               (unsigned)(game_stats.bytes / (game_stats.pictures ? game_stats.pictures : 1)), (unsigned)game_stats.overflow,
               (unsigned)(game_stats.latency_frames_sum / (game_stats.latency_count ? game_stats.latency_count : 1)),
               (unsigned)(game_stats.latency_frames_sum * 100 / (game_stats.latency_count ? game_stats.latency_count : 1) % 100),
               (int)(p->s / M), (int)(p->d / M), (int)car_kmh(p), p->surface);
    }
#endif
}

#ifdef RACER_DEMO
// tests: the canvas just drawn and the encoder
void racer_peek(const uint8_t **cv, const g2buf_t **g) {
    *cv = canvas[cur ^ 1];
    *g = &g2;
}
#endif
