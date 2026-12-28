<p align="center">
  <img src="docs/honey-badger-logo.png" alt="Honey Badger logo" width="220">
</p>

<h1 align="center">Honey Badger Z1</h1>

<p align="center">
  Open source firmware for the Vimu Z1 Mini Zcash miner, based on ESP-Miner.
</p>

Honey Badger Z1 is an open source firmware project for the Vimu Z1 Mini, a home Zcash miner built around one BM1746 and Equihash 200,9. The goal is a Honey Badger build that people can read, build, and improve, starting from the open source [ESP-Miner](https://github.com/bitaxeorg/ESP-Miner) tree.

This repository is the starting point. Board 810 support is still in progress, and the firmware here is not ready to flash onto a Z1 Mini.

Honey Badger for the Canaan Avalon Nano 3S is a separate project: [karpuzmining/honey-badger](https://github.com/karpuzmining/honey-badger). Honey Badger Z1 is its own ESP-Miner-based tree for the Z1 Mini. It is not Ix Tech firmware and it is not Vimu stock firmware.

## Base

The source was imported from upstream [bitaxeorg/ESP-Miner](https://github.com/bitaxeorg/ESP-Miner) at commit `9e635c89bc79db466e5b6ba144cc0fd3f255bed7`.

The original ESP-Miner readme is kept at [doc/upstream-esp-miner.md](doc/upstream-esp-miner.md).

## Target hardware

| Item | Observed value |
| --- | --- |
| Device | Vimu Z1 Mini |
| MCU | ESP32-S3 |
| Flash | 16 MB |
| PSRAM | 8 MB |
| ASIC | one BM1746, Zcash Equihash 200,9 |
| Board version | 810 |
| Hostname | `z1mini` |
| Ethernet | W5500 |
| Wi-Fi | present |
| Display | T-Display-S3, 320x170 |
| Voltage regulator | ISL68127 |
| Fan controller | EMC2302 |
| Stock firmware | ESP-Miner, version 1, ESP-IDF v5.5.3 |

## Status

The imported tree still builds as ESP32-S3 firmware for Bitaxe-class SHA-256 boards. That is the upstream starting point, not Z1 Mini support.

Still to do for the Z1 Mini:

- Board version 810 hardware definition and pin map
- BM1746 driver and Equihash job handling
- Zcash stratum support
- W5500 Ethernet support
- T-Display-S3 bring-up for this board
- ISL68127 and EMC2302 control
- A firmware image built and tested on the Z1 Mini

Do not flash this tree onto a Z1 Mini.

## Build

This tree inherits the ESP-Miner ESP-IDF build.

```bash
git clone --recursive https://github.com/karpuzmining/honey-badger-z1.git
cd honey-badger-z1
idf.py build
```

## License

Honey Badger Z1 is licensed under the GNU General Public License v3.0, inherited from ESP-Miner. See [LICENSE](LICENSE).

ESP-Miner is maintained by OSMU / bitaxeorg and its contributors. Keep those notices with any redistribution.
