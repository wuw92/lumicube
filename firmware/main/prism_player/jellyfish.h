#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "rtc_pcf85063.h"

#define JELLY_NUM_TENTACLES 10
#define JELLY_NUM_ARMS      4
#define JELLY_CHAIN_LEN     16
#define JELLY_NUM_SPORES    32

typedef struct {
    float x[JELLY_CHAIN_LEN];
    float y[JELLY_CHAIN_LEN];
    float px[JELLY_CHAIN_LEN];
    float py[JELLY_CHAIN_LEN];
    float seg_len;
    float anchor_u;   /* -1..+1 across bell rim */
    float depth_z;    /* -1 (back) .. +1 (front) */
    float phase_off;
    uint8_t style;    /* 0=cyan, 1=violet, 2=ice-white */
} jelly_chain_t;

typedef struct {
    float x, y, vx, vy;
    float life, max_life;
    float size;
    uint8_t tint; /* 0=cyan, 1=magenta, 2=white */
} jelly_spore_t;

typedef struct {
    bool initialized;
    float bx, by;       /* bell center */
    float vx, vy;       /* swim velocity */
    float angle;        /* heading tilt radians (0 = upright) */
    float phase;        /* propulsion bell contraction phase */
    float startle;      /* 0..1 escape burst energy */
    float curiosity;    /* 0..1 acoustic interest */
    float wander_t;     /* slow autonomous wander clock */
    float peek_timer;   /* occasional edge-drift mystery timer */
    uint8_t palette_id; /* 0=Abyssal Cyan-Orchid, 1=Golden Aurelia, 2=Sakura Coral */
    jelly_chain_t tent[JELLY_NUM_TENTACLES];
    jelly_chain_t arm[JELLY_NUM_ARMS];
    jelly_spore_t spore[JELLY_NUM_SPORES];
} jellyfish_state_t;

typedef struct {
    float mic_energy;
    float mic_bass;
    float mic_pan;
    float mic_pulse;
    float mic_blow;
    bool  tap_trigger;
    uint8_t palette_id;
    const rtc_time_t *rtc;
} jellyfish_input_t;

void jellyfish_init(jellyfish_state_t *st);
void jellyfish_startle(jellyfish_state_t *st);
void jellyfish_step_and_render(jellyfish_state_t *st, uint16_t *fb,
                               float dt_sec, float t_sec,
                               const jellyfish_input_t *in);
