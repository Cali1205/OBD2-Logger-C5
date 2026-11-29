/* OBD2-Logger C5 v1.0 - pins of the carrier board (see ../README.md of the hardware) */
#pragma once
#define PIN_CAN_STB     0   /* TJA1042 STB: high = standby (the transceiver pulls it up itself) */
#define PIN_VBAT_ADC    1   /* ADC1 channel 0, divider 470k / 56k */
#define PIN_SD_EN       3   /* P-FET gate: low = card powered */
#define PIN_CAN_RX      4
#define PIN_CAN_TX      5
#define PIN_SD_MOSI     7
#define PIN_SD_CLK      8
#define PIN_SD_MISO     9
#define PIN_SD_CS       10
#define PIN_MCP_CS      6   /* breadboard only: MCP2515 module, chip select */
#define PIN_MCP_INT     12  /* breadboard only: MCP2515 INT (the pad marked RX) */
#define PIN_LED         27  /* WS2812 on the ESP32-C5-Zero */

#define VBAT_DIVIDER    ((470.0 + 56.0) / 56.0)
#define CAN_BITRATE     500000
