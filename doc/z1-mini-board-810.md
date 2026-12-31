# Board 810 support

Board model `810` is the Vimu Z1 Mini. Pin assignments below were recovered from the stock flash image. The dump itself is not in this repository.

## Pin map

- I2C: SDA GPIO 44, SCL GPIO 43
- ASIC UART: TX GPIO 17, RX GPIO 18
- ASIC reset: GPIO 1
- ASIC enable: GPIO 10
- W5500: MOSI 13, MISO 12, SCLK 21, CS 16, no RST or INT
- TDisplayS3: data 39, 40, 41, 42, 45, 46, 47, 48; RD 9; PWR 15; WR 8; CS 6; DC 7; RST 5; backlight 38

BAP stays unset. GPIO 39 and 40 are LCD data lines on this board.

## What board 810 does now

- Initializes I2C and the ST7789 display path
- Probes the W5500 over SPI
- Detects ISL68127 at `0x50` and reads VOUT
- Initializes EMC2302 at `0x2E`
- Holds ASIC reset and enable low
- Leaves BM1746 mining disabled

Default NVS `boardversion` remains `000`, so CI and the inherited Bitaxe build path stay unchanged unless board 810 is selected.

This image is not ready to flash onto a Z1 Mini.
