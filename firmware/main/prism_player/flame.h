#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "rtc_pcf85063.h"

#define FLAME_GRID_W       64
#define FLAME_GRID_H       72
#define FLAME_NUM_RIBBONS  5
#define FLAME_RIBBON_SEGS  36
#define FLAME_NUM_SPARK    28

typedef enum {
    FLAME_STATE_BURNING = 0,
    FLAME_STATE_EXTINGUISHED = 1,
} flame_mode_t;

typedef struct {
    float height, phase, drift;
    float x, y, z, trail_x, trail_y;
    float radius_off, speed_mul;
} flame_spark_t;

typedef struct {
    bool initialized;
    flame_mode_t mode;
    uint8_t chem_id;      /* 0=Amber Fire, 1=Spirit Cyan, 2=Amethyst Flame */
    float wind_x;         /* smoothed horizontal wind force */
    float wind_z;         /* subtle depth-axis swirl bias */
    float vortex_spin;    /* smoothed angular spin multiplier (>= 1.0 in draft) */
    float spin_phase;     /* accumulated 3D vortex rotation in turns */
    float ember_glow;     /* 0..1 glowing molten ember orb after extinguish */
    float ignite_flash;   /* 0..1 converging 3D spark re-ignition sequence */
    float flare;          /* 0..1 draft spark-shear burst intensity */
    float smoke_rise;     /* 0..1 rising progression of 3D smoke ribbons after blow-out */
    float night_calm;     /* 0..1 late-night gentle calm factor */
    float density[2][FLAME_GRID_W * FLAME_GRID_H]; /* sheer atmospheric heat/smoke veil */
    int active;
    flame_spark_t sp[FLAME_NUM_SPARK];
    float wave[256];
    uint16_t lut[4][256];        /* three sheer flame veil palettes and silver smoke */
    uint16_t rib_front[3][256];  /* front-hemisphere 3D helical plasma ribbon LUTs */
    uint16_t rib_back[3][256];   /* back-hemisphere deep atmospheric ribbon LUTs */
    uint16_t ring_lut[3][256];   /* floating 3D oxidation cradle ring LUTs */
    uint16_t smoke_front[256];   /* front 3D spiraling silver-blue smoke LUT */
    uint16_t smoke_back[256];    /* back 3D receding slate-blue smoke LUT */
    uint8_t  rib_cov[480 * 480]; /* PSRAM max-envelope scratch (zero segment beads!) */
} flame_state_t;

typedef struct {
    float mic_blow;     /* 0.0..1.0 sustained wind/blow intensity */
    float mic_energy;   /* subtle flicker response to room sound */
    float mic_pan;      /* wind direction bias */
    bool  tap_trigger;  /* desk tap re-ignites when extinguished */
    uint8_t chem_id;    /* 0..2 */
    const rtc_time_t *rtc;
} flame_input_t;

void flame_init(flame_state_t *st);
void flame_ignite(flame_state_t *st);
void flame_extinguish(flame_state_t *st);
void flame_step_and_render(flame_state_t *st, uint16_t *fb,
                           float dt_sec, float t_sec,
                           const flame_input_t *in);
