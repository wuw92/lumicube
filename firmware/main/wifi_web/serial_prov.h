#pragma once

#include "settings_nvs.h"

typedef struct {
    void (*on_settings_changed)(void);
} serial_prov_hooks_t;

/* Starts USB-Serial-JTAG listener supporting:
 * 1) Improv Wi-Fi over Serial v1 (native esp-web-tools post-flash Wi-Fi setup)
 * 2) LUMI_GET / LUMI_SET {...} JSON config commands (Web Installer config panel)
 */
void serial_prov_start(lumi_settings_t *settings, const serial_prov_hooks_t *hooks);
