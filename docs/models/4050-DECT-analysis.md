# FRITZ!Box 4050: DECT hardware and port plan

Status: **port prepared, nothing runs yet** (2026-12-15). This document holds only facts from public
sources (OpenWrt) and the questions sent to the clean room. Chip facts arrive as `[CR 4050/A-NNNN]`
answers and are added here in our own words when they come.

## 1. Why this box is different

Every box openDECTcell supports so far has a Dialog SC144xx DECT chip running AVM's `441` STUB
family. The 4050 carries a **DSP Group DCX81** (reported by the box's owner, to be confirmed by
`[CR 4050/A-0001]`). The only DCX81 facts in this repository are:

| Fact | Source |
|---|---|
| The vendor loader selects the family `DCX81` by file name: first-level load address 0xA0000, STUB patch area of 50 bytes at 0x400000, different loader flags | `docs/stub-image-format.md` §1 (*analysed*, 7520 FRITZ!OS 08.25 loader) |
| The chip starts by sending `HELLO DCX81`; the host answers `11 BA 5E BA`, then a 4-byte length and the data; stage 1 has no XOR check | `docs/stub-loader-protocol.md` §4 (*analysed*, same loader) |

Both come from the 7520's loader, not from a 4050. Whether the 4050's firmware speaks the same mail
protocol as the `441` STUB is **unknown** and decides the size of the port (§5).

## 2. Platform (public)

Source: OpenWrt `target/linux/qualcommax/dts/ipq5018-fritzbox-4050.dts` (main branch, read
2026-12-15). *Observed in the OpenWrt source*, not on hardware.

| Item | Value |
|---|---|
| OpenWrt target | `qualcommax/ipq50xx` (arm64) |
| SoC | Qualcomm IPQ5018 |
| `board_name` / DT compatible | `avm,fritzbox-4050` |
| Console UART | `blsp1_uart1`, pins GPIO20/21 (`blsp0_uart0` function), 115200 8N1 |
| DECT button | GPIO17, active low (`gpio-keys`, label `dect`) |
| DECT LED | bit 3 of a 74HC595 shift register (spi-gpio on GPIO46/18/40), LED function `dect` |
| Flash | SPI-NAND: `urlader` 0x0 (5.25 MiB, ro), `nand-tffs` 0x540000 (8 MiB, ro), `fit0`, `fit1`, `ubi` |
| DECT chip node, audio/TDM node | **none** in the DTS |

### 2a. Observed on the owner's box (2026-12-15)

*Observed on hardware*, read-only, OpenWrt SNAPSHOT r39371-bce80a4b28, kernel 6.18.67, package
manager `apk`. The box had booted OpenWrt, so the pins show what the AVM boot loader (`urlader`) and
OpenWrt left behind, not what FRITZ!OS sets at run time.

| Item | Value |
|---|---|
| `board_name` | `avm,fritzbox-4050` |
| RAM | 430 MiB usable |
| MTD | mtd0 `urlader`, mtd1 `nand-tffs`, mtd2 `fit0`, mtd3 `fit1`, mtd4 `ubi` (as in the DTS) |
| UARTs | only `ttyMSM0` (`serial@78af000`, console). `serial@78b0000` is in the DT but `disabled` |
| Other buses | `spi@78b5000` and `i2c@78b7000` in the DT, both `disabled`; no audio, LPASS or TDM node |
| LED | `/sys/class/leds/green:dect` (74HC595 bit 3) |
| `urlader` strings | contains `dect` and `wlan_dect_configs`; `nand-tffs` has no plain-text `dect` string (TFFS is not plain text) |

GPIOs not claimed by any OpenWrt driver but left in a non-default state (function numbers mapped
with mainline `drivers/pinctrl/qcom/pinctrl-ipq5018.c`):

