# FRITZ!Box 4050: DECT hardware and port plan

Status: **first version: handsets register; internal calls and SIP calls in and out carry speech (G.722); narrowband calls connect but were silent on the one handset tried (§2m); three calls at once not tested** (2026-12-27, §2k-§2m). This document holds only facts from public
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

## 2b. Chip facts from the clean room (FRITZ!OS 08.51)

All *analysed* statically by the analysis side, nothing yet observed on hardware unless marked.

| Topic | Fact | Source |
|---|---|---|
| Chip | DSP Group DCX81; most of its DECT stack is in mask ROM, the uploaded files are patch code | `[CR 4050/A-0001/0002]` |
| Firmware | `dectfw_firstlevel_DCX81_fast.hex` (flat, 8,572 bytes at 0xA0000, SHA-256 `219792bd…2ed5`), `dectfw_secondlevel_DCX81.hex` (70,621 bytes, 0xA0000…0x508DC7, SHA-256 `a4ff5039…1132`); a production-test second level is not used | `[CR 4050/A-0002]` |
| Mode word | 0x120 (low byte 0x20 goes into TLV tag 7) | `[CR 4050/A-0002/0003]` |
| Load UART | `serial@78b0000` (ttyMSM1), TX GPIO 11, RX GPIO 12; not used after loading | `[CR 4050/A-0003]` |
| Load protocol | banner `HELLO DCX81`, then the 441 stage 2 at 460800; see `docs/stub-loader-protocol.md` §4 | `[CR 4050/A-0003]` |
| Reset | GPIO 44, low = reset; hold 10 ms, settle 15 ms; no strap, no IRQ, no power or clock enable | `[CR 4050/A-0004]` |
| Bus | LPASS PCM at 0x0A3C0000 (size 0x23014, GIC SPI 27); 8 kHz, 16-bit slots, short frame sync; **the host (LPASS secondary/TX interface) is clock master**, the chip is slave (mode bit 0 = 0); 8 slots and delay 0 assumed, giving a 1.024 MHz bit clock | `[CR 4050/A-0005/0010]` |
| Bus pins | bit clock 24, frame sync 25, data chip→SoC 26, TX clock 28, TX sync 29, data SoC→chip 30; MCLK pins 23/27 held low | `[CR 4050/A-0004]` |
| Control channel | in a TDM control slot: 0xAA, sequence byte, 16-bit LE length (≤ 0xFB), body, 16-bit LE sum; mail header length/src/dst/primitive; same scheme as the 441 STUB | `[CR 4050/A-0006]` |
| Mail set | 0xF600, 0xFFF2, 0x015B, 0x022C, 0x0153, 0x0169, 0x0157 exist with the same ids; extra ULE/HAN-FUN and over-the-air update primitives | `[CR 4050/A-0007]` |
| Factory record | prom config type 1, TLV, replaced into the 50-byte window at 0x400000; RFPI placeholder "0270" built from `maca` as on the 441 boxes | `[CR 4050/A-0008]` |
| Factory location | `urlader` (OpenWrt `/dev/mtd0`) offset 0x480000, header `02 01 00 0b` (11 bytes) | *observed on hardware* 2026-12-15, `chosen/wlan_dect_configs` = 0x480000, 0x480800, 0x484000, 0x488000 |
| Speech | up to 7 voice slots plus the control slot, 16-bit linear PCM | `[CR 4050/A-0009]` |

Correction to §2a: GPIO 10 is not the DECT reset; GPIO 44 is (it was driven low under OpenWrt, so the
chip is held in reset).

Still open: slot count and which slot is control or voice; the stage-2 length byte order (assumed big-endian,
as on the 441 family); whether the ROM reads the bring-up mails' parameters as the 441 STUB does; which
mail carries a call's voice slot (0x0230 or 0x0244/0x0245).

## 2c. The load UART under stock OpenWrt (2026-12-15)

The owner's box runs OpenWrt SNAPSHOT r39407-e526d44ff3 since 2026-12-15 (kernel 6.18.67, package hash
`3e94c294…ab09`, the same as the SDK of that day), so modules built with that SDK load.

`serial@78b0000` cannot be brought up from a module on that kernel:
- the kernel has no `CONFIG_OF_DYNAMIC`, so the node's `status` cannot be changed at run time;
- mainline `drivers/tty/serial/msm_serial.c` (v6.18) takes the port number from the `serialN` alias
  and otherwise counts from 0. The DT has only `serial0` (the console), so a second port created by
  hand would get number 0 and overwrite the console's port structure before failing.

