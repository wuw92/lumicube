#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "rtc_pcf85063.h"

#define FLAME_GRID_W    84
#define FLAME_GRID_H    96
#define FLAME_NUM_SPARK 28

typedef enum {
    FLAME_STATE_BURNING = 0,
    FLAME_STATE_EXTINGUISHED = 1,
} flame_mode_t;

typedef enum {
    WISP_CALM, WISP_CURIOUS, WISP_DODGING, WISP_SLEEPY, WISP_IGNITING,
} wisp_mood_t;

typedef struct {
    float height, phase, drift;
    float x, y, z, trail_x, trail_y;
} flame_spark_t;

typedef struct {
    bool initialized;
    flame_mode_t mode;
    uint8_t chem_id;     /* 0=Amber Fire, 1=Spirit Cyan, 2=Amethyst Flame */
    float wind_x;        /* smoothed horizontal wind force */
    float ember_glow;    /* 0..1 dying ember pinpoint after extinguish */
    float ignite_flash;  /* 0..1 bright ignition bloom */
    wisp_mood_t mood;
    float gaze_x, gaze_y, breath_phase, blink_in, flare;
    uint32_t blink_seed;
    float density[2][FLAME_GRID_W * FLAME_GRID_H]; /* heat becomes smoke on blow-out */
    int active;
    flame_spark_t sp[FLAME_NUM_SPARK];
    float wave[256];
    uint16_t lut[4][256]; /* three flame palettes and silver smoke */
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
