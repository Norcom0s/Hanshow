#include "board.h"

static void out_pin(GPIO_PinTypeDef pin, int level)
{
    gpio_set_func(pin, AS_GPIO);
    gpio_write(pin, level);
    gpio_set_input_en(pin, 0);
    gpio_set_output_en(pin, 1);
}

void led_set(GPIO_PinTypeDef pin, int on)
{
    gpio_write(pin, !on);
}

void board_gpio_init(void)
{
    out_pin(PIN_LED_RED, 1);
    out_pin(PIN_LED_GREEN, 1);
    out_pin(PIN_EPD_POWER, 1);           /* Display aus */
    out_pin(PIN_EPD_RESET, 0);
    out_pin(PIN_EPD_DC, 0);
    out_pin(PIN_EPD_CS, 0);
    out_pin(PIN_EPD_CLK, 0);
    out_pin(PIN_EPD_SDA, 0);

    gpio_set_func(PIN_EPD_BUSY, AS_GPIO);
    gpio_set_output_en(PIN_EPD_BUSY, 0);
    gpio_set_input_en(PIN_EPD_BUSY, 1);
}

/*
 * Im Deep Sleep ist der Digitalteil aus, die Ausgaenge verlieren ihren Pegel.
 * Die analogen Pull-Widerstaende bleiben aktiv und halten:
 *  - Display-Versorgung sicher aus (PC5 hoch),
 *  - LEDs aus,
 *  - Display-Signale auf low, damit nichts ueber die Schutzdioden ins
 *    unversorgte Display fliesst.
 */
void board_gpio_sleep(void)
{
    gpio_setup_up_down_resistor(PIN_EPD_POWER, PM_PIN_PULLUP_1M);
    gpio_setup_up_down_resistor(PIN_LED_RED, PM_PIN_PULLUP_1M);
    gpio_setup_up_down_resistor(PIN_LED_GREEN, PM_PIN_PULLUP_1M);
    gpio_setup_up_down_resistor(PIN_EPD_RESET, PM_PIN_PULLDOWN_100K);
    gpio_setup_up_down_resistor(PIN_EPD_DC, PM_PIN_PULLDOWN_100K);
    gpio_setup_up_down_resistor(PIN_EPD_CS, PM_PIN_PULLDOWN_100K);
    gpio_setup_up_down_resistor(PIN_EPD_CLK, PM_PIN_PULLDOWN_100K);
    gpio_setup_up_down_resistor(PIN_EPD_SDA, PM_PIN_PULLDOWN_100K);
    gpio_setup_up_down_resistor(PIN_EPD_BUSY, PM_PIN_PULLDOWN_100K);
    gpio_setup_up_down_resistor(PIN_VBAT_ADC, PM_PIN_PULLDOWN_100K);
}