| GPIO | State | Possible meaning (*assumed*) |
|---|---|---|
| 10 | output, high | candidate for DECT reset (function 0 = GPIO; alt. functions blsp0_spi, blsp1_uart0, led0) |
| 44 | output, low | candidate for a DECT control line (alt. pwm2, xfem) |
| 2, 3 | function 7 (unnamed) | unknown |
| 19 | function 3 (`blsp1_i2c0`) | unknown |
| 42, 43 | function 5 (`xfem`) | probably Wi-Fi front-end, not DECT |
| 23-30 | GPIO input, pull-down | the IPQ5018 audio pins (rx/tx mclk, bclk, fsync, data); unmuxed under OpenWrt, so if the DCX81 uses the audio block, FRITZ!OS muxes them at run time |

None of this is confirmed; Q-4050-0004 and Q-4050-0005 decide it. Packages for this box must be
built against this exact snapshot (kernel module vermagic), with the OpenWrt SDK of
`qualcommax/ipq50xx`.

Open on the platform side:
- No pins of the DECT chip (reset, UART, PCM) are described in OpenWrt's DTS. On the 7520 the
  loader UART was the console UART; whether that holds here is `[CR Q-4050-0003/0004]`.
- Mainline Linux and OpenWrt have no driver for an IPQ5018 audio/TDM block. If speech and mails
  run over such a block, the kernel transport is new work comparable to `docs/pcm-tdm-ipq4019.md`.
- Factory DECT data: on the 7520 it sits at a fixed offset in an MTD partition; here the
  candidate is `nand-tffs` (AVM's TFFS on NAND), format unknown (`Q-4050-0008`).

## 3. Questions sent to the clean room

Record: `cleanroom-record-4050/questions/` (outside this repository).

| No. | Topic |
|---|---|
| Q-4050-0001 | Inventory: image, GPL release, SoC, chip marking |
| Q-4050-0002 | DECT firmware files: names, sizes, format, family selector |
| Q-4050-0003 | Firmware load path and handshake |
| Q-4050-0004 | GPIOs to the DECT chip |
| Q-4050-0005 | Host-chip bus (SoC block, clocking, frame layout) |
| Q-4050-0006 | Control-channel framing vs. the 441 STUB |
| Q-4050-0007 | Mail set vs. `docs/stub-api.md` |
| Q-4050-0008 | Factory data location and hand-over |
| Q-4050-0009 | Speech path and codec |

## 4. What the port touches (per AGENTS.md §1b)

| Piece | Work | Shared with other boxes? |
|---|---|---|
| `boards/avm,fritzbox-4050` | New profile (draft exists, values marked `TODO`) | no |
| Kernel | New module `kmod-opendectcell-ipq50xx` (`kernel/opendectcell_ipq50xx.c`): board table, reset/strap, transport | no (new target) |
| `dect-fwload` | The DCX81 start handshake in `src/fwload/loader.c`, chosen by family, so `441` uploads stay byte-identical | **yes**: needs a test that the 441 path is unchanged |
| `tools/dect-fw-extract.py` | Read the 4050 image format, know its firmware hashes | yes (additive) |
| Packaging | `TARGET_qualcommax_ipq50xx` in `openwrt/net/opendectcell/Makefile`, new kmod package | yes (additive) |
| `dect-stubd` | Only if framing differs (Q-0006); a board key, never a build flag | yes |
| `libopendectcell` | **Not touched.** If the mail set differs (Q-0007), open an issue with the evidence | yes |

## 5. Gates for this port

| Gate | Pass condition | Depends on |
|---|---|---|
| P0 | Clean-room answers Q-0001…0009 in | analysis side |
| P1 | Firmware uploads and the chip answers (start handshake completes) | Q-0002/0003/0004 |
| P2 | Mails visible on the host-chip bus | Q-0005/0006, new kernel transport |
| P3 | Mail set confirmed compatible, or the gap documented in an issue | Q-0007 |
| P4 onward | The existing G3-G7 of `ROADMAP.md` (radio, registration, calls) | P1-P3 |

Decision point after P0: if the DCX81 firmware does **not** speak the 441 mail protocol, the port
needs a second chip-interface layer in `dect-stubd`; that has to be agreed with the maintainers
before any code is written.

## 6. Hardware tests

All on the owner's box (OpenWrt at `10.10.0.157`), run by the owner from test cards. The radio
stays parked unless a test explicitly agrees to transmit (AGENTS.md §6).
