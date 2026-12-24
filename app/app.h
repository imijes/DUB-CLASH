/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal */
/* The template: the smallest complete fm1-base firmware. Copy this directory to start a firmware.
 * This header is the app's half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "DUB CLASH"
#define APP_SPLASH_RGB RGB(242, 120, 72)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_BTDEV                        /* Bluetooth MIDI devices (lib/btdev.h) */
#define APP_USB_STATS                    /* plat_usb_audio_stats built: v2 source state, the computer's USB audio live */
#define APP_USB_ROUTE                    /* B5: the computer's USB audio can be the engine's input (CC 3, off by default) */
/* #define APP_BT_RECEIVER */                /* A2DP sink, SBC 44.1 kHz on CPU0: switched on only by tools/rx_build.sh,
                                          * which builds from a patched export of base/ (docs/BT_SBC_LIFT.md) */
#ifdef APP_BT_RECEIVER
#define APP_STATS                        /* the sink's counters in the debug stats (fm1_remote.py stats): link bits */
#define APP_STATS_LAYOUT "bt 1 ovrms 2 und 1 lost 1 ppm 2"   /* bt bits: 1 conn, 2 SBC, 4 pairing, 8 quiet, 16 trim
                                          * negative; audio dropped on a full ring (ms); underruns; packets lost before
                                          * the ring (gaps, bad, RX drops); |trim| ppm (all saturating) */
#endif
#define APP_SYSEX                        /* dub plates from the site's page (engine/patrec.h; app.c app_sysex) */
#define APP_BLE_AT_BOOT (!template_ble_off())   /* Bluetooth at power-on: as the player left it (REC held) */
int template_ble_off(void);

/* the store: the app's objects, the panel calibration (the platform's) and Bluetooth's address and pairing among
 * them, and their flash offsets; OBJ_PRESETS, the Dub Preamp preset bank (pbank_t, app.c), in the data area under
 * the panel's (numbered after OBJ_BLE: an object keeps its number from one release to the next) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_PRESETS, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, 0xDA000u}
#define APP_STORE_BOUNCE 1   /* the store's driver buffer one 256 B page, not a whole payload (base storage.c: -3,584 B
                              * RAM, same flash and results; not with backup = true). Remove to revert */

/* the objects a computer may keep as files (fm1.toml companion = true: web/companion, tools/fm1_companion.py): object,
 * kind, what it may do, the file's name. Never OBJ_PANEL (the unit's own) or OBJ_BLE (this FM-1's pairings) */
#define APP_FILE_OBJS {{OBJ_SETTINGS, PLAT_FK_SETTINGS, PLAT_FF_READ | PLAT_FF_WRITE, "settings"}}
int app_file_busy(void);                 /* 1: no file written now (playing) */
void app_file_changed(uint32_t obj);     /* the computer wrote obj: load it again */

/* the contract: the platform calls these */
void app_init(void);                     /* boot: the engine, then the saved settings (or defaults) */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);   /* audio interrupt: n stereo frames, 24-bit */
void app_panic(void);                    /* silence now (before an update rewrites the flash) */
void app_ui_init(void);                  /* the first screen, after the splash */
void app_frame(void);                    /* the UI: input and a redraw, about 60 times a second */
void app_input_only(void);               /* between frames: input only */
void app_say(const char *a, const char *b);   /* a short message on the screen and to a screen reader */

/* the host simulator's checks (host/plat_host.c "expect"): octave, wave, note (-1 none), dirty, turnsN */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
/* the host simulator's own commands (host/plat_host.c): btin tone AMP | btin off (app.c) */
#define APP_HOST_CMD
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d);
/* what a host "reboot" forgets of the app's RAM (host/plat_host.c): the preset bank's RAM state (app.c) */
#define APP_HOST_REBOOT
void app_host_reboot(void);
