// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// game.h -- what the parts of the game share. Everything is fixed point,
// so a race runs the same on the cart and on the computer:
//
//   distances   1/256 m (M = 256), 32 bits
//   speeds      1/256 m a second
//   angles      lib/fix3d's 16 bits a turn; a car's heading keeps 16 more
//               bits below them (uint32, a turn is 2^32)
//   the world   x east, y up, z north; a heading of 0 is north, and it
//               turns right (east is 90 degrees)
//
// The game runs at 60 steps a second, one a TV frame.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fix3d/fix3d.h"
#include "poly/poly.h"

#define M 256                                   // a metre
#define KMH(v) ((int32_t)((v) * 256 * 1000 / 3600))     // km/h as a speed
#define HZ 60

// ---- the courses (track.c) --------------------------------------------------------------
#define SEG_LEN (4 * M)                         // the road is a point every 4 m
#define SEG_MAX 768                             // 3 km at most

typedef struct {
    int32_t x, y, z;                            // the centre of the road
    uint16_t head;                              // its heading to the next point
    int16_t curve;                              // the turn to the next point (angle units), smoothed
    uint8_t half;                               // half the road's width, 1/8 m
    uint8_t flags;                              // SEG_*
    int8_t line;                                // the racing line, 1/8 m right of the centre
    uint8_t vmax;                               // the fastest a rival takes it, m/s
    uint8_t clear_l, clear_r;                   // metres of ground beside it before another part of the road
} seg_t;

enum {
    SEG_KERB_L = 1, SEG_KERB_R = 2,             // kerbs and sand on that side
    SEG_CHECK = 4,                              // a checkpoint
    SEG_START = 8,                              // the start and finish line
    SEG_WATER_R = 16,                           // water past the barrier on the right
    SEG_BACK = 32,                              // an earlier part of the road is in sight from here
};

typedef struct {
    uint16_t seg;                               // beside this point
    int8_t side;                                // metres right of the centre (- left)
    uint8_t kind;                               // OBJ_*
} obj_t;

enum {
    OBJ_TREE, OBJ_PINE, OBJ_HOUSE, OBJ_STAND, OBJ_GANTRY, OBJ_ARROW_L, OBJ_ARROW_R, OBJ_TOWER, OBJ_TENT,
    OBJ_BLOCK, OBJ_FLATS, OBJ_SHED, OBJ_CRANE, OBJ_BEACON,     // Harbour City
    OBJ_ROCK, OBJ_CLIFF, OBJ_HUT, OBJ_FIR,                     // Summit Pass
    OBJ_KINDS
};

typedef struct {
    const char *name;
    int laps;
    int time0;                                  // seconds on the clock at the start
    int check_time[3];                          // seconds each checkpoint adds (the line is the last)
    uint8_t sky, ground, hills;                 // colours
    uint8_t caps;                               // the far peaks' snow, 0 for none
    bool skyline;                               // the far hills are towers
    uint8_t rival_a;                            // m/s/s the rivals corner at: the harder the course, the more
} course_info_t;

typedef struct {
    const course_info_t *info;
    int n;                                      // points
    int32_t len;                                // the lap, 1/256 m
    seg_t seg[SEG_MAX];
    int nobj;
    obj_t obj[320];
    uint16_t obj_first[SEG_MAX + 1];            // obj[] in seg order: the first at or after each point
    int ncheck;
    uint16_t check[4];                          // the checkpoints' points, in order
} course_t;

// the course raced (and shown): one of the three, each built once, the
// first time it's asked for (game_init() asks for all three, so the
// pages and the race start never wait for a build)
extern course_t *course_p;
#define course (*course_p)
void course_build(int which);
int course_count(void);
const course_info_t *course_info(int which);

// the point at or before s, and where s is: x, y, z and the road's heading
int seg_at(int32_t s);
void track_pos(int32_t s, int32_t d, fx3_v *p, uint16_t *head);
static inline int32_t s_wrap(int32_t s) {
    while (s < 0) s += course.len;
    while (s >= course.len) s -= course.len;
    return s;
}
// b - a, the short way round the lap
static inline int32_t s_diff(int32_t b, int32_t a) {
    int32_t d = b - a;
    if (d > course.len / 2) d -= course.len;
    if (d < -course.len / 2) d += course.len;
    return d;
}
#define HALF(sg) ((int32_t)(sg)->half * (M / 8))
// the rivals' pace: how hard they corner and brake (m/s/s), for the speed
// table (seg_t's vmax)
#ifndef RIVAL_A
#define RIVAL_A 30
#endif
#ifndef RIVAL_BRAKE
#define RIVAL_BRAKE 12
#endif
#define RUNOFF (9 * M)                          // from the road's edge to the barrier
#define KERB (1 * M + M / 4)

// ---- the cars (car.c) -------------------------------------------------------------------
#define CARS_MAX 12
#define GEARS 6

