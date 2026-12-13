#pragma once
/* Projektkonfiguration fuer das Telink-SDK (wird von vendor/common/user_config.h eingebunden). */

#define CLOCK_SYS_CLOCK_HZ 24000000

enum {
    CLOCK_SYS_CLOCK_1S = CLOCK_SYS_CLOCK_HZ,
    CLOCK_SYS_CLOCK_1MS = (CLOCK_SYS_CLOCK_1S / 1000),
    CLOCK_SYS_CLOCK_1US = (CLOCK_SYS_CLOCK_1S / 1000000),
};

/* ---- Firmware-Einstellungen (beim Bauen ueberschreibbar: make UPDATE_S=1800) ---- */
#ifndef UPDATE_INTERVAL_S
#define UPDATE_INTERVAL_S 600      /* Bildaktualisierung alle 10 min */
#endif
#define MAX_HOP_S 240              /* ein Deep-Sleep-Abschnitt darf hoechstens ~268 s dauern */

/* Ausrichtung: Querformat 384 x 184. Falls Text gespiegelt erscheint, hier umschalten. */
#ifndef FB_FLIP_X
#define FB_FLIP_X 0
#endif
#ifndef FB_FLIP_Y
#define FB_FLIP_Y 0
#endif

#define FW_VERSION "0.1"
