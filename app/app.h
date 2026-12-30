/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal */
/* The template: the smallest complete fm1-base firmware. Copy this directory to start a firmware.
 * This header is the app's half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "DUB CLASH"
#define APP_SPLASH_RGB RGB(242, 120, 72)
#define APP_SPLASH                       /* the boot screen: the redwood trail (app.c app_splash) */
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_BTDEV                        /* Bluetooth MIDI devices (lib/btdev.h) */
#define APP_USB_STATS                    /* plat_usb_audio_stats built: v2 source state, the computer's USB audio live */
#define APP_USB_ROUTE                    /* B5: the computer's USB audio can be the engine's input (CC 3, off by default) */
#define APP_USB_CAPTURE                  /* the USB recording: the render before SPEAKER EQ (the speaker's alone: app_usb_capture) */
/* #define APP_MON */                       /* dev only, tools/rx_build.sh RX_MON=1: load + feed-gap + clip reports, CC on ch 16 to USB */
/* #define APP_SPK_USB_TEST */               /* dev only, tools/rx_build.sh RX_SPK_USB=1: SPEAKER EQ on the USB recording too */
/* #define APP_RELOCK */                     /* test only, tools/rx_build.sh RX_RELOCK=1: every boot forgets the NPCs beaten (the
                                          * map's 2 V 1 / 3 V 1 locks, ARP's select, the NPC presets) and writes that back */
/* #define APP_RESET */                      /* one-shot only, tools/rx_build.sh RX_RESET=1: the boot puts the settings back to the
                                          * defaults, every NPC unbeaten, no camp played, and writes that (install the normal
                                          * image after: this one does it every boot); the presets kept */
/* #define APP_BT_RECEIVER */                /* A2DP sink, SBC 44.1 kHz on CPU0: switched on only by tools/rx_build.sh,
                                          * which builds from a patched export of base/ (docs/BT_SBC_LIFT.md) */
#ifdef APP_BT_RECEIVER
#define APP_STATS                        /* the sink's counters in the debug stats (fm1_remote.py stats): link bits */
#define APP_STATS_LAYOUT "bt 1 ovrms 2 und 1 lost 1 ppm 2"   /* bt bits: 1 conn, 2 SBC, 4 pairing, 8 quiet, 16 trim
                                          * negative; audio dropped on a full ring (ms); underruns; packets lost before
                                          * the ring (gaps, bad, RX drops); |trim| ppm (all saturating) */
#endif
#define APP_BLE_AT_BOOT (!template_ble_off())   /* Bluetooth at power-on: as the player left it (REC held) */
int template_ble_off(void);

/* the store: the app's objects, the panel calibration (the platform's) and Bluetooth's address and pairing among
 * them, and their flash offsets; OBJ_PRESETS, the Dub Preamp preset bank (pbank_t, app.c), in the data area under
 * the panel's (numbered after OBJ_BLE: an object keeps its number from one release to the next) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_PRESETS, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u, 0xDA000u}
/* (APP_STORE_BOUNCE gone: base's storage.c refuses it with backup = true, which needs the whole payload buffer:
 * +3,584 B RAM) */

/* backup and restore over USB (fm1.toml backup = true: base device/backup.c, the site's backup/ page, tools/
 * fm1_backup.py), as Bass Something 2's: the image checked whole and staged, then RESTORE FROM USB? asked on the
 * screen (SEL yes, HOME no), then committed whole or not at all. Never OBJ_PANEL or OBJ_BLE */
#define APP_BACKUP_OBJS {OBJ_SETTINGS, OBJ_PRESETS}
#define APP_VERSION "0.3.0"              /* the firmware's version (the title's stamp): bumped by hand at a release */
#define APP_BACKUP_MAGIC 0x31424344u     /* "DCB1" */
#define APP_BACKUP_VERSION 1u
#define APP_BACKUP_VERSION_MIN 1u
#define APP_BACKUP_WHAT "replaces the settings and presets"
int app_backup_playing(void);            /* 1: no restore now (sounding, or a round on): STOP FIRST */
void app_backup_flush(void);             /* a backup starts: what is owed written */
void app_backup_hold(int on);            /* no store writes while a backup streams */
void app_backup_restored(void);          /* the restore committed: everything from the store again */

/* the objects a computer may keep as files (fm1.toml companion = true: web/companion, tools/fm1_companion.py): object,
 * kind, what it may do, the file's name. Never OBJ_PANEL (the unit's own) or OBJ_BLE (this FM-1's pairings). Never
 * OBJ_PRESETS: the preset bank is restored only by the backup service below, which asks on the screen first (the
 * companion's settings file stays, for older settings-only backups) */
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

/* the host simulator's checks (host/plat_host.c "expect"): octave, melN / sc_melN (GLO SYNTH's K1..K4, as set / as the synth has them), note (-1 none), dirty, turnsN */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
/* the host simulator's own commands (host/plat_host.c): btin tone AMP | btin off (app.c) */
#define APP_HOST_CMD
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d);
/* what a host "reboot" forgets of the app's RAM (host/plat_host.c): the preset bank's RAM state (app.c) */
#define APP_HOST_REBOOT
void app_host_reboot(void);
