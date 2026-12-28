# Z1 Mini source investigation

This note records what was checked before adding board 810 scaffolding to Honey Badger Z1. The miner was not contacted. No flash dump was available.

## Decision on the firmware base

Keep the current tree, imported from [bitaxeorg/ESP-Miner](https://github.com/bitaxeorg/ESP-Miner). Do not rewrite the repository onto NerdQAxePlus or nerd-os-rs.

Stock firmware observations that point at the NerdOS lineage:

| Observation | Match |
| --- | --- |
| Recovery page title `Nerd*OS Recovery` | Present in `shufps/ESP-Miner-NerdQAxePlus` and `shufps/nerd-os-rs` |
| Log tag `nerdqaxe+` when setting ASIC voltage | `ESP-Miner-NerdQAxePlus` board tag in `main/boards/nerdqaxeplus.cpp` |
| Project name `esp-miner` | Shared by ESP-Miner, NerdQAxePlus, and nerd-os-rs |
| Banner `zec*miner`, web UI title `Zxus Dashboard`, device model `Z1MINI`, board 810 | Not present in the public NerdOS trees |

Public NerdOS trees are Bitcoin SHA-256 firmware. They do not contain BM1746, Equihash, board 810, or ISL68127.

Useful NerdOS pieces, all GPL-3.0, to port later after the pin map is known:

- W5500 Ethernet (`main/network/w5500.cpp` in NerdQAxePlus; `components/rust_core/src/drivers/w5500.rs` in nerd-os-rs)
- TDisplayS3 panel driver
- EMC2302 fan controller (already present in this ESP-Miner tree as well)
- Dual-fan control

NerdOS voltage control uses TPS53647 / TPS53667, not ISL68127. Those drivers are not a drop-in for the Z1 Mini regulator.

nerd-os-rs is a Rust rewrite on ESP-IDF 5.3. The stock Z1 Mini image was built with ESP-IDF v5.5.3 and still emits the C log tag `nerdqaxe+`, so the running firmware is closer to the C/C++ NerdQAxePlus line than to nerd-os-rs. That still does not make NerdQAxePlus a better whole-tree base: this repository is already a branded ESP-Miner import, and neither NerdOS tree can mine Zcash.

Do not copy NerdOS GPIO maps onto board 810. Those maps belong to NerdAxe / NerdQAxe / Q137x boards.

## BM1746 protocol reference

Repository: [TDX33029/BITMAIN-S19-S21-Z15-Firmware](https://github.com/TDX33029/BITMAIN-S19-S21-Z15-Firmware)

Provenance stated by the repository: decompilation artifacts of Bitmain S19 / S21 / Z15 firmware, including BM1746 material reconstructed from Antminer Z15 firmware. The tree contains original root filesystems, Ghidra projects, reversed functions, rewritten C, and an `esp32_bm1746` driver.

License: none. GitHub reports `license: null`. There is no LICENSE file. The README is a one-line description of decompiled Bitmain firmware.

Usable here:

- The repository may be read as a pointer that a BM1746 UART protocol exists and that Z15-class hardware used BM1746 for Equihash.
- Public Zcash consensus rules from the Zcash Protocol Specification are independently usable.

Not usable here:

- Do not copy decompiled Bitmain firmware, rewritten cgminer, register maps, or the reconstructed ESP32 BM1746 driver into this GPL-3.0 tree.
- Do not copy the `esp32_bm1746` GPIO map. That map is for a different BM1746N1 development board with a classic ESP32, not the Vimu Z1 Mini ESP32-S3.
- Absence of a license means the default is all rights reserved. Publishing those files in this repository would not be allowed.

No other public GPL BM1746 driver with a clear license was found during this investigation. Bitmain cgminer trees that mention Zcash hardware either lack BM1746 support in the public master branch checked, or themselves have no license.

## What this tree adds now

- Board 810 / `Z1MINI` / BM1746 identity, with every GPIO left unset
- Observed frequency and voltage tables from `/api/system/asic`
- A BM1746 stub that refuses to mine
- Public Equihash 200,9 and Zcash header constants
- An ISL68127 stub that does not touch I2C
- Guards so selecting board 810 does not drive inherited Bitaxe reset, UART, enable, or I2C pins

The flash dump still has to answer the pin map, ASIC protocol, regulator address, Ethernet pins, and display wiring. See [z1-mini-flash-dump.md](z1-mini-flash-dump.md).
