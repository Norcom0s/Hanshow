#pragma once
/* Hanshow Nebular 350R-N, Platine HSEL4_03_50M_32 (TLSR825x "HS9118") */
#include "tl_common.h"
#include "drivers.h"

#define PIN_LED_RED   GPIO_PD2   /* low = an */
#define PIN_LED_GREEN GPIO_PD3   /* low = an */
#define PIN_EPD_RESET GPIO_PD4
#define PIN_EPD_DC    GPIO_PD7
#define PIN_EPD_BUSY  GPIO_PA1   /* UC81xx: low = beschaeftigt */
#define PIN_EPD_CS    GPIO_PB4
#define PIN_EPD_CLK   GPIO_PB5
#define PIN_EPD_SDA   GPIO_PB6
#define PIN_EPD_POWER GPIO_PC5   /* low = Display versorgt */
#define PIN_VBAT_ADC  GPIO_PB1   /* TX-Pad, frei; dient als VBAT-Messpin */

void board_gpio_init(void);
void board_gpio_sleep(void);
void led_set(GPIO_PinTypeDef pin, int on);