Ways forward: (a) an OpenWrt image whose DTS enables `serial@78b0000` on GPIO 11/12 with a `serial1`
alias (and later describes the DECT reset and the LPASS PCM block); (b) a polled UART inside
`kmod-opendectcell-ipq50xx` with its own device node, which also needs a second transport in
`dect-fwload`. (a) is preferred: the PCM transport needs DT resources (LPASS clocks, pins) anyway.

Done on 2026-12-16 with (a): `openwrt/target/qualcommax-fritzbox-4050-dect-uart.patch` on the same
OpenWrt commit. With that image the box has `ttyMSM1` at `78b0000`, GPIO 11/12 are muxed to
`blsp1_uart0`, and the console is unchanged.

## 2d. First uploads (2026-12-16)

- After the reset is released, GPIO 12 goes high and the chip sends `00 'HELLO DCX81' 00` at 9600
  baud. 19200 to 115200 give only framing errors (zeros).
- `dect-fwload` first failed because the non-blocking UART returned `EAGAIN` on the 8.5 KB first
  level at 9600 baud. That was taken as a protocol error, and the loader waited for a banner again
  without a reset. `dev_write` now waits for room (`POLLOUT`, 15 s) instead. 441 uploads did not hit
  this path.
- With that fix, three runs in a row passed on the first attempt. Stage 1 took about 9 s at 9600, then
  stage 2 at 460800 got STX, ACK and a matching XOR. Factory record from `mtd0` 0x480000: 3 TLVs patched,
  tag 7 = 0x20.
- After loading, nothing arrives on `ttyMSM1`, as the CR says. GPIO 24/25/26 (TDM CLK/FS/data) show
  **no edges** for 30 s, sampled as TLMM inputs at about 350 kS/s through the GPIO character device.
  That is expected: on the 4050 the host is TDM master, and the vendor's loader skips its FS/CLK
  check (mode bit 0 = 0, no FPGA file). The clock only starts when LPASS runs as master
  [CR 4050/A-0010]. Register-level bring-up asked in Q-4050-0011.
- After every test the chip was held in reset again (GPIO 44 low).

## 2e. LPASS as TDM master (2026-12-16)

`kernel/opendectcell_ipq50xx.c` has a bench interface in debugfs (`opendectcell/tdm`: `start`/`stop`;
`opendectcell/pins`: samples the TLMM inputs of GPIO 24-26/28-30 for 200 ms). `start` follows
[CR 4050/A-0011]:
- GCC clocks through the clock framework, release of the LPASS BCR;
- LPASS clock init with both PLLs and the power switch;
- 1.024 MHz on the secondary root, mux secondary master / primary slave;
- PCM/TDM words for 8 slots, delay 0, no DMA;
- pins 24-30 to function 1.

| Test | GPIO 24 / 28 (CLK) | GPIO 25 / 29 (FS) | GPIO 26 (data chip→SoC) |
|---|---|---|---|
| Chip in reset, LPASS off | no edges | no edges | no edges |
| Chip in reset, LPASS started | ~633 k edges/s, 50 % high | ~10.9 k edges/s | no edges |
| STUB loaded, LPASS off | no edges | no edges | no edges |
| STUB loaded, LPASS started | ~634 k edges/s | ~10.9 k edges/s | **~116 k edges/s, 51 % high**, steady over 6 s |

Sampling ran at about 700 kS/s, so the 1.024 MHz clock shows up aliased and the 1-bit FS pulse is
partly missed. Both fit 1.024 MHz / 8 kHz. The RX and TX clock pins carry the same signal, so they are
tied together on the board. The audio PLL locks; the digital PLL reports no lock and is not used for
the bit clock. The NOC QoS writes were not needed.

So the STUB starts sending on the bus as soon as the host clocks it. Next comes RX/TX DMA, to read the
control slot and check the 0xAA framing [CR 4050/A-0006].

## 2f. RX capture: the control slot (2026-12-16)

`echo "capture <ms>" > opendectcell/tdm` runs write-DMA 0 with the A-0011 §5 values (control
0x00C6100E, 2 × 512-byte ping-pong, buffer register 255, period register 127) and polls its position
instead of taking the interrupt. The data comes out of `opendectcell/rx`.

- **The DMA must be armed while the interface is in reset**, as in AVM's start order. Armed on a
  running interface, its position never moved and the buffer stayed untouched. With the primary taken
  through reset around the set-up, it runs at once: 75 halves in 300 ms, raw interrupt status 0x8000
  (period).
- Kernel memory (`dma_alloc_coherent`, physical 0x4Fxxxxxx) and the LPASS low-power memory 0x0A250000
  both work (the bench now uses kernel memory only). No XPU block and no NOC QoS write was needed on
  this box.
- The sample order assumed in A-0011 (little-endian, slot 0 in the low half of the first word) gives a
  consistent frame.

Frame content, 8 × 16-bit slots, as LE words (chip in reset: all zero):

