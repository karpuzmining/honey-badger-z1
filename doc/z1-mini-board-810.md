# Board 810 scaffolding

Board model `810` is the Vimu Z1 Mini. The firmware now recognizes that identity. It does not yet drive the board.

## Known without a pin map

- Family name `Z1MINI`
- One BM1746
- EMC2302 present, two fans
- ISL68127 present
- W5500 Ethernet present
- TDisplayS3 present
- Observed ASIC frequency and voltage tables

## Intentionally unset

`Z1_MINI_PINS` leaves I2C, display, and accessory pins null. Selecting board 810 therefore:

- skips inherited Bitaxe ASIC reset and UART pins
- skips I2C, regulator, and fan-controller transactions
- leaves the BM1746 stub returning zero chips
- keeps the existing warning that this image is not ready to flash

Default NVS `boardversion` remains `000`, so CI and the inherited Bitaxe build path stay unchanged unless board 810 is selected.

## Files

- `main/device_config.h` board 810 entry
- `main/device_pins.h` `Z1_MINI_PINS`
- `components/asic/bm1746.c` stub driver
- `main/power/ISL68127.c` stub regulator
- `components/equihash` public Zcash Equihash 200,9 constants
