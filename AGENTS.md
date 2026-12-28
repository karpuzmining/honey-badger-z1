# Honey Badger Z1 development notes

Honey Badger Z1 is Ryan's Honey Badger firmware project for the Vimu Z1 Mini. The starting tree is imported from bitaxeorg/ESP-Miner and rebranded. Z1 Mini board support is incomplete.

## Current status

- Target device: Vimu Z1 Mini, board version 810
- ASIC: one BM1746, Zcash Equihash 200,9
- MCU: ESP32-S3, 16 MB flash, 8 MB PSRAM
- Board 810 pin map is filled from the stock flash image
- BM1746 mining, Zcash stratum, and full W5500 networking are still unfinished
- ISL68127 detection is implemented; core voltage is not raised
- Public Zcash Equihash 200,9 constants are in `components/equihash`
- This tree still contains inherited ESP-Miner Bitaxe SHA-256 board support
- Do not treat that inherited support as Z1 Mini support
- Do not flash a miner from this tree
- Use only GPIO assignments recovered from the stock dump or a schematic

## Layout

The repository layout is the ESP-Miner layout:

- `main/` firmware application
- `main/http_server/axe-os/` web UI
- `components/` ASIC, stratum, Equihash constants, and libraries
- `configs/` inherited Bitaxe NVS configs
- `doc/upstream-esp-miner.md` original ESP-Miner readme
- `doc/z1-mini-source-investigation.md` NerdOS and BM1746 source review
- `doc/z1-mini-flash-dump.md` questions the USB flash backup must answer
- `doc/z1-mini-board-810.md` board 810 scaffolding notes

## Build

Use ESP-IDF 6.x, Node.js, and recursive submodules, then:

```bash
idf.py build
./merge_bin.sh ./honey-badger-z1-merged.bin
```

The firmware image name is `honey-badger-z1.bin`.
