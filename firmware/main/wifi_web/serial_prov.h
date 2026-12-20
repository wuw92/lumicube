#pragma once

typedef struct {
    void (*on_settings_changed)(void);
} serial_prov_hooks_t;

/* Improv Wi-Fi over Serial v1 (esp-web-tools post-flash setup). */
void serial_prov_start(const serial_prov_hooks_t *hooks);
