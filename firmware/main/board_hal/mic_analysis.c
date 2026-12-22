#include "mic_analysis.h"
#include <math.h>

static float unit(float v) {
    return fminf(1, fmaxf(0, v));
}

/* Fan hum and voiced chatter can carry hiss too. Average down to 4 kHz to
 * expose repeating waveforms at 125-333 Hz under the broadband noise. */
static bool periodic(const int16_t *channel, int frames, float dc) {
    float mono[64];
    int n = frames < 256 ? frames / 4 : 64;
    for (int i = 0; i < n; ++i) {
        const int16_t *p = channel + 8 * i;
        mono[i] = (p[0] + p[2] + p[4] + p[6]) * 0.25f - dc;
    }
    for (int lag = 12; lag <= n / 2; ++lag) {
        float cross = 0, energy = 0;
        for (int i = lag; i < n; ++i) {
            float a = mono[i], b = mono[i - lag];
            cross += a * b;
            energy += a * a + b * b;
        }
        if (2 * cross > 0.60f * energy) return true;
    }
    return false;
}

audio_mic_state_t mic_analyze(mic_analysis_t *d, const int16_t *pcm, int frames) {
    float power[2] = {0}, bass[2] = {0}, high[2] = {0};
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            float sample = pcm[2 * i + c];
            d->dc[c] += 0.006f * (sample - d->dc[c]);
            float x = sample - d->dc[c];
            /* ~260 Hz low band for beat envelope; first-difference isolates >2 kHz breath turbulence. */
            d->low[c] += 0.10f * (x - d->low[c]);
            d->bass[c] += 0.10f * (d->low[c] - d->bass[c]);
            float h = x - d->mid[c];
            d->mid[c] = x;
            power[c] += x * x;
            bass[c] += d->bass[c] * d->bass[c];
            high[c] += h * h;
        }
    }
    /* Wind can hit one port or arrive out of phase. Never sum the PCM channels. */
    int c = power[1] > power[0];
    float left = sqrtf(power[0] / frames), right = sqrtf(power[1] / frames);
    float rms = c ? right : left;
    float low = sqrtf(bass[c] / frames);
    float hiss = sqrtf(high[c] / frames);
    float adapt = rms < d->floor_rms * 1.4f ? 0.025f : 0.001f;
    d->floor_rms = fmaxf(32, d->floor_rms + (rms - d->floor_rms) * adapt);
    float above = unit((rms - d->floor_rms * 1.2f) / 1150);
    audio_mic_state_t *s = &d->state;
    s->peak_pulse = above > s->energy + 0.35f && above > 0.55f ? 1 : s->peak_pulse * 0.86f;
    s->energy += 0.28f * (above - s->energy);
    s->bass += 0.25f * (unit((low - d->floor_rms * 0.6f) / 800) - s->bass);
    float pan = above > 0.08f ? (right - left) * 2.4f / (left + right) : 0;
    s->pan += 0.2f * (fminf(1, fmaxf(-1, pan)) - s->pan);

    /* The ADC high-pass can strip bass from airy breath; close puffs can be mostly bass. */
    bool bass_rich = low > rms * 0.30f;
    bool airy = hiss > rms * 0.21f && hiss > 55.0f;
    bool buffet = bass_rich && hiss > rms * 0.14f && hiss > 45.0f;
    bool draft = (airy || buffet) && rms > fmaxf(150.0f, d->floor_rms * 2.0f);
    if (draft && bass_rich && periodic(pcm + c, frames, d->dc[c])) draft = false;
    bool sustained = draft && rms > fmaxf(230.0f, d->floor_rms * 2.8f);
    /* At 16 kHz, reach 0.70 in ~250 ms (down to ~170 ms for strong blows). */
    float boost = 1.0f + 0.5f * unit((rms - 400.0f) / 600.0f);
    float rate = sustained ? boost / 5800.0f : -1.0f / 6400.0f;
    d->sustained_wind = unit(d->sustained_wind + frames * rate);
    float bend = draft ? 0.42f * unit(rms / 340.0f) : 0.0f;
    s->blow = fmaxf(bend, d->sustained_wind);
    return *s;
}
