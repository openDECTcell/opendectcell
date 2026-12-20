# FRITZ!Box 7490: DECT analysis

Sources: the clean-room answers `[CR 7490/A-0001]` (2026-12-13), `A-0003` and `A-0004`
(2026-12-14, FPGA and PCM link), which analysed
`FRITZ.Box_7490-07.63.image` (FRITZ!OS 07.63, build 138844, hardware revision 185,
SHA-256 `66942ff0…fc81f8`) and the vendor's GPL source drop for 07.62; and the public
OpenWrt v25.12.6 device tree (`vr9_avm_fritzxx90.dtsi`, `vr9_avm_fritz7490.dtsi`),
*analysed*; and gate G1 runs on one 7490 (2026-12-14, *observed on hardware*, §5a).
The FPGA's initialisation (§5b) comes from a second clean room on the same image, the
one for the box's WLAN coprocessor: `[CR WASP/A-0001]` and `[CR WASP/A-0002]`
(2026-12-16), with the observations its question `[CR WASP/Q-0001]` records.

Facts only, in our own words; AVM files by hash only.

## 1. Summary

The 7490 takes the **7362 SL's path**: the firmware is uploaded over the VR9 **USIF**
UART and the PCM link runs over the VR9 **TDM** block, on the same pins as the 7362 SL
[CR 7490/A-0001 §4, §5, §7]. Two differences matter:

- a Xilinx **FPGA** on the board (ISDN and analogue lines) **in the PCM path**: without
  it the bus has no clock (§5a). The stock loader configures it after the DECT upload
  and clocks it with 12 MHz on GPIO 7 [CR 7490/A-0003 §2, §3];
- the mode word **0x100** (TLV tag 7 = 0x00), not 0x101.

## 2. Image and firmware

| Item | Value | Source |
|---|---|---|
| Kernel | AVM EVA container, Linux 3.10.107, MIPS 34K big-endian | A-0001 §1 |
| `filesystem.image` | a big-endian SquashFS 4.0 (xz, little-endian metadata block headers) whose one real file is the root filesystem, itself such a SquashFS. No sector-index headers (unlike the 7362 SL) | A-0001 §1 |
| First stage | `dectfw_firstlevel_441.hex`, 620 bytes at 0x10080, SHA-256 `ba060e73d2674c95cc29c5a514e1d0260387acf56e9bc5b233a465ce70aff5fd`. **Not** the 7412/7362 SL file | A-0001 §3 |
| STUB | `dectfw_secondlevel_441.hex`, build date "Mar 31 2022", SHA-256 `f16a1583c254f80d3e27be1026b937efbd7852a57435e6babdfcae1833ecf4e2` | A-0001 §3 |
| Production-test STUB | `dectfw_secondlevel_441p2test.hex`, `0df23311…48ec7`; not used | A-0001 §3 |
| STUB family | 441; the build configuration names a "14446" chip. Whether an SC14441 or SC14446 is fitted is *open* | A-0001 §2 |

openDECTcell keeps the two files as `dectfw_firstlevel_441-07.63-7490.hex` and
`dectfw_secondlevel_441-07.63-7490.hex` (board profile, `KNOWN_FW`, the extractor).

## 3. Pins

From the stock GPIO table of hardware revision 185 [CR 7490/A-0001 §4]; the OpenWrt
device tree claims none of them.

| Function | GPIO | Notes |
|---|---|---|
| DECT reset | 30 | output, low = reset |
| Firmware UART RX (chip TX) | 11 | USIF, function 1; also the boot strap |
| Firmware UART TX | 12 | USIF, function 1 |
| PCM FSC / DCL | 0 / 40 | TDM, inputs: the clock comes from outside the VR9 |
| PCM DO / DI | 25 / 41 | TDM |
| DECT button | 1 | OpenWrt: the `power` key |
| FPGA clock (12 MHz) | 7 | output; the 7412's PCM clock-enable number, a different role here |
| FPGA configuration | 15, 28, 20, 19, 8 | PROG, CCLK, DIN, DONE, "OK" |
| DECT/FPGA interrupt | 9 | role in DECT operation *open* |
| DECT LED | none | the stock table has none |