typedef struct {
    // where
    int32_t x, z, y;                            // 1/256 m
    uint32_t head;                              // where it points
    uint32_t vdir;                              // where it goes (a slide: the two differ)
    int32_t v;                                  // speed, 1/256 m/s
    int32_t s, d;                               // along the lap and right of the centre
    int seg;                                    // the road point at or before it
    // the race
    int lap;                                    // laps done
    int32_t progress;                           // lap * len + s, for the order
    int32_t best_s;                             // the furthest it has got this lap (a lap counts once)
    int next_check;
    int place;
    bool finished;
    uint32_t finish_frames;
    // the driver
    int16_t steer;                              // Q15, + right
    uint8_t gear;                               // 1..GEARS
    int32_t rpm;
    uint8_t surface;                            // 0 road, 1 kerb, 2 sand, 3 grass
    int16_t spin;                               // frames of a spin left
    int16_t spin_rate;
    uint8_t slide;                              // how hard the tyres slide, 0-255 (the skid's sound)
    uint8_t hit;                                // a hit this step: how hard, 0-255
    bool draft;                                 // in another car's slipstream
    // a rival
    bool ai;
    uint8_t colour, trim;
    uint16_t skill;                             // Q12 of the course's speed
    int32_t want_d;                             // where it's steering to across the road
    uint8_t number;
} car_t;

typedef struct {
    int16_t steer;                              // Q15 -32767 (full left) .. 32767
    bool steer_abs;                             // steer is where the wheel is (a stick, a wheel), not a ramp's target
    uint8_t throttle, brake;                    // 0-255
    bool shift_up, shift_down;                  // pressed this step
} drive_t;

extern car_t cars[CARS_MAX];
extern int ncars;
void cars_grid(int rivals);
void car_drive(car_t *c, const drive_t *in, bool manual);
void car_ai(car_t *c, const car_t *player);
void cars_touch(void);                          // bumps between cars
void cars_order(void);
void car_autopilot(const car_t *c, drive_t *out);     // the attract mode's driver, and the bench's
int32_t car_kmh(const car_t *c);

// ---- the picture (draw.c) ---------------------------------------------------------------
enum { VIEW_COCKPIT, VIEW_LOW, VIEW_HIGH, VIEW_FAR, VIEWS };

typedef struct {
    int view;
    uint32_t yaw;                               // smoothed, 2^32 a turn
    int32_t y;                                  // smoothed height
    bool set;
} camera_t;

void camera_follow(camera_t *cam, const car_t *c, bool jump);
void draw_world(poly_canvas *pc, const camera_t *cam, const car_t *player);
void draw_car_model(poly_canvas *pc, const fx3_cam *fc, fx3_v at, uint16_t yaw, uint8_t colour, uint8_t trim,
                    int detail);
void draw_course_map(poly_canvas *pc, int x, int y, int w, int h, uint8_t colour);

// ---- text and panels (hud.c) ------------------------------------------------------------
#define HUD_ROWS 16
void text(uint8_t *pix, int col, int row, const char *s, uint8_t fg, uint8_t bg);      // 8x8, on the 8-pixel grid
void text2(uint8_t *pix, int col, int row, const char *s, uint8_t fg, uint8_t bg);     // 16x16
void panel(uint8_t *pix, int col, int row, int cols, int rows, uint8_t colour);
void fmt_time(char *out, uint32_t frames);     // 1'23.45

// ---- the sound (sound.c) ----------------------------------------------------------------
enum { JINGLE_NONE, JINGLE_COUNT, JINGLE_GO, JINGLE_CHECK, JINGLE_LAP, JINGLE_FINAL, JINGLE_FINISH, JINGLE_OVER,
       JINGLE_MOVE, JINGLE_PICK };
void sound_jingle(int which);
void sound_step(const car_t *player, const car_t *near, bool engines);
int sound_regs_out(uint8_t *out);           // up to 11 bytes for the list's sound command

// ---- the game (game.c): the console's controls in, a list out ---------------------------
// the controller's bits and keys, as cvinput.h has them
enum { K_UP = 1, K_RIGHT = 2, K_DOWN = 4, K_LEFT = 8, K_FIRE_L = 16, K_FIRE_R = 32 };
enum { KEY_STAR = 10, KEY_HASH = 11 };
typedef struct {
    uint8_t held;                               // CVIN_* of controller 1 and pad 1's buttons as its stick and fires
    int8_t key;                                 // the keypad key held, -1 none
    uint8_t held2;                              // controller 2 (the Driving Module's gears), CVIN_*
    int8_t key2;
    int16_t spin;                               // a spinner's move this frame (Super Action Controller, Driving Module, Roller Controller)
    bool spinner;                               // one is plugged in (it has moved)
    bool stick_abs;                             // an analog stick steers
    int16_t stick_x, stick_y;                   // -32767 .. 32767, y up
    bool pedals;                                // analog triggers
    uint8_t throttle, brake;                    // 0-255
    bool shift_up, shift_down, view_next, pause;    // a USB pad's buttons, held
} inputs_t;

typedef struct {
    uint32_t frames, pictures, slips, bytes, overflow;
    uint32_t latency_frames_sum, latency_count;
    uint32_t bytes_max;                         // the most bytes one picture needed, after the first few
} game_stats_t;
extern game_stats_t game_stats;

void game_init(void);
// a TV frame: the game's steps (one, more if frames were missed), a
// picture when one is due, and the list for the next frame
void game_frame(const inputs_t *in, int steps, uint8_t *list, size_t *len);
// for the bench and tests: start a race at once, on a course, with a view
void game_quick_race(int course_no, int view, bool autopilot);
