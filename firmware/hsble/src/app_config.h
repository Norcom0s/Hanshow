#pragma once
/* Projektkonfiguration fuer das Telink-SDK (wird von vendor/common/user_config.h eingebunden). */

#if defined(__cplusplus)
extern "C" {
#endif

#define CLOCK_SYS_CLOCK_HZ 24000000

enum {
    CLOCK_SYS_CLOCK_1S = CLOCK_SYS_CLOCK_HZ,
    CLOCK_SYS_CLOCK_1MS = (CLOCK_SYS_CLOCK_1S / 1000),
    CLOCK_SYS_CLOCK_1US = (CLOCK_SYS_CLOCK_1S / 1000000),
};

#define RAM _attribute_data_retention_   /* ueberlebt den Deep Sleep mit Retention */

/* ---- Firmware-Einstellungen (beim Bauen ueberschreibbar) ---- */
#define FW_VERSION "0.2"
#define FW_VERSION_NUM 0x0002            /* in der Werbung und im Info-Merkmal */

#ifndef ADV_INTERVAL_MS
#define ADV_INTERVAL_MS 2000             /* Werbeintervall: Reaktionszeit gegen Stromverbrauch */
#endif
#ifndef VBAT_INTERVAL_S
#define VBAT_INTERVAL_S 1800             /* Batterie alle 30 min messen */
#endif
#define VBAT_MIN_MV 2100                 /* darunter kein Refresh mehr */

/* Ausrichtung des Statusbildes (Querformat 384 x 184) */
#ifndef FB_FLIP_X
#define FB_FLIP_X 0
#endif
#ifndef FB_FLIP_Y
#define FB_FLIP_Y 0
#endif

/* Flash-Aufteilung (512 KB):
 *   0x00000 Firmware (Slot A, max. 128 KB)
 *   0x20000 Firmware-Slot B fuer Bluetooth-OTA (max. 128 KB)
 *   0x40000 Bildspeicher: Kopf-Sektor, danach 5 Sektoren Bilddaten
 *   0x76000 MAC-Adresse (SDK), 0x77000 Kalibrierung (SDK) */
#define OTA_FW_SIZE_K   128
#define OTA_BOOT_ADDR   0x20000
#define IMG_HDR_ADDR    0x40000
#define IMG_DATA_ADDR   0x41000
#define IMG_DATA_SECTORS 5

///////////////////////////////////// ATT-Handles ///////////////////////////////////////
typedef enum {
    ATT_H_START = 0,

    /* GAP */
    GenericAccess_PS_H,
    GenericAccess_DeviceName_CD_H,
    GenericAccess_DeviceName_DP_H,
    GenericAccess_Appearance_CD_H,
    GenericAccess_Appearance_DP_H,
    CONN_PARAM_CD_H,
    CONN_PARAM_DP_H,

    /* GATT */
    GenericAttribute_PS_H,
    GenericAttribute_ServiceChanged_CD_H,
    GenericAttribute_ServiceChanged_DP_H,
    GenericAttribute_ServiceChanged_CCB_H,

    /* Telink-OTA (Standarddienst 00010203-...-1912) */
    OTA_PS_H,
    OTA_CMD_OUT_CD_H,
    OTA_CMD_OUT_DP_H,
    OTA_CMD_OUT_DESC_H,

    /* Bilddienst (eigener 128-Bit-Dienst, siehe PROTOCOL.md) */
    IMG_PS_H,
    IMG_INFO_CD_H,
    IMG_INFO_DP_H,
    IMG_CTRL_CD_H,
    IMG_CTRL_DP_H,
    IMG_CTRL_CCB_H,

    ATT_END_H,
} ATT_HANDLE;

#include "vendor/common/default_config.h"

#if defined(__cplusplus)
}
#endif
