#include "mic_analysis.h"
#include <math.h>

static float unit(float v) {
    return fminf(1, fmaxf(0, v));
}

audio_mic_state_t mic_analyze(mic_analysis_t *d, const int16_t *pcm, int frames) {
    float power[2] = {0}, bass[2] = {0}, high[2] = {0};
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            float sample = *pcm++;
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

    /*
     * First-difference hiss/rms cleanly separates unvoiced breath turbulence
     * (both direct buffeting ~0.30 and airy breath hiss ~1.0-1.4, surviving the
     * ES7210 hardware HPF) from voiced tonal speech (~0.10-0.14).
     */
    bool wind = rms > fmaxf(140.0f, d->floor_rms * 2.2f) &&
                hiss > rms * 0.24f && hiss > 36.0f;
    /* ~210 ms of sustained breath reaches 1.0 (extinguishes at 0.70 ~150 ms). */
    s->blow = unit(s->blow + frames * (wind ? 1.0f / 3400.0f : -1.0f / 5200.0f));
    return *s;
}
