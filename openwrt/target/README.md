# openwrt/target: patches against the OpenWrt tree

Not part of the package feed. Each patch applies with `git apply` in an OpenWrt checkout and is
needed to build an image for a box whose DECT parts the stock OpenWrt device tree does not describe.

| Patch | Box | What it does |
|---|---|---|
| [qualcommax-fritzbox-4050-dect-uart.patch](qualcommax-fritzbox-4050-dect-uart.patch) | FRITZ!Box 4050 | Enables `blsp1_uart2` (`serial@78b0000`) on GPIO 11/12 as `serial1`, the DCX81's firmware-load UART `[CR 4050/A-0003/0004]`. See `docs/models/4050-DECT-analysis.md` |