| Slot | 0 | 1-3 | 4 | 5 | 6-7 |
|---|---|---|---|---|---|
| Content | **control**, idle 0xFFFF | 0xFEFE | linear samples around 0x01EF (audio channel at rest, *assumed*) | 0x4008 | 0x0000 |

The first frames after the clock starts are all 0xFFFF (slots 0-5), then the constant pattern above
within 2 ms. The 7520's frame has the same constants (0xFEFE, 0x4008, 0xFFFF idle), there with the
loop-back word in slot 4 (`docs/stub-pcm-control-channel.md`).

**Mails.** Reading slot 0 as a byte stream, **low byte first**, gives 0xAA-framed mails with correct
checksums and consecutive sequence numbers, without the host sending anything:

| Seq | L | Body (start) | Reading |
|---|---|---|---|
| 0 | 27 | `00 22 f1 ff 04 00 …` | primitive 0xFFF1, sub-command 4, to task 0x22 |
| 1 | 4 | `00 14 18 f6 00 01` | primitive 0xF618 to task 0x14 |
| 2 | 27 | `00 22 f1 ff 04 02 …` | 0xFFF1/4 again |
| 3 | 4 | `00 14 18 f6 00 01` | 0xF618 again |

That is the periodic status pair the 441 STUB sends (0xFFF1/4 then 0xF618), so the DCX81 STUB keeps
the 441 framing and at least these primitives [CR 4050/A-0006]. All four came within 7 ms, about 3.7 s
after the clock started; a second run gave the same four mails at the same time. The source task byte reads 0x00 here (0x23 on the 7520).

## 2g. Transmit and the contact mail (2026-12-16)

Both DMA channels are now armed in `start`, with the interfaces in reset, and keep looping: read-DMA 1
(control 0x1023200E) sends a TX ping-pong buffer of idle frames. Taking an interface through reset
later (as the first RX capture did) costs the chip its frame sync for a few seconds.
`capture <ms> tx=<slot> delay=<ms>` refills the TX halves so that one slot carries the bytes queued in
`opendectcell/txq`, two per frame, low byte first; the other control-slot frames are 0xFFFF.

- **TX works and keeps the slot order:** a constant 0x9234 in TX slot 5 comes back in RX slot 5 in every
  frame; in any other TX slot it does not. With bit 15 clear, RX slot 5 reads 0x4008. This is the
  loop-back slot (slot 4 on the 7520).
- **Idle fill:** with 0xFFFF in every TX slot the STUB stays silent (no status mails, RX slot 5 reads
  0xFFFF) and a mail start in slot 0 breaks off. With **0x0000** in the voice/loop-back slots (`fill
  0000`, the state of the undriven TX line before) the periodic mails come again, about 3.7 s after the
  clock starts.
- **Contact:** the 441 contact element (src 0x22, dst 0x02, primitive 0xF600, sequence 0; element
  `05 00 00 00 02 00 22 02 00 F6 1C 01`) in **TX slot 0** is answered about 11 ms later with **0xF601**
  (to task 0x14, 5 parameter bytes), the STUB build stamp **0xFFF2** (ASCII, to 0x22) and **0xF602**
  (to 0x14, 23 parameter bytes), with valid checksums and the sequence counting on. TX slots 1-7 get no
  answer. The parameter blocks carry box identity data and are not recorded here.

So the control slot is slot 0 in both directions, the host-to-STUB element is the 441 one without an
0xAA header, and the contact set (0xF600 → 0xF601, 0xFFF2, 0xF602) and the status pair (0xFFF1/4,
0xF618) are the 441 ones [CR 4050/A-0006]. The radio stayed off: no mail that starts the MAC was sent.

## 2h. /dev/dect0 transport and dect-stubd (2026-12-16)

`kernel/opendectcell_ipq50xx.c` now offers the 7520's PCM interface (uAPI v2, unchanged): `PCM_CONFIG`
(fixed 8 slots, 32 frames per block, delay 0, 2 halves), `PCM_STEP` (step 4 brings LPASS up, step 6
starts the servicing), `read()` of `dect_pcm_block` records, `write()` of whole frames, `poll()`,
`PCM_STATS`, `PCM_TX_FRAME`. A 1 ms hrtimer services the DMA halves in place of the interrupt. The
transmit template defaults to 0xFFFF in slot 0 and 0x0000 elsewhere (§2g).

`dect-stubd -c 8 -a txidle=0x00` (link mode, no `-g`, radio off) on the box:

- the control-slot search finds **tx 0, rx 0** (answer 0xF601) in its second pass. The first pass
  comes too early: the chip answers only once it has synced to the new clock, about 3.7 s after step 4;
