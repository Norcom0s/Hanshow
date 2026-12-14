/* GATT-Tabelle: GAP, GATT, Telink-OTA, Bilddienst */
#include "tl_common.h"
#include "stack/ble/ble.h"
#include "app_config.h"
#include "img.h"

typedef struct {
    u16 intervalMin;
    u16 intervalMax;
    u16 latency;
    u16 timeout;
} gap_periConnectParams_t;

static const u16 clientCharacterCfgUUID = GATT_UUID_CLIENT_CHAR_CFG;
static const u16 userdesc_UUID = GATT_UUID_CHAR_USER_DESC;
static const u16 serviceChangeUUID = GATT_UUID_SERVICE_CHANGE;
static const u16 my_primaryServiceUUID = GATT_UUID_PRIMARY_SERVICE;
static const u16 my_characterUUID = GATT_UUID_CHARACTER;
static const u16 my_devNameUUID = GATT_UUID_DEVICE_NAME;
static const u16 my_gapServiceUUID = SERVICE_UUID_GENERIC_ACCESS;
static const u16 my_appearanceUIID = GATT_UUID_APPEARANCE;
static const u16 my_periConnParamUUID = GATT_UUID_PERI_CONN_PARAM;
static const u16 my_appearance = GAP_APPEARE_UNKNOWN;
static const u16 my_gattServiceUUID = SERVICE_UUID_GENERIC_ATTRIBUTE;
static const gap_periConnectParams_t my_periConnParameters = {8, 24, 0, 400};

static u16 serviceChangeVal[2] = {0};
static u8 serviceChangeCCC[2] = {0, 0};

/* Geraetename "HS350-XXXXXX", wird in main.c aus der MAC gesetzt */
RAM u8 att_dev_name[12] = {'H', 'S', '3', '5', '0', '-', '0', '0', '0', '0', '0', '0'};

/* ---- Telink-OTA ---- */
static const u8 my_OtaServiceUUID[16] = TELINK_OTA_UUID_SERVICE;
static const u8 my_OtaUUID[16] = TELINK_SPP_DATA_OTA;
static u8 my_OtaData = 0x00;
static const u8 my_OtaName[] = {'O', 'T', 'A'};

/* ---- Bilddienst ----
 * Dienst 4853b350-0001-4e42-8b9c-35305245534c  ("HS" b350, Rest "50RESL")
 * Info   4853b350-0002-...  (lesen)
 * Ctrl   4853b350-0003-...  (schreiben mit/ohne Antwort, Notify)
 * Die UUIDs stehen hier wie ueblich in Little-Endian. */
#define HS_UUID(n) 0x4c, 0x53, 0x45, 0x52, 0x30, 0x35, 0x9c, 0x8b, 0x42, 0x4e, (n), 0x00, 0x50, 0xb3, 0x53, 0x48
static const u8 img_ServiceUUID[16] = {HS_UUID(0x01)};
static const u8 img_InfoUUID[16] = {HS_UUID(0x02)};
static const u8 img_CtrlUUID[16] = {HS_UUID(0x03)};

RAM u8 img_info[16];               /* wird in main.c befuellt, Aufbau in PROTOCOL.md */
static u8 img_ctrl_data = 0;
RAM static u8 img_ctrl_ccc[2];

static const u8 my_devNameCharVal[5] = {
    CHAR_PROP_READ,
    U16_LO(GenericAccess_DeviceName_DP_H), U16_HI(GenericAccess_DeviceName_DP_H),
    U16_LO(GATT_UUID_DEVICE_NAME), U16_HI(GATT_UUID_DEVICE_NAME)};
static const u8 my_appearanceCharVal[5] = {
    CHAR_PROP_READ,
    U16_LO(GenericAccess_Appearance_DP_H), U16_HI(GenericAccess_Appearance_DP_H),
    U16_LO(GATT_UUID_APPEARANCE), U16_HI(GATT_UUID_APPEARANCE)};
static const u8 my_periConnParamCharVal[5] = {
    CHAR_PROP_READ,
    U16_LO(CONN_PARAM_DP_H), U16_HI(CONN_PARAM_DP_H),
    U16_LO(GATT_UUID_PERI_CONN_PARAM), U16_HI(GATT_UUID_PERI_CONN_PARAM)};
static const u8 my_serviceChangeCharVal[5] = {
    CHAR_PROP_INDICATE,
    U16_LO(GenericAttribute_ServiceChanged_DP_H), U16_HI(GenericAttribute_ServiceChanged_DP_H),
    U16_LO(GATT_UUID_SERVICE_CHANGE), U16_HI(GATT_UUID_SERVICE_CHANGE)};