## 4. Firmware upload

As on the 7362 SL [CR 7490/A-0001 §5, §6]: USIF at 0x1DA00000; stage 1 at 9600 Bd
with the boot strap (GPIO 11 driven low before reset, held through the release,
returned to the USIF 15 ms after it), falling back to 115200 Bd without strap after
11 tries; stage 2 at 230400 Bd. The stock loader leaves the console alone when its
UART is the USIF.

## 5. PCM link

- VR9 TDM block at 0x1F100000, PMU gate bit 25, interrupts ICU 1 lines 19 (TX) and 20
  (RX) in the vendor's headers — the 7362 SL's values [CR 7490/A-0001 §7]. That the
  vendor's driver requests these lines at run time is *assumed*.
- SPI-TDM over the SSC is not used; the SSC drives the SPI NOR flash (OpenWrt DTS).
- The vendor's PCM driver runs this board as "FPGA on the TDM", not "DECT chip on
  the TDM" as the 7362 SL; the VR9 TDM is a clock slave [CR 7490/A-0003 §1.2, §1.3].
- The FPGA's registers travel in the PCM frame itself (words 0-2), so DCL and FSC run
  after configuration without any register access (*derived*, [CR 7490/A-0004 §1, §2]).
- The VR9 side: 15 channels of 16 bits, channel *n* on time slots 2*n*/2*n*+1,
  `PCM_CFG` 0xC101; DECT 1-4 are frame words 9-12, both ways; the FPGA's DECT
  cross-connect is register 0x28 [CR 7490/A-0004 §6].
- The DECT mails run in frame word 9 (DECT 1), both ways [CR 7490/A-0007 §2]; *observed*
  2026-12-14 (gate G2d, §5a). The vendor's channel table for this link type has no DECT
  control channel [CR 7490/A-0004 §6.5]; the vendor's DECT module reads the upper
  channel 12 (D1) raw [CR 7490/A-0007 §1].
- The VR9 TDM can start its channels a frame apart and lose that alignment after a late
  read; no status register shows it (*observed* 2026-12-14). `kmod-lantiq-tdm-pcm`
  `align_start=1` and `dect-stubd -A` handle it (§7).

## 5a. FPGA

| Item | Value | Source |
|---|---|---|
| Part | Xilinx Spartan-3E XC3S100E (VQ100) | A-0003 §4.2 |
| Configuration | slave serial: PROG_B GPIO 15 (low clears), CCLK 28, DIN 20, DONE 19 (input); most significant bit first; PROG_B low 500 µs, DONE must be low; PROG_B high, 200 µs; per bit CCLK low, DIN, CCLK high; DONE high within about 1 s. No INIT_B | A-0003 §3, A-0004 §8 |
| Clock | 12 MHz from the SoC on GPIO 7, switched on just before configuration. Mainline Linux: GPIO 7 is the CGU's `clkout1` (function `cgu`), 12 MHz one of its rates | A-0003 §3.4; mainline `pinctrl-xway.c`, `sysctrl.c` |
| Order | PROG_B low; DECT upload; 2 s; clock on; configure; FSC/DCL checked (≥ 1200 Hz / ≥ 180 kHz) | A-0003 §2.2 |
| Bitstreams | `bitfile_pots.bit` (`173638dd…b7403e1`) and `bitfile_isdn.bit` (`e17d79e4…171b90ef`), 72,761 bytes each, by line type; no suffix for hardware revision 185 without a third field | A-0003 §4 |
| GPIO 8 | read only for the ISDN/POTS auto-detection; not needed for DECT | A-0004 §8 |

*Observed on hardware* (one box, Micron NAND, 2026-12-14): with the FPGA left
unconfigured (DONE low, PROG_B held low), the STUB uploads (mode 0x100 and 0x101), the
chip is out of reset (`gpio-542 reset out hi` in debugfs), and GPIO 0, 40 and 41 do not
change once in 400,000 reads; static levels 0 low, 40 high, 41 low (the 7362 SL's are
all high).