- after contact: 0xFFF2, 0xF602, then the status pair 0xFFF1/0xF618 every 5 s;
- 30 s run: 27 mails, 0 sequence gaps, 0 checksum or framing errors; 7500 run-loop blocks, none lost
  (the 186 blocks dropped all fall into the pause between search passes, when nothing reads);
- load average 0.03.

Two `dect-stubd` changes were needed, both without effect on the other boards' defaults:

- the contact bursts of the search now fill the other slots with `-a txidle` (default 0xFF, as
  before) instead of a fixed 0xFF, and `-a txidle` is applied before the search;
- the search drops the transport's backlog before each contact. Without that, a backlog longer than
  the 160 ms window pushed the answer into the next slot's window and the search reported tx 1.

The board profile now carries `pcm_slots=8`, `pcm_txidle=0x00` and the reset line (GPIO 44); the init
script passes `pcm_txidle` on as `-a txidle=`.

## 2i. First radio run (2026-12-16, agreed with the owner)

`dect-stubd -c 8 -g -P @<random PIN file> -s "" -t 30 -a txidle=0x00,led=…` (base mode, registration
closed, no handset stores), then the chip back into reset:

- the control-slot search found tx 0 / rx 0 as before; after contact the daemon sent its bring-up set
  (0x0153, 0x0169, 0x0157 from task 0x14; 0x015B and 0x022C from 0x22);
- the STUB answered with one more **0xF602** right after the bring-up and one after the park, the
  pattern the 441 STUBs show (`docs/7412-spi-tdm-and-loader.md`);
- from the bring-up on, the periodic reports carry a new **0xF623** (14 parameter bytes) next to
  0xFFF1/0xF618, every 5 s, which the radio-off runs never showed;
- at -t the daemon queued the park (0x022C, 0x015B), which was on the wire 4 ms later; 41 mails,
  0 sequence gaps, 0 checksum errors, no block lost in the run loop;
- the dect-stubd park read-back did not run: it reads addresses of the 06.88 / 441 STUB and is only
  used for known builds. The daemon reports 0x015B and 0x022C as "not verified", as on the other
  boards (`docs/verification-gap.md`). After the run the chip was held in reset (GPIO 44 low), so the
  radio is off for certain.

**Not verified:** that the base actually beacons. No handset or DECT receiver was at hand, and the
0xF602/0xF623 parameters were not logged (they carry identity data).

## 2j. Packages and LuCI on the box (2026-12-16, radio off)

`opendectcell`, `kmod-opendectcell-ipq50xx` and `luci-app-opendectcell` built for
`qualcommax/ipq50xx` in the buildroot of the box's image (OpenWrt snapshot, kernel 6.18.67) and
installed with `apk add`, `enabled` left at 0:

- the package carries the board profile; the init script and `firmware.sh` find it through
  `/tmp/sysinfo/board_name`; `/dev/ttyMSM1` and the reset line's GPIO chip (`1000000.pinctrl`)
  are there;
- `firmware.sh status` reports both DCX81 files in `/etc/opendectcell/firmware` as `ok` against
  the profile's pins; the init script's `KNOWN_FW` now holds the two hashes too, so an enabled
  service would not refuse them;
- `/etc/init.d/opendectcell start` with `enabled=0` starts nothing: no `dect-stubd`, no procd
  instance, the chip stays in reset;
