#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "rtc_pcf85063.h"

#define HOLOCORE_NUM_PARTICLES 64
#define HOLOCORE_NUM_RIPPLES   3

typedef struct {
    float mic_energy;     /* 0.0..1.0 ambient loudness */
    float mic_bass;       /* 0.0..1.0 low-freq beat envelope */
    float mic_pan;        /* -1.0 (left) .. +1.0 (right) dual-mic balance */
    float mic_pulse;      /* 0.0..1.0 clap / snap transient */
    float imu_ax;         /* high-pass lateral X impulse (g) */
    float imu_ay;         /* high-pass lateral Y impulse (g) */
    float imu_az;         /* high-pass vertical Z impulse (g) */
    uint8_t theme_id;     /* 0=Cyan, 1=Amber, 2=Violet, 3=White */
    const rtc_time_t *rtc;
    /* Optional Webhook Signal Beacon override */
    bool signal_active;
    uint16_t signal_color;
    const char *signal_label;
} holocore_input_t;

typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float base_r;
    float theta;
    float phi;
    float omega;
    float size;
    uint8_t tint; /* 0=primary, 1=secondary, 2=white */
} holocore_particle_t;

typedef struct {
    bool active;
    float r;
    float alpha;
    float ox, oy;
    uint16_t color;
} holocore_ripple_t;

typedef struct {
    bool initialized;
    float cx, cy;       /* spring-damped core center offset from (240, 240) */
    float cvx, cvy;
    float core_r;       /* breathing + bass-reactive core radius */
    float calm_alpha;   /* 0..1 fades clock slightly when burst is intense */
    float prev_pulse;
    holocore_particle_t p[HOLOCORE_NUM_PARTICLES];
    holocore_ripple_t rip[HOLOCORE_NUM_RIPPLES];
} holocore_state_t;

void holocore_init(holocore_state_t *st);
void holocore_trigger_ripple(holocore_state_t *st, uint16_t color);
void holocore_step_and_render(holocore_state_t *st, uint16_t *fb,
                              float dt_sec, float t_sec,
                              const holocore_input_t *in);
