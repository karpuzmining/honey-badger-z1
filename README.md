# Honey Badger Z1

Honey Badger Z1 is Ryan's Honey Badger firmware project for the Vimu Z1 Mini. It starts from the open-source ESP-Miner firmware tree and is maintained as Honey Badger work by Karpuz Mining.

This repository is the starting tree. Z1 Mini board support is still to be added. The firmware in this tree does not yet run the Vimu Z1 Mini.

The existing Honey Badger firmware for the Canaan Avalon Nano 3S lives at [karpuzmining/honey-badger](https://github.com/karpuzmining/honey-badger). That project is a separate codebase. Honey Badger Z1 is a new ESP-Miner-based tree for the Z1 Mini.

## Base

The source was imported from upstream [bitaxeorg/ESP-Miner](https://github.com/bitaxeorg/ESP-Miner) at commit `9e635c89bc79db466e5b6ba144cc0fd3f255bed7` (`master`, 23 Dec 2026).

[karpuzmining/ESP-Miner](https://github.com/karpuzmining/ESP-Miner) is an unmodified fork of that same project, last updated at `3e89226bec18dea429c09c2bc41def30603ecf04` on 24 Nov 2026. It has no unique commits, no Zcash support, and no Z1 Mini support, so the current upstream tree is the base.

The NerdQAxe lineage ([shufps/ESP-Miner-NerdQAxePlus](https://github.com/shufps/ESP-Miner-NerdQAxePlus)) is also ESP-Miner-derived Bitcoin SHA-256 firmware. It does not add BM1746 or Equihash support, so it was not used as the base.

The original ESP-Miner readme is kept at [doc/upstream-esp-miner.md](doc/upstream-esp-miner.md).

## Target hardware

Known from the stock firmware and serial log on the Vimu Z1 Mini Ryan just received:

| Item | Observed value |
| --- | --- |
| Device | Vimu Z1 Mini |
| MCU | ESP32-S3 |
| Flash | 16 MB |
| PSRAM | 8 MB |
| ASIC | one BM1746, Zcash Equihash |
| Board version | 810 |
| Hostname | `z1mini` |
| Ethernet | W5500 |
| Wi-Fi | present |
| Display | TDisplayS3 |
| Voltage regulator | ISL68127 |
| Fan controller | EMC2302 |
| Stock project name | `esp-miner` |
| Stock app version | 1 |
| Stock build date | 11 Dec 2026 |
| Stock ESP-IDF | v5.5.3 |
| Stock banner | `zec*miner` |
| Observed clocks | 850 MHz, 880 mV core |
| Observed pool | `zec.heliospool.com` |

On Ethernet, the stock firmware boot-looped about 18.6 seconds after boot with `spi_master: setup_dma_priv_buffer: Failed to allocate priv RX buffer`, then Guru Meditation `LoadProhibited`, `EXCVADDR 0x00000000`. On Wi-Fi it stayed up and mined.

No published Vimu Z1 Mini source was found. This tree does not include a board 810 definition, a BM1746 driver, Equihash mining, W5500 Ethernet bring-up, TDisplayS3 pin mapping, or ISL68127 control.

## What this tree currently contains

The imported ESP-Miner tree still builds as ESP32-S3 firmware for Bitaxe-class SHA-256 boards. That inherited board support is the upstream starting point. It is not Z1 Mini support.

Honey Badger Z1 branding in this starting tree:

- Project and firmware image name: `honey-badger-z1`
- Default hostname: `hb-z1`
- Web UI title: Honey Badger Z1
- BLE setup name prefix: `HB-Z1-`
- Firmware update checks look at [karpuzmining/honey-badger-z1](https://github.com/karpuzmining/honey-badger-z1) releases

## Still missing for Z1 Mini support

- Board version 810 hardware definition, including the actual pin map
- BM1746 ASIC driver and Equihash / Zcash job handling
- Zcash pool / stratum support
- W5500 Ethernet support, including the stock Ethernet boot-loop
- TDisplayS3 display bring-up for this board
- ISL68127 voltage regulator control
- EMC2302 fan wiring confirmation for this board
- A firmware image that has been built and tested for the Z1 Mini

Do not flash this starting tree onto a Z1 Mini. It is not board support for that miner.

## Build

This tree inherits the ESP-Miner ESP-IDF build. Upstream currently expects ESP-IDF 6.x, Node.js, and the git submodules.

```bash
git clone --recursive https://github.com/karpuzmining/honey-badger-z1.git
cd honey-badger-z1
idf.py build
./merge_bin.sh ./honey-badger-z1-merged.bin
```

The stock Z1 Mini firmware was built with ESP-IDF v5.5.3. Matching that older IDF is a later porting task.

## License and attribution

Honey Badger Z1 is licensed under the GNU General Public License v3.0, inherited from ESP-Miner. See [LICENSE](LICENSE).

ESP-Miner is maintained by OSMU / bitaxeorg and its contributors. The NerdQAxe firmware lineage is related ESP-Miner work by shufps and contributors. Keep those notices with any redistribution.

The display font in the inherited tree is Portfolio 6x8 from [int10h.org](https://int10h.org/oldschool-pc-fonts/) by VileR.

Honey Badger is Ryan's firmware brand. This project is not Ix Tech firmware and is not Vimu stock firmware.
