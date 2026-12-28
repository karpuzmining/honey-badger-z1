# What the Z1 Mini flash dump must answer

Honey Badger Z1 cannot finish board 810 support from public sources alone. The USB flash backup of Ryan's Vimu Z1 Mini is the next evidence. Until that dump is read, every GPIO assignment below stays unknown.

Do not flash the current tree onto the miner to collect this information.

## Identity already observed

- Device: Vimu Z1 Mini
- MCU: ESP32-S3, 16 MB flash, 8 MB PSRAM
- ASIC: one BM1746, Zcash Equihash 200,9
- Board version: 810
- Hostname: `z1mini`
- Device model: `Z1MINI`
- Display: TDisplayS3
- Ethernet: W5500, plus Wi-Fi
- Voltage regulator: ISL68127
- Fan controller: EMC2302, two fans
- Stock project `esp-miner`, app version `1`, ESP-IDF v5.5.3, compiled 11 Dec 2026
- Running partition: `factory`
- Stock settings: 850 MHz, 880 mV
- `/api/system/asic`: defaultFrequency 800, defaultVoltage 780, absMaxFrequency 925, absMinVoltage 700, absMaxVoltage 1200
- frequencyOptions: 700, 800, 815, 850, 900, 925
- voltageOptions: 780, 800, 810, 820, 830, 850, 870, 880, 900

## Pin map, all unknown

Record each item from the dump, a schematic, or a continuity check. Do not guess from Bitaxe, NerdQAxe, LilyGO T-Display-S3, or the unrelated BM1746N1 ESP32 board.

- I2C SDA / SCL for ISL68127, EMC2302, and any temperature sensor
- ISL68127 I2C address, enable GPIO, enable polarity, and PMBus rail / phase mapping
- BM1746 UART TX / RX, UART number, reset GPIO, reset polarity
- BM1746 level shifting, if the ASIC I/O is not 3.3 V
- W5500 SPI SCLK / MOSI / MISO / CS, plus optional RST and INT
- TDisplayS3 data, WR, CS, DC, RST, RD, power, and backlight pins
- Buttons, if any
- Any ASIC power-enable GPIO separate from ISL68127

LilyGO T-Display-S3 modules use a published pinout. That pinout is evidence for the module, not for this miner, until the dump or schematic shows the Z1 Mini uses the same wiring.

NerdQAxe W5500 and TDisplayS3 drivers can be ported after the Z1 Mini pins match or are substituted. Their current pin tables must not be copied in as board 810 defaults.

## ASIC and mining protocol

- BM1746 chip ID / detect sequence
- UART baud rates for enumerate and run
- Job frame layout, nonce / solution frame layout, CRC
- How a 140-byte Zcash PoW header and 32-byte nonce are sent to the chip
- How a 1344-byte Equihash solution is returned
- PLL / frequency register programming for the observed MHz table
- Whether the stock firmware uses the BM13xx `55 AA` framing or a different BM1746 framing

Public Zcash consensus values are already in `components/equihash`. They do not replace the chip protocol.

## Power, fans, Ethernet, display

- ISL68127 init sequence used by stock firmware
- EMC2302 I2C address confirmation, currently assumed as the ESP-Miner default `0x2F` only after the dump
- Fan tach wiring for the two fans
- Temperature sensor part and address
- W5500 bring-up order versus the display. Stock Ethernet boot-looped about 18.6 s after boot with `spi_master: setup_dma_priv_buffer: Failed to allocate priv RX buffer`, then `LoadProhibited` at `EXCVADDR 0x00000000`. Internal free heap was about 13 KB. The dump should show SPI DMA, heap, and Ethernet buffer settings.
- Display driver init and rotation
- Partition table versus this tree's inherited ESP-Miner layout. Stock ran from `factory`.

## Firmware strings worth extracting

- Board table for version 810
- GPIO init for I2C, UART, SPI, LCD
- ISL68127, EMC2302, W5500, TDisplayS3, BM1746
- Pool / stratum code for Zcash
- Heap and Ethernet DMA configuration related to the boot-loop

## After the dump

1. Fill the board 810 pin map only with assignments the dump or schematic actually shows.
2. Port W5500, TDisplayS3, and EMC2302 bring-up using those pins.
3. Write the ISL68127 driver against the observed address and enable pin.
4. Implement the BM1746 driver from dump evidence, using public Zcash consensus rules for header and solution sizes.
5. Keep Honey Badger Z1 branding. Preserve upstream license notices.
6. Build, then test on hardware. Until that test, this firmware stays not ready to flash.
