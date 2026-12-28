# Z1 Mini flash dump findings

The sanitized USB backup of Ryan's Vimu Z1 Mini was read locally. The dump and extracted stock binaries are not stored in this repository.

Dump SHA-256: `b1e84cc418009346cbf841b61ea5d8e9cf5a9804abbbf57f1976b559ce1663a1`

Stock app: project `esp-miner`, version `1`, ESP-IDF v5.5.3, compiled 11 Dec 2026. Running image is in `factory` at `0x20000`.

Do not flash Honey Badger Z1 onto the miner from these notes alone.

## Recovered pin map

These assignments come from immediates and constructors in the stock image.

| Function | Pins | Evidence |
| --- | --- | --- |
| I2C | SDA GPIO 44, SCL GPIO 43, port 0, 100 kHz | I2C master config stores 44 and 43 |
| ASIC UART | UART1 TX GPIO 17, RX GPIO 18 | `uart_set_pin(1, 17, 18, -1, -1)` |
| ASIC reset | GPIO 1, held low after board init | `gpio_reset_pin(1)`, output, level 0 |
| ASIC enable | GPIO 10, driven high during stock board init | `gpio_set_level(10, 1)` and output config for bit 10 |
| W5500 SPI | MOSI 13, MISO 12, SCLK 21, CS 16, RST unused, INT unused | W5500 constructor stores those GPIOs; SPI clock 2 MHz |
| TDisplayS3 | data 39-42 and 45-48, RD 9, PWR 15, WR 8, CS 6, DC 7, RST 5, backlight 38 | i80 bus and panel config immediates |

GPIO 12 is W5500 MISO on this board. The inherited Bitaxe plug-sense default of GPIO 12 must stay unused on board 810.

Stock I2C runs at 100 kHz. This tree still uses the inherited 400 kHz master clock.

## Recovered device bring-up

### ISL68127

- I2C address `0x50`
- PAGE 0
- `IC_DEVICE_ID` register `0xAD`, expected value `0x49D22800`
- `VOUT_COMMAND` register `0x21`, written as millivolts
- Voltage read register `0x8D`, signed millivolts
- Allowed range in the stock object: 0.70 V to 1.20 V
- Default voltage 780 mV

Honey Badger currently detects the regulator and can read VOUT. It does not raise the core voltage, and it holds GPIO 10 low.

### EMC2302

Stock fan init writes I2C address `0x2E`, not the ESP-Miner default `0x2F`. Board 810 uses `0x2E`.

### BM1746

- Starts at 115200 baud
- Stock later switches baud, including a 1,000,000 baud path
- Frames begin with `55 AA`
- Chip-ID read command byte `0x52`, length byte `0x05`, CRC5 over the four bytes after the preamble
- Register `0x0C` is the PLL readback
- Register `0x1C` is the baud / `bt8d` write
- TMP451 is read through the ASIC I2C path

Job frames, Equihash solution frames, and the exact fast-baud switch are still incomplete. Mining stays off.

### Frequency and voltage tables

Stock board 810 object:

- frequency options: 700, 800, 815, 850, 900, 925 MHz
- voltage options: 780, 800, 810, 820, 830, 850, 870, 880, 900 mV
- default 800 MHz and 780 mV
- limits 925 MHz, 700 mV, 1200 mV

## Still unknown or unimplemented

- BM1746 work packet and 1344-byte solution parsing
- Fast baud switch sequence beyond the log strings
- TMP451 / ASIC temperature path
- Full W5500 Ethernet netif, DHCP, and the stock boot-loop around SPI DMA allocation
- Display rotation and any board-specific flip
- Buttons
- Whether GPIO 10 is active-high enable for the core rail under load
- Zcash stratum

## What this tree does with the dump

- Fills board 810 I2C, display, and W5500 pins
- Holds ASIC reset low and ASIC enable low
- Detects ISL68127 and reads VOUT
- Initializes EMC2302 at `0x2E`
- Probes the W5500 version register
- Sends a BM1746 chip-ID read and leaves mining disabled

This firmware is not ready to flash.