With the FPGA configured (2026-12-14, same box, `opendectcell.ko` loader, the pad of GPIO 7 set to
push-pull as the vendor does [CR 7490/A-0006 §2]): GPIO 40 (DCL) toggles at about 50 % duty and GPIO 0
(FSC) with short high pulses (0.4 %), with no FPGA register access and the VR9 TDM uninitialised. Both
keep running with the DECT chip held in reset, so the FPGA is the clock master. The same run with the
pad left as open-drain gave DONE high but no clock. Frequencies are *not* measured: the software sampler
tops out near 75,000 changes per second.

With the VR9 TDM running as clock slave (gate G2a, 2026-12-14, `lantiq_tdm_pcm`, 15 slots): 8.0 kHz
frames, no loss. Words 0-2 from the FPGA cycle through all 26 registers; register 0x28 reads
0xCBA9ED00 straight after configuration, the vendor's value. Words 3-12 are constant (word 9, DECT 1:
0xFFFF) and no mail arrived in 35 s (4.5-39.5 s after the upload), nor in 120 s with the host's
idle in word 9 at 0xFFFF as the vendor sends it [CR 7490/A-0008 §2].

Words 10-12 read 0xFEFE and word 14 0x0108; the STUB paints free voice words 0xFEFE on the other
models (`docs/stub-pcm-control-channel.md`), so they come from the chip through the FPGA
(*derived*). The STUB speaks only after the host's contact, as on the 7520 [CR A-0003].

**Gate G2d** (2026-12-14, same box, upload mode 0x100, POTS bitstream, `align_start=1`): the contact
mail `0x22 → 0x02`, `0xF600`, sent in word 9 only (`tdm-pcm-test txstream`), encoded as
`dect-stubd` does on the 7362 SL (low byte of each 16-bit word first, no `OPENDECTCELL_SWAP`).
*Observed*, all mails in **word 9**, 0 checksum or framing errors:

- About 3 ms after the first contact: `0xFFF2` (`0x28 → 0x22`, build stamp "RAM: Mar 31 2022 …"),
  `0xF601` (`0x02 → 0x14`, 5 bytes), `0xF602` (23 bytes), `0xFFF1` sub-command `0x0C` (`0x27 → 0x22`).
- Each further contact (25 s, 30 s): `0xF601` and `0xF602` again.
- Every 5.0 s from 1.6 s after the contact: `0xFFF1` sub-command 4 (`0x23 → 0x22`, 25 bytes),
  `0xF618` (`0x23 → 0x14`, 2 bytes), `0xF623` (`0x23 → 0x14`, 14 bytes), the 7412's pattern.
- The same contact with the length and primitive byte-swapped (the 7412's `OPENDECTCELL_SWAP`,
  40 s and 45 s): no answer.
- The FPGA register read-back (words 0-2) is unchanged throughout; register 0x28 stays 0xCBA9ED00.
- No byte on the USIF UART.

