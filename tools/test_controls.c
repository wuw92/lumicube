#include <assert.h>
#include <stdio.h>
#include "button_state.h"
#include "ondevice_ui.h"

static ondevice_ui_t ui;
static lumi_settings_t cfg = { .scene = LUMI_SCENE_CLOCK, .brightness = 224 };
static button_state_t keys[2];
static int64_t now;

static ondevice_ui_action_t press(int key, int ms) {
    button_event_t event = BTN_EV_NONE;
    for (int t = 0; t <= ms + 25; t += 5, now += 5000) {
        button_event_t e = button_sample(&keys[key], key, t < ms, now);
        if (e == BTN_EV_NONE) continue;
        assert(event == BTN_EV_NONE);
        assert(t == (ms >= (key ? 1500 : 800) ? (key ? 1500 : 800) : ms + 20));
        event = e;
    }
    assert(event != BTN_EV_NONE);
    return ondevice_ui_handle(&ui, &cfg, event, now);
}

int main(void) {
    const lumi_scene_t order[] = {
        LUMI_SCENE_JELLYFISH, LUMI_SCENE_FLAME, LUMI_SCENE_PLAYER, LUMI_SCENE_CLOCK,
    };
    for (int id = 0; id < 256; ++id) {
        assert(lumi_scene_valid(id) == (id == 0 || id == 1 || id == 5 || id == 6));
    }
    for (int i = 0; i < 100; ++i) {
        assert(press(0, 45) == UI_ACT_SCENE);
        assert(cfg.scene == order[i % 4]);
        if (i >= 50) assert(press(1, 45) == UI_ACT_PRIMARY);
    }
    assert(press(0, 795) == UI_ACT_SCENE);
    assert(press(1, 1495) == UI_ACT_PRIMARY);
    assert(press(1, 1500) == UI_ACT_WIFI);
    assert(press(0, 800) == UI_ACT_OPEN);
    for (int i = 0; i < 10; ++i) {
        assert(ui.settings_open && ui.row == i % 5);
        lumi_settings_t old = cfg;
        assert(press(1, 40) == (i % 5 == 4 ? UI_ACT_WIFI : UI_ACT_APPLY));
        assert((cfg.brightness != old.brightness) == (i % 5 == 0));
        assert((cfg.prism_mode != old.prism_mode) == (i % 5 == 1));
        assert((cfg.sfx_enabled != old.sfx_enabled) == (i % 5 == 2));
        assert((cfg.tap_enabled != old.tap_enabled) == (i % 5 == 3));
        assert(press(0, 40) == UI_ACT_MOVE);
    }
    assert(ui.row == 0 && cfg.scene == LUMI_SCENE_JELLYFISH);
    assert(press(0, 1100) == UI_ACT_CLOSE);
    assert(press(0, 800) == UI_ACT_OPEN);
    assert(ondevice_ui_handle(&ui, &cfg, BTN_EV_PWR_SHORT, now) == UI_ACT_CLOSE);
    assert(ondevice_ui_handle(&ui, &cfg, BTN_EV_PWR_SHORT, now) == UI_ACT_GLANCE);
    assert(press(0, 800) == UI_ACT_OPEN);
    assert(press(0, 60) == UI_ACT_MOVE);
    assert(ondevice_ui_handle(&ui, &cfg, BTN_EV_NONE, now + 7999999) == UI_ACT_NONE);
    assert(ondevice_ui_handle(&ui, &cfg, BTN_EV_NONE, now + 8000000) == UI_ACT_CLOSE);
    assert(!ui.settings_open);

    /* Bounce, overlapping keys and a held key produce independent events. */
    for (int t = 0; t <= 1700; t += 5, now += 5000) {
        bool down = (t == 0 || (t >= 15 && t < 100) || t == 105);
        assert(button_sample(&keys[0], 0, down, now) ==
               (t == 130 ? BTN_EV_KEY3_SHORT : BTN_EV_NONE));
        assert(button_sample(&keys[1], 1, t < 1600, now) ==
               (t == 1500 ? BTN_EV_BOOT_LONG : BTN_EV_NONE));
    }
    puts("PASS: rapid presses, debounce, holds, scene/row wrap, edits and exits");
}
