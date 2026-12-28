# Honey Badger Z1 development notes

Honey Badger Z1 is Ryan's Honey Badger firmware project for the Vimu Z1 Mini. The starting tree is imported from bitaxeorg/ESP-Miner and rebranded. Z1 Mini board support is still to be added.

## Current status

- Target device: Vimu Z1 Mini, board version 810
- ASIC: one BM1746, Zcash Equihash
- MCU: ESP32-S3, 16 MB flash, 8 MB PSRAM
- This tree still contains inherited ESP-Miner Bitaxe SHA-256 board support
- Do not treat that inherited support as Z1 Mini support
- Do not flash a miner from this starting tree

## Layout

The repository layout is the ESP-Miner layout:

- `main/` firmware application
- `main/http_server/axe-os/` web UI
- `components/` ASIC, stratum, and libraries
- `configs/` inherited Bitaxe NVS configs
- `doc/upstream-esp-miner.md` original ESP-Miner readme

## Build

Use ESP-IDF 6.x, Node.js, and recursive submodules, then:

```bash
idf.py build
./merge_bin.sh ./honey-badger-z1-merged.bin
```

The firmware image name is `honey-badger-z1.bin`.