Register 0x28 needs no write for the mail path (it reads the vendor's value after configuration).

**Gate G3** (2026-12-14, same box): `dect-stubd -d /dev/tdm-pcm0 -c 15 -T 9 -R 10`, the board's `-W`
words and `-A 0x28=0xcba9ed00`, 30 s, radio off. *Observed*: lane offset 0 with the chip's idle lanes
at 10-12; the contact verified by `0xF601` 12 ms after it was sent; 22 mails, 0 sequence gaps,
checksum or framing errors; no dropped block or underrun; the alignment check saw register 0x28 9,235
times, never wrong. No park mails were sent (the radio was never switched on); the chip was held in
reset afterwards.

**Gate G4** (2026-12-14, same box): one upload, then five 12 s sessions as in G3 plus
`-a capall,txidle=0x5a -w FILE -M "0x22:0x23:0xfff1:0900000000" -M "0x22:0x23:0xfff1:090N000000"`
for N = 0, 1, 2, 3, 0, with words 0-2 and 8 held at `0xFFFF` so the filler stays out of the FPGA's
register channel. *Observed*: loop N returns `5A5A` in receive lane 9 + N (bus words 10, 11, 12,
the daemon's numbering matching the bus here); switched off, the lane is back to `FEFE` within 11 ms;
with no loop nothing of ours comes back. So the speech lane is control lane + 1 = word 10 (DECT 2),
the side lanes words 11 and 12. Every session: no mail or transport error, register 0x28 never wrong.
As on the 7362 SL the loop outlives the daemon; the start still found offset 0 with one loop on.
**G4 passed** on the loop-back criterion. Not done: a real tone through the loop.

**Gate G5** (2026-12-14, same box, a handset in its registration menu): one 300 s session as in G3,
no host stack (`-g` off), the 7362 SL's working bring-up as `-M` mails (`015B 00`, `0153 00`, `0169 07`,
`0157 00` from task `0x14`, `015B 01`, `022B 41`), then a separate park session (`022C 01`, `015B 00`)
-- without `-g` or `-K` dect-stubd does not park on exit -- and the chip held in reset. *Observed*: the
handset reported "Anmeldung an Basis 2 gescheitert"; the chip reported three links, each `0200`
(connection established), four `0203` signalling segments 2 s apart and `0201` (released) after about
8 s, nobody on the host answering. On the 7362 SL no link mail came in G5. **G5 passed.** Open: the
alignment check saw register 0x28 wrong 4 times in 92,316 and restarted the transport twice, the first
right after the first link; it never fired without the radio (G3, G4).

**Gate G6** (2026-12-14, same box and handset): one 300 s session in base mode,
`dect-stubd … -g -t 300 -P @FILE -s STORE -a regopen=300,led=/sys/class/leds/green:fon/brightness`,
then the park and reset as in G5. *Observed*: the handset's first attempt (22.8 s) was rejected at
authentication (cause not established); the second (34.5 s) proposed DSAA2 with the authentication code,
the base ran DSAA from the PIN, and "handset registered"; the subscription went to chip slot 1, the other
slots were cleared, the registration closed. The handset showed itself registered. The key read-back and
slot audit were skipped (their addresses are known only for 08.25 and 06.88). 495 mails without a sequence
or checksum error, no transport loss, register 0x28 never wrong. The daemon parked on exit. **G6 passed.**

**Gate G7** (2026-12-14, same box and handset): one 240 s session,
`dect-stubd … -g -t 240 -P @FILE -s STORE -a ringattach=5000,loopback,led=…` (registration closed; `-g`
needs a PIN regardless), then the park and reset. *Observed*: the stored subscription reloaded into the
chip; the handset's location registration 3.7 s after start; 5 s later page, page response and CC-SETUP,
the handset rang; it was authenticated and the chip reported the link ciphered (`0x0209`); answered,
G.722 wideband bind (`0x0230` flags `0x41`), audio connect on channel 1; the uplink in lane +1 (word 10,
as G4 showed) echoed back by `loopback`, **the maintainer heard a clear echo**; no downlink frame
idle-filled; the handset hung up normally, audio disconnected (`0x0233`), link released. 418 mails without
error, no transport loss, register 0x28 never wrong. **G7 passed.** Not yet run on this box: the service
(`/etc/init.d/opendectcell`) with packages, a SIP call, a second handset.

## 5b. FPGA initialisation, and the WASP

The 7490's WLAN runs on a second SoC, the WASP, booted by the host (OpenWrt package
`avm-wasp`, <https://github.com/OKDaG/avm-wasp>). Its service starts after openDECTcell's
(`START=96`), so the FPGA is configured and initialised before the WASP boots.
*Observed on hardware* (one box, Micron NAND, OpenWrt 25.12.6, 2026-12-16):

- With the FPGA configured but given none of the vendor's register writes, the WASP stops
  answering 10–20 s after the FPGA is loaded. Booted again, it either sends nothing at
  all, or it runs with 2.4 GHz only and reports its PCIe link down: the 5 GHz chip is
  gone, and only a reboot of the box brings it back [CR WASP/Q-0001]. 2.4 GHz may thus
  survive without the initialisation, but not reliably; DECT and 5 GHz together need it.
- With the vendor's write sequence below sent over the register channel (each command
  held for about 1 s, not one frame), the WASP and its 5 GHz chip come up and stay up.
- Once the PCM bus stops, the WASP fails again.

No host software of the vendor links the FPGA to the WASP; the electrical link is
*open* [CR WASP/A-0001 §0, §1]. What follows is what the vendor's host does, *analysed*
(FRITZ!OS 07.63), cited as `[CR WASP/A-0002 §x]`.