- the uci-defaults ran (PIN made, no getty on `ttyMSM1` to disable);
- uhttpd serves both views; the LuCI menu has Network > DECT and Status > DECT;
  `tests/test_luci_acl.py` passes. The pages were **not** opened in a browser (that needs the
  owner's login), so the ACL is checked by the test, not on the box.

The release script (`tools/release/build.sh qualcommax/ipq50xx`) knows the target, but needs a
release SDK with the 4050's load-UART DTS change (`openwrt/target/`), which no OpenWrt release
has yet.

## 2k. The owner's first service start, and restarts (2026-12-20/21)

The owner enabled the base in LuCI with handsets at hand (2026-12-20). From the log:

- the **first** start worked: firmware upload, control slot tx 0 / rx 0 in pass 2, bring-up mails
  sent, registration opened from LuCI; **a handset reached the base** ("connection up", C-plane
  contact, enrolment into record 0), so the base beacons. The registration was then rejected
  (no auth-failure note on the log line; a wrong PIN or a first attempt with 0000 look the same);
- 80 s later the service was restarted (Save & Apply). The daemon parked the radio and exited;
  every following `dect-stubd` (the restart and procd's respawns until its crash-loop limit) found
  **no control slot** in three passes. The init script does not boot a running chip again
  (`stub.second`), and closing `/dev/dect0` had taken LPASS down: a STUB that loses the bit clock
  never finds its frame sync again (bench, §2f).

Fix, tested on the box with the radio off (`dect-stubd` without `-g`/`-M`, so no bring-up mail):

- the kernel module keeps LPASS (bit clock, both DMA loops, idle frames from the template) running
  after `/dev/dect0` closes, and takes it down only when the chip goes into reset
  (`DECT_IOC_RESET 1`, so a fresh boot sees the old order), on the bench's `stop` or at unload.
  Before: run 2 found nothing. After: three runs in a row each reached the chip;
- with the clock kept, the search on runs 2 and 3 reported **tx 2**, rx 0: an answer to the
  slot-0 contact that came late enough to land in the slot-2 window. Mails sent in slot 2 go
  nowhere, the park included. The profile now fixes the control slot (`pcm_ctrl_slot=0`,
  `-T 0 -R 0`), and four runs in a row (fresh boot, then three restarts) each had the contact
  answered (2 answers, session up, 0 gaps).

Service path, radio on (agreed with the owner, 2026-12-21): `/etc/init.d/opendectcell start` uploaded
the firmware, `dect-stubd` took the given slot, the session came up and the bring-up mails went out
(`radio: up`, registration open); `restart` parked the radio (park mails on the wire 1 ms after
queueing, 57 mails, 0 gaps, 0 dropped blocks), and the new daemon was up again 1 s later with the
clock kept.

**First registration and first call (2026-12-21):**

- the handset registered (DSAA from the PIN, subscription stored in slot 1, TPUI assigned); the
  service then restarted on its own and the handset came back on the new daemon;
- the handset placed a call: authentication, cipher key to the chip and "link 1 ciphered"
  (0x0209) worked; the daemon assigned audio as on the 441 (0x0251 sel 1, 0x0230
  `{41 0002 00 00}`, then 0x022D on channel 1, no 0x0242 within 500 ms);
- **from the 0x022D on, the STUB sent no mail at all**: the C-plane link failed 7 s later (LAPC, no
  acknowledgement), and in the 3 minutes after that 66 contacts went unanswered (session: contacts
  69, answers 3, deaths 1). The PCM ran on without a fault (52782 blocks, 0 dropped, 0 errors);
- the park at the stop went to a silent chip, but the daemon still wrote `parked`, so `park_guard`
  left the chip out of reset. It was put into reset by hand afterwards.

Since then `dect-stubd` writes `parked` for a build it cannot read back only while the session is
up (the chip still answering); otherwise it logs "PARK NOT CONFIRMED" and the stop holds the chip in
reset. Not exercised on the box yet (it needs a silent chip). The DCX81's audio mails: §2l.

## 2l. The DCX81's audio mails (2026-12-21, from A-4050-0012)

What the stock host sends to connect a call's audio [CR 4050/A-0012]:

- **0x0251** `{link, selector, gain}`, then **0x0230** `{link, channel byte, slot mask LE16,
  wideband flag, extra}` at once, without waiting. The chip answers with **0x0242**
  `{link, channel, mask}`, which the host does not wait for.
- **0x022D is not part of the connect** on the DCX81: it sets a mute mode `{link, mode}`, 0x80 during a
  codec change.
- Ending a call: **0x0233** `{link}`, one parameter byte.
- Voice slots: each call takes the lowest free bit of a usable mask the stock telephony core hands
  over at run time; its value on the 4050, the TDM position of each PCM slot and the byte order of a
  sample are unknown.

Compared with what `dect-stubd` sent in the call of §2k (`0x0230 {link, 41, 02 00, 00, 00}`: the
question Q-4050-0012 misquoted it as five bytes; the log line leaves out the link):

- the 0x0230 layout matches; the wideband flag was 0 for a wideband call (channel byte 0x41);
- the daemon then sent **0x022D `{link, 00}`**, a mute-mode mail stock never sends at connect, and
  the STUB fell silent from there;
- the release sent 0x0233 `{link, 01}`, one byte more than stock.

So the 4050's board profile now sets `audio_opts=dcx81` (`dect-stubd -a dcx81`, used by no other
board): 0x0230's byte 4 is the wideband flag (1 for a G.722 call), no 0x022D after the bind (the path
counts as on at the 0x0242, or after 500 ms without one), and 0x0233 carries the link alone. The slot
mask stays 0x0002 (PCM slot 1). Untested on the box: it needs a call, with the radio on.
Whether the 0x022D caused the silence is an *assumption*; the record does not say what silences a
STUB.