static const u8 my_OtaCharVal[19] = {
    CHAR_PROP_READ | CHAR_PROP_WRITE | CHAR_PROP_WRITE_WITHOUT_RSP,
    U16_LO(OTA_CMD_OUT_DP_H), U16_HI(OTA_CMD_OUT_DP_H),
    0x12, 0x2B, 0x0d, 0x0c, 0x0b, 0x0a, 0x09, 0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00};
static const u8 img_InfoCharVal[19] = {
    CHAR_PROP_READ,
    U16_LO(IMG_INFO_DP_H), U16_HI(IMG_INFO_DP_H),
    HS_UUID(0x02)};
static const u8 img_CtrlCharVal[19] = {
    CHAR_PROP_WRITE | CHAR_PROP_WRITE_WITHOUT_RSP | CHAR_PROP_NOTIFY,
    U16_LO(IMG_CTRL_DP_H), U16_HI(IMG_CTRL_DP_H),
    HS_UUID(0x03)};

static const attribute_t my_Attributes[] = {
    {ATT_END_H - 1, 0, 0, 0, 0, 0},
    /* GAP */
    {7, ATT_PERMISSIONS_READ, 2, 2, (u8 *)(&my_primaryServiceUUID), (u8 *)(&my_gapServiceUUID), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_devNameCharVal), (u8 *)(&my_characterUUID), (u8 *)(my_devNameCharVal), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(att_dev_name), (u8 *)(&my_devNameUUID), (u8 *)(att_dev_name), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_appearanceCharVal), (u8 *)(&my_characterUUID), (u8 *)(my_appearanceCharVal), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_appearance), (u8 *)(&my_appearanceUIID), (u8 *)(&my_appearance), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_periConnParamCharVal), (u8 *)(&my_characterUUID), (u8 *)(my_periConnParamCharVal), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_periConnParameters), (u8 *)(&my_periConnParamUUID), (u8 *)(&my_periConnParameters), 0},
    /* GATT */
    {4, ATT_PERMISSIONS_READ, 2, 2, (u8 *)(&my_primaryServiceUUID), (u8 *)(&my_gattServiceUUID), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_serviceChangeCharVal), (u8 *)(&my_characterUUID), (u8 *)(my_serviceChangeCharVal), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(serviceChangeVal), (u8 *)(&serviceChangeUUID), (u8 *)(&serviceChangeVal), 0},
    {0, ATT_PERMISSIONS_RDWR, 2, sizeof(serviceChangeCCC), (u8 *)(&clientCharacterCfgUUID), (u8 *)(serviceChangeCCC), 0},
    /* Telink-OTA */
    {4, ATT_PERMISSIONS_READ, 2, 16, (u8 *)(&my_primaryServiceUUID), (u8 *)(&my_OtaServiceUUID), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_OtaCharVal), (u8 *)(&my_characterUUID), (u8 *)(my_OtaCharVal), 0},
    {0, ATT_PERMISSIONS_RDWR, 16, sizeof(my_OtaData), (u8 *)(&my_OtaUUID), (&my_OtaData), &otaWrite, &otaRead},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(my_OtaName), (u8 *)(&userdesc_UUID), (u8 *)(my_OtaName), 0},
    /* Bilddienst */
    {6, ATT_PERMISSIONS_READ, 2, 16, (u8 *)(&my_primaryServiceUUID), (u8 *)(&img_ServiceUUID), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(img_InfoCharVal), (u8 *)(&my_characterUUID), (u8 *)(img_InfoCharVal), 0},
    {0, ATT_PERMISSIONS_READ, 16, sizeof(img_info), (u8 *)(&img_InfoUUID), (u8 *)(img_info), 0},
    {0, ATT_PERMISSIONS_READ, 2, sizeof(img_CtrlCharVal), (u8 *)(&my_characterUUID), (u8 *)(img_CtrlCharVal), 0},
    {0, ATT_PERMISSIONS_WRITE, 16, sizeof(img_ctrl_data), (u8 *)(&img_CtrlUUID), (&img_ctrl_data), (att_readwrite_callback_t)&img_ctrl_write},
    {0, ATT_PERMISSIONS_RDWR, 2, sizeof(img_ctrl_ccc), (u8 *)(&clientCharacterCfgUUID), (u8 *)(img_ctrl_ccc), 0},
};

void my_att_init(void)
{
    bls_att_setAttributeTable((u8 *)my_Attributes);
}