**Order** [CR WASP/A-0002 §1.1, §1.2; CR WASP/A-0001 §2.1]: the loader configures the
FPGA (no register access, no TDM); then the PCM driver starts the bus and the telephony
driver initialises the FPGA; the WLAN daemon boots the WASP only after that. The FPGA is
never left configured without the bus running and its initialisation done.

**TDM start** [CR WASP/A-0002 §2.3]: PMU gate 25 on, pins (GPIO 0 FSC, 40 DCL, 41 DI in,
25 DO out), `PCM_FREQ` 0, `PCM_CFG` 0xC101, `PCM_EN` 0, `PCM_MODE` 0, `PCM_CTRLR`/`PCM_CTRLX`
0, then per channel *n* = 0..14 the enable and 16-bit mode bits and `PCM_CFGCHAN[n]` =
(2*n* << 16) | 2*n*, 1 ms, `PCM_CTRLR` 0x4000. `kmod-lantiq-tdm-pcm` writes the same
layout (channel *n* on time slots 2*n*/2*n*+1, 16-bit, all 15 enabled); it polls instead
of using the receive interrupt, and keeps its own `PCM_CFG` default.

**Idle words**, host to FPGA, in every frame no command or payload overwrites
[CR WASP/A-0002 §2.1]:

| Word | Idle | Role |
|---|---|---|
| 0, 1, 2 | 0xFFFF | register channel: address, value bits 31-16, value bits 15-0 |
| 3 | 0x0000 | POTS |
| 4-7 | 0x0350 | TE and NT B channels |
| 8 | 0xFFFF | D channels |
| 9 | 0x0000 until the DECT module's writes (B20), 0xFFFF after | DECT 1, the mail channel |
| 10-12 | 0xFEFE | DECT 2-4 |
| 13 | 0x5555 | SLIC 1/2 |
| 14 | from the driver's values of registers 0x48 and 0x2C (below); 0x0042 after the sequence | control word |

**Commands** [CR WASP/A-0002 §2.2, §1.8]: word 0 the register's byte address
(0x00-0x64), words 1 and 2 the value. No valid bit and no repetition: each command is
in exactly one frame, the frames around it are idle. At most one command per frame; the
vendor spaces two commands by at least 8 × *w* frames, *w* the milliseconds since the
previous write (at most 12), so dense writes go out one per frame.

**Registers 0x40 and 0x48** [CR WASP/A-0002 §2.4]: word 1 is always 0x0000, word 2 carries
only bits 0-3 of the value. Bits 4-7 of 0x48 go to word 14 bits 0-3, bits 8-11 to word 14
bits 5-8; the rest of 0x40 and 0x48 never reaches the FPGA. Word 14 is recomputed in the
frame of a command to 0x2C, 0x40 or 0x48 and stays in every frame after.

**The sequence**, as the vendor sends it on a box with both SLICs fitted
[CR WASP/A-0002 §1.7, §6] (W0/W1/W2 = words 0-2 of the command's frame, W14 = word 14
from that frame on):