**Test call with `-a dcx81` (2026-12-21 12:01, radio on, agreed with the owner).** The handset's
call went as in §2k up to the bind (authentication, cipher key, "link 1 ciphered", codec G.722).
Then the daemon sent 0x0251 (sel 1, gain 0x2B) and `0x0230 {link, 41, 02 00, 01, 00}`, no 0x022D.
No 0x0242 came, and **the STUB fell silent again** from that moment: the C-plane link failed 8 s
later (LAPC, no acknowledgement), 189 contacts went unanswered (session: contacts 195, answers 6,
deaths 1), while the PCM ran without a fault (143119 blocks, 0 dropped, 0 errors; rx 0 checksum or
framing errors). So **0x022D was not the cause**: the silence follows 0x0251 + 0x0230 itself.

The park protection worked at the stop: "PARK NOT CONFIRMED -- the chip has answered nothing for
447385 ms", no `parked` record, and the service's stop held the chip in reset (GPIO 44 low).

Open: what in 0x0251/0x0230 the DCX81 does not take. Candidates: the channel byte for a wideband
call (0x41, ADPCM channel 1 with bit 6, against the wideband channels 7-9 of A-4050-0009), the slot
mask 0x0002 (the usable mask on the 4050 is unknown, and a voice slot that lands on the control
slot's TDM position would cut the control channel), and the extra byte.

**Internal call DECT 2 → DECT 1 (2026-12-21 14:12, service started by the owner at 12:13).** Two
handsets registered. Calls that ended before the audio bind (released, a SIP call refused for lack
of a Line 1 account) left the STUB answering. The internal call that connected sent 0x0230 for both
legs at once (side leg `{link, 42, 04 00, 01, 00}`, main leg 0x0251 + `{link, 41, 02 00, 01, 00}`),
and the STUB fell silent from that moment (14:12:44): no 0x0242, no mail for the next 229 s,
PCM and the control channel without a fault. The stop at 14:16 held the chip in reset ("PARK NOT
CONFIRMED"). Three calls so far, the same result: **the DCX81 stops at 0x0230**, whatever follows.

**From A-4050-0013.** The low nibble of the 0x0230 channel byte is the PCM slot number (not a DSP
channel), bit 6 is set for G.722 and G.711, the mask is that slot's bit, the extra byte 0: the
daemon's `{link, 41, 02 00, .., 00}` carries stock's values, the wideband flag aside (stock takes it
from the audio type the handset reports; the value for G.722 is unknown). What stock sends and we
did not: **0x0250 `{slot, 0x5A}`, a PCM framing sync** that its audio driver sends when it opens a
call's slot, holding the slot's data back until the STUB confirms (confirm mail not identified;
order against 0x0230 not fixed). `-a dcx81` now sends 0x0250 before 0x0251/0x0230 and logs every
mail of the next 2 s ("after 0x0250") to find the confirm. No voice set-up mail at start-up was found.

**Test call with 0x0250 (2026-12-21 14:33, internal DECT 2 → DECT 1, radio on, agreed with the
owner).** At the answer the daemon sent, within the same millisecond range: 0x0250 `{02 5a}` and
0x0230 `{link, 42, 04 00, 01, 00}` for the called leg, then 0x0250 `{01 5a}`, 0x0251 and 0x0230
`{link, 41, 02 00, 01, 00}` for the caller. The STUB sent two mails after them, both 0x0203 (16
bytes, first byte 0x02: the link of handle 2), then **nothing**: no 0x0242, no sync confirm, both C-plane
links failed 8 s later (LAPC), and at the stop 69 s later the session had died (contacts 6, answers 3,
deaths 1; PCM and control channel without a fault). The park protection held the chip in reset again.
So 0x0250 alone does not keep the STUB alive. Not yet ruled out: what the daemon puts on the voice
slots once the path counts as on (stock sends 0x5A filler on a slot until the sync is confirmed,
A-4050-0013 §4a), and the TDM position of each PCM slot.

**The cause: 0xFF on the voice slots (2026-12-21 14:43, internal call, radio on).** Once a call is
bound, `dect-stubd` switches every non-control slot from the idle filler (`pcm_txidle`, 0x00 on the
4050) to the voice filler (`voiceidle`, default 0xFF), so the STUB saw 0xFFFF in every voice slot at
the moment of the bind. With `voiceidle=0x00` added to the board's `audio_opts` the same internal call
(0x0250, 0x0251, 0x0230 for both legs, no 0x022D) went through:

- the STUB answered both 0x0230 with **0x0242** (`{link, channel byte, ...}`: 0x42 for the called
  leg, 0x41 for the caller), followed by 0xF625 (45 bytes) and a series of 0x0243 `{link, 29}`;
- it kept answering: its periodic reports, the connection status every 8 s (call up 26 s, RSSI and
  error counters normal), the handset's hang-up with a normal release, 0x0233 for both legs;
- no confirm for 0x0250 was seen beyond these (the 0x0242 may be it; not settled).

A first start at 14:36 with this setting received nothing from the bus at all (rx blocks 0, no mail;
the chip had been held in reset by the stop before); the owner's restart at 14:40 came up normally.
Not yet checked: whether speech is heard, and an external call over SIP.

**No speech on the bus (2026-12-21 14:50, internal call with capture, radio on).** Speech was silent
in both handsets. Two reasons, the second the open one:

- the main call's speech word is `toneword`, default 0, which on the 4050 is the control slot, so
  `dect-stubd` sends nothing for that leg; the side leg uses word 3 (the 7520's value);
- an RX capture of all 8 slots over 45 s of the call, both people talking (`-w`, only on the box for
  this run): slots 1-3 constant 0xFEFE, slot 4 small noise 0x01DC-0x0207 as on the idle bus, slot 5
  0x4008, slots 6-7 0. **The STUB puts no speech on any slot.** The STUB's answers were as at 14:43
  (0x0242 for both legs, 0x0243 `{link, 29}`). What the voice slots carry and what the STUB waits for
  (the 0x0250 sync on the bus, A-4050-0013 §4a) is asked as Q-4050-0014.

**0x5A sync frames on the bus (2026-12-21 15:10 and 15:16, internal calls, radio on).** From
A-4050-0014: a voice slot carries a byte stream (40-byte frames for the framed session types, raw
octets with 0xFE fill for the unframed one), and for the framed types the host sends 40-byte frames
starting with 0x5A, the rest 0x00, from 0x0250 until the STUB's **0x0252 `{slot}`**. `dect-stubd -a
dcx81` now does that on TDM word n for PCM slot n (an assumption), first byte low as on the control
slot, or high with `syncswap`; the board profile puts the main call's speech on word 1 (`toneword=1`)
and the second call's on word 2 (`lane2=2:2`).

Two calls, one in each byte order: both legs got 0x0242, the STUB stayed alive (one call held 59 s,
and the stop afterwards had the park confirmed), **but no 0x0252 came**, so the sync frames ran for the
whole call and no speech was sent or heard. Open: whether PCM slot n is TDM word n, whether a handset
call uses a framed session at all (the unframed type needs no sync, A-4050-0014 §2), and whether the
STUB's speech output starts muted (0x022D sets a mute mode, A-4050-0012 §1; the mode stock sends at call
setup is unknown).

**Speech (2026-12-21 15:22-15:31, internal calls, radio on, agreed with the owner).** Two changes
brought it:

- `unmute=0`: after the bind, 0x022D `{link, 00}` for each leg (the mute-mode mail of A-4050-0012).
  Right after it, RX words 1 and 2 changed about 4000 times a second, the rate of G.722 at 64 kbit/s
  with two octets a word held for two frames: **PCM slot n is TDM word n** (mask 0x0002 on word 1 for
  the caller, 0x0004 on word 2 for the called leg). Without it the STUB sends no speech.
- `nosync`: no 0x0250 and no 0x5A frames. The STUB never confirmed the sync (no 0x0252 with the
  frames on all seven words either), and the frames overwrote the speech; a handset call is the
  unframed stream of A-4050-0014.

With `audio_opts=dcx81,voiceidle=0x00,toneword=1,lane2=2:2,unmute=0,nosync` an internal call
DECT 2 → DECT 1 carried **speech both ways, heard by the owner**. Not yet tested: an external call
over SIP, narrowband handsets, three calls.

**SIP calls (2026-12-21 15:35 and 15:45, DECT 1 over the owner's FreePBX, G.722 end to end).** The
first call worked but sounded poor: in 24 s only 918 of about 1200 uplink frames (20 ms each) reached
baresip, a quarter of the handset's speech lost, while the downlink had 464 underruns in about 48 000
words; the radio was weak (-84 to -88 dBm, a handover). The cause of the loss: the wideband uplink
took a word only when two frames held the same live value, which merges repeated G.722 words and
drops 0x0000/0xFEFE/0xFFFF octet pairs. With `-a dcx81` the uplink is now taken by phase (the second
frame of each two-frame word once locked). The second call, 50 s near the box (-45 to -80 dBm):
2521 frames up, 2514 down, 0 underruns, 0 dropped; the owner heard it **better**.

**Later the same day:** incoming SIP calls and SIP from the second handset (once its Line 1 was
set in LuCI) worked as well. The sync experiments were then removed from `dect-stubd`: no 0x0250
is sent, no 0x5A frames, and the keys `syncswap`, `syncwords` and `nosync` are gone; the board
profile is `audio_opts=dcx81,voiceidle=0x00,toneword=1,lane2=2:2,unmute=0`. The 0x0250/0x0252
facts stay above for a framed session type, should one turn up.

The cleaned build (17:08) passed an internal call and a short SIP call (about 7 s: 342 frames up,
332 down, 96 downlink underruns in the first seconds, 0 dropped); the owner heard both as OK.

## 2m. Narrowband speech is silent (open, 2026-12-26)

One FRITZ!Fon, SIP calls dialled by hand, observed on hardware:

| Setting | Codec in {CC-CONNECT} | Slot | Result |
|---|---|---|---|
| wideband (default) | G.722 | long throughout | speech audible |
| `wideband=0` | G.726 | long, then full | the call connects, no speech; the handset keeps its waiting tone |

- **The chip gets no speech:** the TDM speech word stays constant, against about 4000 changes/s in the wideband call.
- **Tried without effect:** 0 as the last byte of 0x0230 (the vendor's value, [CR 4050/A-0021], kept), 0x022D again
  after each further long 0x0242, other bind flags and codec values.
- **Leading explanation, not proven:** when a CONNECT changes the slot type, the vendor's host waits for the handset's
  {CC-IWU-INFO} with a <<CODEC-LIST>>, answers it with its own and binds the audio again [CR 4050/A-0022 §5, §6].
  `libopendectcell` does not, and this port does not change the library (AGENTS.md §1b).
- **Not known:** whether a handset that only speaks narrowband is silent too; none was tried.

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
| Q-4050-0010 | What starts the TDM clock after loading |
| Q-4050-0011 | LPASS PCM bring-up at register level |
| Q-4050-0012 | Audio channel mails and voice slots on the DCX81 (after the silent STUB of §2k) (answered, §2l) |
| Q-4050-0013 | The values in 0x0230, the usable slot mask, PCM to TDM slot, voice set-up before the bind (§2l) (answered) |
| Q-4050-0014 | What the voice slots carry, the 0x0250 sync on the bus, its confirm, PCM slot to TDM word (§2l) (answered) |

## 4. What the port touches (per AGENTS.md §1b)

| Piece | Work | Shared with other boxes? |
|---|---|---|
| `boards/avm,fritzbox-4050` | New profile (draft exists, values marked `TODO`) | no |
| Kernel | New module `kmod-opendectcell-ipq50xx` (`kernel/opendectcell_ipq50xx.c`): board table, reset/strap, transport | no (new target) |
| `dect-fwload` | The DCX81 start handshake in `src/fwload/loader.c`, chosen by family, so `441` uploads stay byte-identical | **yes**: needs a test that the 441 path is unchanged |
| `tools/dect-fw-extract.py` | Read the 4050 image format, know its firmware hashes | yes (additive) |
| Packaging | `TARGET_qualcommax_ipq50xx` in `openwrt/net/opendectcell/Makefile`, new kmod package (**done** 2026-12-16, installed on the box, §2j) | yes (additive) |
| `dect-stubd` | Only if framing differs (Q-0006); a board key, never a build flag. Done: `-T`/`-R` from `pcm_ctrl_slot`; the park record only while the STUB answers (all boards, only when a chip went silent); `-a dcx81` for the audio mails (§2l, set by `audio_opts`, 4050 only) | yes |
| `libopendectcell` | **Not touched.** If the mail set differs (Q-0007), open an issue with the evidence | yes |

## 5. Gates for this port

| Gate | Pass condition | Depends on |
|---|---|---|
| P0 | Clean-room answers Q-0001…0009 in (**passed** 2026-12-15) | analysis side |
| P1 | Firmware uploads and the chip answers (start handshake completes) (**upload passed** 2026-12-16; chip answers only once LPASS drives the clock, see P2) | Q-0002/0003/0004 |
| P2 | LPASS drives FS/CLK as master; then mails visible on the host-chip bus (**passed** 2026-12-16: valid 0xAA mails in RX slot 0, §2f) | Q-0005/0006/0010/0011, new kernel transport |
| P3 | Mail set confirmed compatible, or the gap documented in an issue (contact and status mails match the 441 set, §2g; `dect-stubd` holds the link on `/dev/dect0`, §2h; radio bring-up and park not yet tried) | Q-0007 |
| P4 onward | The existing G3-G7 of `ROADMAP.md` (radio, registration, calls) (**passed for one box** 2026-12-21: two handsets register; internal calls and SIP calls in and out carry G.722 speech, §2k-§2l. Open: narrowband speech, §2m; three calls at once) | P1-P3 |

Decision point after P0: if the DCX81 firmware does **not** speak the 441 mail protocol, the port
needs a second chip-interface layer in `dect-stubd`; that has to be agreed with the maintainers
before any code is written.

## 6. Hardware tests

All on the owner's FRITZ!Box 4050 (OpenWrt, qualcommax/ipq50xx), run by the owner from test cards. The radio
stays parked unless a test explicitly agrees to transmit (AGENTS.md §6).
