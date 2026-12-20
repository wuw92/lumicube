#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FLAME_GRID_W    120
#define FLAME_GRID_H    124
#define FLAME_NUM_SPARK 28

typedef enum {
    FLAME_STATE_BURNING = 0,
    FLAME_STATE_EXTINGUISHED = 1,
} flame_mode_t;

typedef struct {
    float x, y, vx, vy;
    float life, max_life;
    float size;
    bool  is_flint;
} flame_spark_t;

typedef struct {
    bool initialized;
    flame_mode_t mode;
    uint8_t chem_id;     /* 0=Amber Fire, 1=Spirit Cyan, 2=Amethyst Flame */
    float blow_hold_s;   /* sustained blow duration */
    float wind_x;        /* smoothed horizontal wind force */
    float ember_glow;    /* 0..1 dying ember pinpoint after extinguish */
    float ignite_flash;  /* 0..1 bright ignition bloom */
    float heat[FLAME_GRID_W * FLAME_GRID_H];
    float heat_tmp[FLAME_GRID_W * FLAME_GRID_H];
    float smoke[FLAME_GRID_W * FLAME_GRID_H];
    float smoke_tmp[FLAME_GRID_W * FLAME_GRID_H];
    flame_spark_t sp[FLAME_NUM_SPARK];
    uint16_t lut[3][256];
} flame_state_t;

typedef struct {
    float mic_blow;     /* 0.0..1.0 sustained wind/blow intensity */
    float mic_energy;   /* subtle flicker response to room sound */
    float mic_pan;      /* wind direction bias */
    bool  tap_trigger;  /* tap/snap re-ignites when extinguished */
    uint8_t chem_id;    /* 0..2 */
} flame_input_t;

void flame_init(flame_state_t *st);
void flame_ignite(flame_state_t *st);
void flame_extinguish(flame_state_t *st);
void flame_step_and_render(flame_state_t *st, uint16_t *fb,
                           float dt_sec, float t_sec,
                           const flame_input_t *in);