| B | Step | W0 | W1 | W2 | W14 |
|---|---|---|---|---|---|
| 1 | PCM driver registers its client | 0x0020 | 0x0000 | 0x0054 | 0x0000 |
| 2 | link ready | 0x0030 | 0x0000 | 0x0000 | 0x0000 |
| 3 | FPGA init | 0x0064 | 0x0000 | 0x0000 | 0x0000 |
| 4 | S0 init, TE | 0x0008 | 0x0000 | 0x0008 | 0x0000 |
| 5 | S0 init, NT | 0x0018 | 0x0000 | 0x0014 | 0x0000 |
| 6 | SLIC reset | 0x0048 | 0x0000 | 0x0000 | 0x0000 |
| 7 | SLIC reset | 0x0040 | 0x0000 | 0x0000 | 0x0000 |
| 8 | SLIC 1 | 0x0048 | 0x0000 | 0x0000 | 0x0006 |
| 9 | SLIC 2 | 0x0048 | 0x0000 | 0x0000 | 0x00C6 |
| 10 | SLIC 3 | 0x0048 | 0x0000 | 0x0000 | 0x00C6 |
| – | 200 ms of idle frames | | | | |
| 11 | SLIC 1 found | 0x0048 | 0x0000 | 0x0000 | 0x00C2 |
| 12 | SLIC 2 found | 0x0048 | 0x0000 | 0x0000 | 0x0042 |
| 13 | SLIC 3 missing | 0x0040 | 0x0000 | 0x0000 | 0x0042 |
| 14 | SLIC 3 missing | 0x0048 | 0x0000 | 0x0000 | 0x0042 |
| 15 | | 0x0064 | 0x0000 | 0x0000 | 0x0042 |
| 16 | POTS reset | 0x0040 | 0x0000 | 0x0006 | 0x0042 |
| 17 | POTS reset | 0x0048 | 0x0000 | 0x0006 | 0x0042 |
| 18 | POTS reset | 0x004C | 0x0000 | 0x0001 | 0x0042 |
| 19 | POTS reset | 0x0050 | 0x0000 | 0x0001 | 0x0042 |
| 20 | DECT module, DECT 1 | 0x0028 | 0x0009 | 0xED00 | 0x0042 |
| 21 | DECT 2 | 0x0028 | 0x00A9 | 0xED00 | 0x0042 |
| 22 | DECT 3 | 0x0028 | 0x0BA9 | 0xED00 | 0x0042 |
| 23 | DECT 4 | 0x0028 | 0xCBA9 | 0xED00 | 0x0042 |

- **B16-B19 depend on register 0x3C bit 12**, as the FPGA reports it [CR WASP/A-0002
  §1.5 P3.2, §1.7]: 0 gives B16-B19 above; 1 gives one command instead, W0 0x003C, W2
  0x5060, W1 0x0020 ORed with bits 16-19 and 24-27 of the 0x3C value read back. Until a
  register has been read back the vendor's driver takes it as 0 [CR WASP/A-0002 §3.3].
- **B11-B14 depend on the SLICs' hook inputs** (FPGA word 14 bits 3 and 8): a SLIC that
  does not answer gives a different pair of commands, and the vendor's driver repeats the
  SLIC and POTS reset up to four times and then panics [CR WASP/A-0002 §1.5 P3.1, P3.3].
  SLIC 3 always counts as missing on the 7490 (bits 12-15 of 0x44 never reach the host).
- **Read-back** [CR WASP/A-0002 §3.1, §3.2]: the FPGA reports its registers round robin in
  words 0-2 of the frames it sends, word 0 the byte address (≥ 26 × 4: no register).
  *Observed* 2026-12-14: these are receive words 0-2 of `kmod-lantiq-tdm-pcm` (§5a).
- Before B1 the vendor sends no register command at all; what the zeroed buffer sends
  before the first filled frame is *open* [CR WASP/A-0002 §1.4].

