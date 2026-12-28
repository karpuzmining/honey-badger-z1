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

Stock I2C runs at 100 kHz. This tree also uses 100 kHz, set by `I2C_BUS_SPEED_HZ` in `main/i2c_bitaxe.h` for all I2C devices.

## Recovered device bring-up

### ISL68127 and core power-up sequence

- I2C address `0x50`, PAGE 0 (`0x00 = 0`)
- `IC_DEVICE_ID` register `0xAD`, expected value `0x49D22800`
- `CLEAR_FAULTS` single-byte PMBus command `0x03` sent during `ISL68127::init` (`0x42017fb0` -> `0x420176bc`)
- `VOUT_COMMAND` register `0x21`, written as millivolts
- `READ_VOUT` register `0x8B`, signed millivolts (confirmed from stock `ISL68127::getVoltage`; `0x8D` is `READ_TEMPERATURE_1`)
- Allowed range overridden by `Z1MINI` constructor (`0x42017068`): 0.70 V (`0x3f333333`) to 1.20 V (`0x3f99999a`)
- Default/fallback voltage: 780 mV (`0x30c`)

Recovered stock `Z1MINI::initAsics` (`0x42016c10`, `CONFIG_FREERTOS_HZ=1000`, 1 ms/tick):

1. Drive GPIO 10 high (active-low buck off, `0x42016be4`) and GPIO 1 low (ASIC reset asserted, `0x42016bf4`).
2. Wait 25 ms + 5 ms (30 ms total).
3. Drive GPIO 10 low (active-low buck on, `0x42016bd4`) and wait 5 ms.
4. Initialize ISL68127 (`0x42017fb0`): verify `IC_DEVICE_ID`, select PAGE 0, send `CLEAR_FAULTS` (`0x03`).
5. Resolve target voltage in `[700, 1200]` mV (fall back to 780 mV if out of range, `0x42016cb1`) and write `VOUT_COMMAND` (`0x21`).
6. Poll `READ_VOUT` (`0x8B`) every 5 ms, up to 40 polls, requiring 3 consecutive samples with `vout > 0` and `|vout - target| <= 30 mV` (`0x3cf5c28f` = 0.03 V).
7. On failure, drive GPIO 10 high (buck off), keep GPIO 1 low, and abort BM1746 init.
8. On confirmation, release GPIO 1 high (ASIC reset deasserted) and wait 310 ms (`0x136`) before `BM1746_init`.

In Honey Badger Z1, this sequence is implemented behind `CONFIG_HONEY_BADGER_Z1_ENABLE_MINING` (default `n`). In the default build, GPIO 10 stays high, `VOUT_COMMAND` stays clamped to 0 V, GPIO 1 stays low, and `BM1746_init` returns 0 so `zcash_mining_task` does not start.

### Board 810 selection

`nvs_config.c` uses `CONFIG_DEFAULT_BOARD_VERSION` (Kconfig default `"000"`) when NVS has no `boardversion` key. `sdkconfig.defaults` sets `CONFIG_DEFAULT_BOARD_VERSION="810"` so Honey Badger Z1 builds select `Z1MINI` (board 810) on a fresh NVS without changing existing NVS on Bitaxe boards or upstream Kconfig defaults.

### EMC2302

Stock fan init writes I2C address `0x2E`, not the ESP-Miner default `0x2F`. Board 810 uses `0x2E`.

### BM1746

- Starts at 115200 baud (`0x1C = 0x07003A01`, `bt8d=26`), then switches to 3,125,000 baud (`0x1C = 0x07002001`, `bt8d=0`) once chip ID `0x1746` is seen; falls back to 115200 on probe failure
- Host-to-chip frames begin with `55 AA`, chip-to-host frames begin with `AA 55`
- Short host commands (7 bytes): `55 AA <cmd> 05 <addr> <reg> <crc5>` (`0x53` chain inactive, `0x40` set address, `0x52`/`0x42` read register)
- Register writes (11 bytes): `55 AA <0x51|0x41> 09 <addr> <reg> <val_be32> <crc5>`
- Work packets (146 bytes): `55 AA 20 <job_id & 0x7F> <140-byte Zcash header> <crc16_be>` (CRC-16/CCITT-FALSE, init `0xFFFF`, poly `0x1021`)
- Short chip responses (9 bytes): `AA 55 <reg> <val_be32> <extra> <crc5_lo5>` (CRC5 over 51 bits from offset 2, byte 8 <= 31; chip ID has `reg == 0` and `val[31:16] == 0x1746`)
- Long solution fragments (16 x 93 bytes): `AA 55 <0xE0|idx> <tag3> <data85> <crc16_be>`; fragments 0..14 carry 85 bytes and fragment 15 carries 69 bytes (1344-byte Equihash 200,9 solution) plus 16 bytes of metadata (`record15[85..88]` patches `header[136..139]`, the last 4 bytes of the 32-byte Zcash nonce)
- Register `0x0C` is the PLL register (`MHz = 25 * fbdiv / (refdiv * postdiv1 * postdiv2)`), readback ignores bit 31; register `0x28` is core timeout (`mhz * 84000 / 500`, min 500 MHz, clamped to 180000)
- Register `0x20` packs ASIC-bridged I2C access to TMP451 (address 76, init `0x01990904`, manufacturer ID reg `0xFE` expects `0x55`)

The protocol, PLL, solution reassembly, and Zcash Stratum framing layers are implemented and host-tested. Live ASIC power and mining remain disabled by default behind `CONFIG_HONEY_BADGER_Z1_ENABLE_MINING` (default `n`).

### Frequency and voltage tables

Stock board 810 object:

- frequency options: 700, 800, 815, 850, 900, 925 MHz
- voltage options: 780, 800, 810, 820, 830, 850, 870, 880, 900 mV
- default 800 MHz and 780 mV
- limits 925 MHz, 700 mV, 1200 mV

## Still unknown or unimplemented

- Hardware bench verification of the recovered power-up sequence and live BM1746 mining with `CONFIG_HONEY_BADGER_Z1_ENABLE_MINING=y` (kept off by default until tested on hardware)
- Full W5500 Ethernet netif, DHCP, and the stock boot-loop around SPI DMA allocation (Wi-Fi networking is already wired)
- Display rotation and any board-specific flip
- Buttons

## What this tree does with the dump

- Fills board 810 I2C, display, and W5500 pins
- Holds ASIC reset low and ASIC enable high (active-low disabled)
- Detects ISL68127 and reads VOUT
- Initializes EMC2302 at `0x2E`
- Probes the W5500 version register
- Sends a BM1746 chip-ID read and leaves mining disabled

This firmware is not ready to flash.