**What openDECTcell does** (since 2026-12-16): `dect-stubd -F avm-tdm-fpga` sends B1-B23
once, the bus started by it, each command in one frame followed by 15 idle frames (2 ms;
more than the vendor's minimum), the 200 ms pause before B11, 0x3C read back before
B16. It takes the branch "both SLICs found" without checking: the vendor's driver
expects both on this board [CR WASP/A-0002 §1.6], and the bench run above took it. It
logs the hook word it reads, so a box that differs shows. `kmod-lantiq-tdm-pcm
keep_running=1` keeps the bus running with the idle frame when the daemon closes the
device (stop, restart, crash), so the FPGA never sees the bus stop while it stays
configured. The init script loads chip and FPGA, then runs the sequence synchronously
before it returns, so services started after it (the WASP's, `START=96`) find the FPGA
initialised.

*Observed on hardware* (same box, 2026-12-16, OpenWrt 25.12.6, `opendectcell` and
`avm-wasp` both enabled):

- The FPGA answers the sequence with hook word 0x0108 (SLIC 1 and SLIC 2 found, bit 15
  clear) and register 0x3C = 0x00000000, so the POTS branch B16-B19 applies.
- Boot: the sequence went out about 5 s after the FPGA's configuration, the daemon took
  the bus over, the WASP booted after it; `wasp-push status` showed `"pci5g":true` and
  both access points (2.4 and 5 GHz).
- A restart of `opendectcell` (bus kept running) and a restart of `avm-wasp` left both
  running; the WASP's uptime ran on through the former.
- A bus stop of about 10 ms with the sequence sent again (the daemon run without `-F`,
  then with it) did not take the WASP down. The alignment check's transport restarts
  (`pcm_regcheck`, two in the first minutes after boot) are such short stops.
- A register channel wrong for good (same box, 2026-12-19/20): after about two days of
  normal running, register 0x28 stopped reading back 0xcba9ed00. The check restarted the
  transport once a second, 100 973 times in about 28 h (derived from the count, the start
  was no longer in the log), and none brought the value back; a fresh daemon run on the
  bus kept running did not either. A boot, which sends the sequence again, did. What
  changed the register is *open*. Since then a run of `REGCHAN_RESEND_AFTER` (3) restarts
  without one right value sends the sequence again on the running bus (B20-B23 write
  0x28 itself), and so does a check that never saw the value on a bus taken over; if the
  value stays wrong after that, the check turns off with one line. Run on the bench with
  a deliberately wrong `pcm_regcheck` (2026-12-20): the sequence went out in full on the
  running bus, the chip's mails went on, and the WASP stayed up with `"pci5g":true`.

**The loader against the vendor's** [CR WASP/A-0002 §4]: same bit order (MSB first), same
per-bit edges, no CCLK edge while waiting for DONE, CCLK and DIN high afterwards, PROG_B
left an output, high. One difference: `dect-fwload --fpga` hands the module the
configuration data behind the `.bit` file's header, the vendor's loader clocks out the
whole file, the 93-byte header included. Spartan-3E configuration logic ignores
everything before the sync word (*assumed*, general Xilinx knowledge, not checked
against UG332 here), so this is left as it is.

## 6. Factory DECT block

An urlader config entry of type 1 (4-byte header: version, type, big-endian length),
at an offset the urlader hands the kernel per box [CR 7490/A-0001 §9]. Under OpenWrt
the urlader is the SPI NOR's first partition; the block has to be found by searching
for the header, as on the 7362 SL. The profile does that: `factory_offset=auto` makes
`dect-fwload` search `/dev/mtd2` for the one block whose TLV list fills its length and
holds a 5-byte tag 1, and fail the upload if there is none or more than one.

*Observed on hardware* (one box, Micron NAND, OpenWrt 25.12.6, 2026-12-14): `/proc/mtd`
has `mtd2` **urlader** (256 KiB) and `mtd3`/`mtd4` tffs on the SPI NOR, as on the 7362 SL.
The header `02 01 00 11` occurs once, at offset **0x980**, followed by tag 1 length 5 (the
RFPI, not the placeholder), tag 2 length 2, tag 3 length 1, tag 4 length 1. Offset 0x1985
(the 7362 SL's) holds other data on this box, so the offset does differ per box, as
[CR 7490/A-0001 §9] says. The values are not recorded here.

*Observed on hardware* (same box, 2026-12-15, the installed service): with no factory
block given, `dect-fwload` patched nothing but the mode byte, and in three registration
windows opened from the web interface no handset access reached the daemon. With the block
(`/dev/mtd2`, 0x980) the chip was uploaded again and the handset registered through the web
interface. Hence the search above instead of an empty default.

## 6a. OpenWrt names

OpenWrt 25.12.6 has two images for this board: `avm,fritz7490` and
`avm,fritz7490-micron` (boxes with Micron NAND). Both device trees include
`vr9_avm_fritz7490.dtsi` and differ only in the machine compatible; the Micron box
reports only `avm,fritz7490-micron` (`/proc/device-tree/compatible`, observed
2026-12-14). Every board match therefore lists both names. On that box `gpio-xway`
spans GPIOs 512–561, and none of GPIO 0, 7, 9, 11, 12, 25, 30, 40, 41 is claimed.

## 7. What openDECTcell does for the 7490

| Piece | Change |
|---|---|
| `kernel/opendectcell_lantiq.c` | board entries `avm,fritz7490` and `avm,fritz7490-micron`: reset GPIO 30, strap GPIO 11 (handed back to USIF function 1); the FPGA loader behind `DECT_IOC_FPGA` (§5a) |
| `dect-fwload --fpga` | after the upload and 2 s, hands the `.bit` file's configuration data to the module |
| `kmod-lantiq-tdm-pcm`, `kmod-lantiq-usif-uart` | the bring-up fallback also registers on `avm,fritz7490` and `avm,fritz7490-micron` (same pads) |
| `boards/avm,fritz7490` | profile, also installed as `avm,fritz7490-micron`: USIF, TDM with 15 words and `align_start=1`, mode 0x100, the 07.63 files, `fpga=pots`, control slot fixed at bus word 9 (`pcm_ctrl_tx=9`, `pcm_ctrl_rx=10`), the vendor's idle words (`pcm_pins`, `pcm_idle`), the FPGA's initialisation (`pcm_fpga_init=avm-tdm-fpga`), `keep_running=1`, alignment check `pcm_regcheck=0x28=0xcba9ed00`; factory block found by search (`factory_offset=auto`) |
| `dect-stubd -A`, `-W`, `-I`, `-F`, `-x` | `-A`: the channel alignment checked by content in the FPGA's register channel, a restart of the transport on a slip (§5); `-W`: raw bus words held at a value in every frame sent; `-I`: words of the idle frame only; `-F avm-tdm-fpga`: the FPGA's initialisation (§5b); `-x`: exit once the bus is up |
| `kmod-lantiq-tdm-pcm keep_running` | the bus keeps running with the idle frame when the daemon closes the device (§5b) |
| `opendectcell-fritz7490` | meta package with both transport modules |
| init script | on a board with `fpga`, an upload while `opendectcell.ko` is loaded unloads it first (§8), and with `pcm_fpga_init` the transport module too; right after the upload it sends the FPGA's initialisation (`dect-stubd -x`) before it returns (§5b) |
| `tools/dect-fw-extract.py` | reads the nested SquashFS of the 07.63 image; saves the bitstreams as `fpga_pots-07.63-7490.bit` / `fpga_isdn-07.63-7490.bit` |

## 8. Open questions

- DCL and FSC frequencies (need a faster measurement than software sampling). The upstream
  `clkout1` code also sets bits 1 and 2 of the CGU register (`val |= 7 - module`), which the
  vendor does not; what they do is open, the clock runs regardless.
- SC14441 or SC14446 on the board?
- Frame and slot layout in mode byte 0x00 on the chip side beyond word 9 (voice words).
- Whether the VR9 TDM's transmit channels start a frame apart too (no status shows it; a
  stream in one word does not mind).
- Mail or primitive differences of the 2022 STUB against the 7362 SL's 2019 build.
- GPIO 9's role, if any, for DECT.
- **A hang at a chip re-upload with the module loaded** (one case, 2026-12-15). The service
  was stopped (park confirmed), `/var/run/opendectcell/stub.second` removed by hand and the
  service started again, so `dect-fwload` uploaded the chip and configured the FPGA a second
  time while `opendectcell.ko` stayed loaded. The box stopped answering on the network during
  that start and needed a power cycle; no kernel log survived (no `pstore`). Not reproduced,
  cause unknown; that the second FPGA configuration is to blame is a guess. A normal restart
  does not take this path (a confirmed park keeps `stub.second`); the init script takes it
  after a park it could not confirm (`park_guard`). At boot the module is loaded fresh and the
  upload ran without trouble. Since 2026-12-16 the init script unloads `opendectcell.ko` before
  such an upload on a board with an FPGA, so chip and FPGA boot from a fresh module as at boot;
  the case above, forced three times that way on 2026-12-16, ran without trouble each time.
  Whether that removes the cause is open: the hang was seen once.
- The alignment check on register 0x28 restarts the transport with the radio on: 5 times in
  the first 7 minutes of the service (4 of them in the first seconds), as in gate G5; the
  driver counted no lost frames, but it does not count frames dropped in a restart after a
  read gap (review of openDECTcell/kmod-lantiq-tdm-pcm#1), so a loss there is not ruled out.
  Calls worked regardless (G7); a long run is open.
