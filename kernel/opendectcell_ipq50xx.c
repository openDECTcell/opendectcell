// SPDX-License-Identifier: GPL-2.0-only
/*
 * openDECTcell - DECT chip control for the AVM FRITZ!Box 4050.
 *
 * IPQ5018 with a DSP Group DCX81 DECT chip. Stage A: chip reset through
 * the /dev/dect0 ioctls the other modules offer, so dect-fwload runs
 * unchanged. The DCX81 has no boot-mode strap. The firmware-load UART is
 * an ordinary tty (ttyMSM1, blsp1_uart2 on GPIO 11/12), which the
 * OpenWrt image enables in its device tree
 * (openwrt/target/qualcommax-fritzbox-4050-dect-uart.patch).
 *
 * The PCM link is the IPQ5018's LPASS block; the host is the TDM clock
 * master [CR 4050/A-0010]. Mainline has no driver for its inside, so a bench
 * interface in debugfs (opendectcell/tdm, opendectcell/pins) brings up the
 * clocks, the master bit clock and the PCM interfaces, samples the bus pins,
 * and runs the interface DMA by polling its position: RX into
 * opendectcell/rx, and TX with the bytes queued in opendectcell/txq in one
 * control slot ("capture <ms> [tx=<slot>] [delay=<ms>]"). No uAPI
 * change.
 *
 * Facts: docs/models/4050-DECT-analysis.md ([CR 4050/A-0003/0004/0011]).
 */
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/seq_file.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/hrtimer.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/poll.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

#include <dt-bindings/clock/qcom,gcc-ipq5018.h>

#include "opendectcell.h"

/*
 * DECT reset: TLMM GPIO 44, low holds the chip in reset [CR 4050/A-0004].
 * Active high in the table; the module drives it low to assert. The TLMM's
 * gpiochip is named after the pinctrl device.
 */
static struct gpiod_lookup_table fritzbox4050_gpio_lookup = {
	.dev_id = "dect0",
	.table = {
		GPIO_LOOKUP("1000000.pinctrl", 44, "reset", GPIO_ACTIVE_HIGH),
		{},
	},
};

struct dect_board {
	const char *compatible;
	const char *transport;
	struct gpiod_lookup_table *gpio_lookup;
};

static const struct dect_board dect_boards[] = {
	{
		.compatible = "avm,fritzbox-4050",
		.transport = "ipq50xx-lpass",
		.gpio_lookup = &fritzbox4050_gpio_lookup,
	},
};

struct opendectcell {
	struct miscdevice misc;
	struct mutex lock;
	const struct dect_board *board;
	struct gpio_desc *reset;
	bool opened;
};

static struct opendectcell dect;

/* ---- LPASS bench [CR 4050/A-0011] ------------------------------------ */

#define GCC_PHYS	0x01800000	/* gcc: clock-controller@1800000 */
#define GCC_LPASS_BCR_OFF 0x2e000
#define TLMM_PHYS	0x01000000
#define TLMM_SIZE	0x00030000
#define LPASS_PHYS	0x0a000000	/* clock controller .. LPAIF + DMA */
#define LPASS_SIZE	0x00400000

static void __iomem *lp, *tlmm, *gcc_bcr;
static struct clk *lp_clk[4];
static bool lp_running;
/*
 * /dev/dect0 was closed with LPASS left running (pcm_off()): a running STUB
 * that loses the bit clock never finds its frame sync again, so the next
 * dect-stubd (a service restart, a respawn) found no control slot until the
 * chip was booted afresh (2026-12-20). The clock and both DMA loops run on
 * with idle frames until the chip goes into reset (DECT_IOC_RESET 1), the
 * bench stops them or the module is unloaded.
 */
static bool lp_kept;
static DEFINE_MUTEX(lp_lock);
static struct dentry *lp_dir;

static inline void __iomem *A(u32 phys) { return lp + (phys - LPASS_PHYS); }
static inline u32 R(u32 a) { return readl(A(a)); }
static inline void W(u32 a, u32 v) { writel(v, A(a)); }
static inline void OR(u32 a, u32 v) { writel(readl(A(a)) | v, A(a)); }

/* M/N/D root: M, N, D at +8/+C/+10, config at +4, command (update) at +0. */
static void lp_mnd(u32 root, u32 m, u32 n, u32 d, u32 cfg)
{
	W(root + 0x8, m);
	W(root + 0xc, n);
	W(root + 0x10, d);
	OR(root + 0x4, cfg);
	OR(root, 1);
}

static int lp_poll(u32 a, u32 bit, unsigned int step_ms, unsigned int tries)
{
	while (tries--) {
		if (R(a) & bit)
			return 0;
		msleep(step_ms);
	}
	return -ETIMEDOUT;
}

static void lp_pll(u32 base, u32 refsel, u32 user, bool update)
{
	if (R(base))
		return;	/* already running */
	W(refsel, 0);
	if (!update)
		OR(base + 0x14, 0x4);
	OR(base + 0x4, 25);
	W(base + 0x8, 0x99999999);
	W(base + 0xc, 0x99);
	OR(base + 0x10, user);
	OR(base, 0x2);
	msleep(15);
	if (update) {
		OR(base, BIT(22));
		msleep(15);
	}
	OR(base, 0x4);
	msleep(update ? 15 : 5);
}

static void lp_pll_lock(u32 base)
{
	if (lp_poll(base, BIT(31), 1, 21))
		pr_warn("openDECTcell: LPASS PLL %#x not locked\n", base);
	OR(base, 1);
	OR(base + 0x10, 0xf);
}

static int lp_gcc_on(void)
{
	static const unsigned int ids[4] = {
		GCC_SNOC_LPASS_AXIM_CLK, GCC_SNOC_LPASS_SWAY_CLK,
		GCC_LPASS_CORE_AXIM_CLK, GCC_LPASS_SWAY_CLK,
	};
	struct of_phandle_args spec = { .args_count = 1 };
	struct clk *src;
	unsigned int i;
	int ret = 0;

	spec.np = of_find_compatible_node(NULL, NULL, "qcom,gcc-ipq5018");
	if (!spec.np)
		return -ENODEV;

	/* Release the LPASS block reset; no assert pulse on IPQ5018. */
	writel(readl(gcc_bcr) & ~1u, gcc_bcr);

	spec.args[0] = LPASS_AXIM_CLK_SRC;
	src = of_clk_get_from_provider(&spec);
	if (!IS_ERR(src)) {
		clk_set_rate(src, 133333334);
		clk_put(src);
	}
	spec.args[0] = LPASS_SWAY_CLK_SRC;
	src = of_clk_get_from_provider(&spec);
	if (!IS_ERR(src)) {
		clk_set_rate(src, 66666667);
		clk_put(src);
	}
	for (i = 0; i < ARRAY_SIZE(ids); i++) {
		if (lp_clk[i])
			continue;
		spec.args[0] = ids[i];
		lp_clk[i] = of_clk_get_from_provider(&spec);
		if (IS_ERR(lp_clk[i])) {
			ret = PTR_ERR(lp_clk[i]);
			lp_clk[i] = NULL;
			break;
		}
		ret = clk_prepare_enable(lp_clk[i]);
		if (ret) {
			clk_put(lp_clk[i]);
			lp_clk[i] = NULL;
			break;
		}
	}
	of_node_put(spec.np);
	return ret;
}

/* LPASS-internal clock init, in the order of [CR 4050/A-0011] §1a. */
static int lp_cc_init(void)
{
	static const u32 roots[] = {
		0x0a00f000, 0x0a010000, 0x0a011000, 0x0a012000, 0x0a013000,
		0x0a014000, 0x0a015000, 0x0a016000, 0x0a019000, 0x0a01b000,
		0x0a01d000, 0x0a020000, 0x0a021000, 0x0a022000, 0x0a035000,
	};
	static const u32 branches1[] = {
		0x0a008004, 0x0a01f000, 0x0a01e000, 0x0a016098, 0x0a008004,
		0x0a027000, 0x0a028000, 0x0a015014, 0x0a01c000, 0x0a023000,
	};
	static const u32 branches2[] = {
		0x0a09d000, 0x0a035014, 0x0a21b000, 0x0a20b000,
		0x0a020014, 0x0a021014, 0x0a022014,
		0x0a00f01c, 0x0a00f018, 0x0a00f014,
		0x0a01001c, 0x0a010018, 0x0a01101c, 0x0a011018,
		0x0a019014,
		0x0a035018, 0x0a03501c, 0x0a035020, 0x0a036000,
		0x0a040000, 0x0a040004,
		0x0a03a000, 0x0a03b000,
	};
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(roots); i++) {
		OR(roots[i], 0x2);
		OR(roots[i], 0x1);
	}
	OR(0x0a033000, 1);

	lp_pll(0x0a000000, 0x0a002000, 0x01100000, false);	/* audio */
	lp_pll(0x0a001000, 0x0a003000, 0x01100100, true);	/* digital */

	lp_mnd(0x0a010000, 1, 0xfffb, 0xfffa, 0x2600);	/* primary */
	OR(0x0a010018, 0);
	lp_mnd(0x0a011000, 1, 0xfffb, 0xfffa, 0x2600);	/* secondary */
	OR(0x0a011018, 0);

	lp_mnd(0x0a00f000, 1, 0xfb, 0xfa, 0x2600);	/* speaker */
	lp_mnd(0x0a019000, 1, 0xfb, 0xfa, 0x0600);	/* PCM output enable */
	lp_mnd(0x0a035000, 1, 0xfc, 0xfb, 0x0500);	/* QoS latency counter */
	lp_mnd(0x0a015000, 1, 0xfd, 0xfc, 0x0500);	/* A/V timer */

	lp_pll_lock(0x0a001000);
	lp_pll_lock(0x0a000000);

	lp_mnd(0x0a01d000, 1, 0xfc, 0xfb, 0x2100);	/* core */
	OR(0x0a01a004, 0x0101);				/* sleep */
	OR(0x0a01a000, 1);
	lp_mnd(0x0a014000, 1, 0xfd, 0xfc, 0x2100);	/* always-on */
	lp_mnd(0x0a016000, 1, 0xfe, 0xfd, 0x2100);	/* resampler */
	for (i = 0; i < ARRAY_SIZE(branches1); i++)
		W(branches1[i], 1);

	/* Power switch (GDSC). */
	OR(0x0a00b000, 0x5000);
	OR(0x0a016098, 0x10);
	OR(0x0a01e000, 0x210);
	W(0x0a00b000, R(0x0a00b000) & ~1u);
	if (lp_poll(0x0a00b000, BIT(31), 20, 30)) {
		pr_err("openDECTcell: LPASS power switch did not come on\n");
		return -ETIMEDOUT;
	}
	for (i = 0; i < ARRAY_SIZE(branches2); i++)
		W(branches2[i], 1);

	/* Reset pulses: low-power memory, then interface control. */
	W(0x0a203000, 0x80000000);
	W(0x0a203000, 0);
	W(0x0a205000, 0x80000000);
	W(0x0a205000, 0);
	return 0;
}

#define PCM_CTL(i)	(0x0a3c1500 + 0x1000 * (i))
#define PCM_SEL(i)	(0x0a3c1200 + 0x1000 * (i))
#define TDM_CTL(i)	(0x0a3c1518 + 0x1000 * (i))
#define PCM_RST		BIT(31)
#define PCM_RX_RST	BIT(28)
#define PCM_TX_RST	BIT(27)
#define PCM_RX_EN	BIT(26)
#define PCM_TX_EN	BIT(25)
#define PCM_EN		BIT(24)

static const unsigned int bus_pins[] = { 24, 25, 26, 28, 29, 30 };

/* TLMM config: function in bits 2-5. Function 1 = audio_* on 24-30. */
static void lp_pinmux(unsigned int func)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(bus_pins); i++) {
		void __iomem *cfg = tlmm + 0x1000 * bus_pins[i];

		writel((readl(cfg) & ~(0xfu << 2)) | (func << 2), cfg);
	}
}

static int lp_dma_setup(void);
static void lp_dma_teardown(void);

/* 8 slots x 16 bit, host master on the secondary, delay 0 [CR 4050/A-0011]. */
static int lp_tdm_start(void)
{
	int ret;

	ret = lp_gcc_on();
	if (ret) {
		pr_err("openDECTcell: LPASS GCC clocks failed (%d)\n", ret);
		return ret;
	}
	ret = lp_cc_init();
	if (ret)
		return ret;

	/* Master bit clock on the secondary: 122.88 MHz / 120 = 1.024 MHz. */
	lp_mnd(0x0a011000, 1, 0xff88, 0xff87, 0x2600);
	OR(0x0a011018, 0);
	/* Mux: primary slave (1/1), secondary master (3/0). */
	W(0x0a010020, 1);
	W(0x0a08a000, 1);
	W(0x0a011020, 3);
	W(0x0a08b000, 0);

	OR(PCM_CTL(1), PCM_RST | PCM_TX_RST);
	OR(PCM_CTL(0), PCM_RST | PCM_RX_RST);
	ret = lp_dma_setup();
	if (ret)
		return ret;
	/* Secondary (TX, master). */
	W(PCM_SEL(1), 1);
	W(PCM_CTL(1), (R(PCM_CTL(1)) & ~0x43400u) | 0x42400u);
	W(TDM_CTL(1), (R(TDM_CTL(1)) & 0x80000000u) | 0x4403c07fu);
	W(0x0a3c2524, 0xff);
	W(0x0a3c2528, 0x00010000);
	/* Primary (RX, slave). */
	W(PCM_SEL(0), 1);
	W(PCM_CTL(0), (R(PCM_CTL(0)) & ~0x43800u) | 0x40800u);
	W(TDM_CTL(0), (R(TDM_CTL(0)) & 0x80000000u) | 0x44001e7fu);
	W(0x0a3c1520, 0xff);
	W(0x0a3c1528, 0x00010001);
	W(PCM_CTL(1), R(PCM_CTL(1)) & ~(PCM_RST | PCM_TX_RST));
	W(PCM_CTL(0), R(PCM_CTL(0)) & ~(PCM_RST | PCM_RX_RST));

	lp_pinmux(1);
	OR(PCM_CTL(0), PCM_EN | PCM_RX_EN);
	OR(PCM_CTL(1), PCM_EN | PCM_TX_EN);
	return 0;
}

/* AVM's stop order; clocks, PLLs and mux stay as they are. */
static void lp_tdm_stop(void)
{
	W(PCM_CTL(0), R(PCM_CTL(0)) & ~PCM_RX_EN);
	W(PCM_CTL(1), R(PCM_CTL(1)) & ~PCM_TX_EN);
	lp_dma_teardown();
	OR(PCM_CTL(1), PCM_RST | PCM_TX_RST);
	OR(PCM_CTL(0), PCM_RST | PCM_RX_RST);
	lp_pinmux(0);
}

/*
 * Interface DMA [CR 4050/A-0011 §5], no interrupt: RX on write-DMA 0, TX on
 * read-DMA 1, each with a ping-pong buffer of 2 x 512 bytes (32 frames of
 * 8 x 16 bit). Both are armed in "start" while the interfaces are in reset
 * and keep looping from then on: armed on a running interface the DMA never
 * moved, and taking the interfaces through reset later costs the chip its
 * frame sync (bench 2026-12-16). The TX buffer holds idle frames ("fill
 * <hex>", default 0xFFFF in every slot), so looping it is harmless. "capture" polls the current addresses every
 * ~0.5 ms: it copies each RX half out once the DMA has left it and, with
 * "tx=<slot>", refills each TX half so that the control slot carries the
 * bytes queued through opendectcell/txq, two per frame, low byte first, from
 * "delay=<ms>" on.
 */
#define WRDMA0_CTL	0x0a3d8000
#define WRDMA0_CUR	0x0a3d800c
#define WRDMA_IF_MASK	(0x1fu << 12)
#define RX_DMA_CTL	0x00c6100eu	/* burst-8, 4 words/sample, primary, wm 8 */
#define RDDMA1_CTL	0x0a3cd000
#define RDDMA1_CUR	0x0a3cd00c
#define RDDMA_IF_MASK	(0xfu << 12)
#define TX_DMA_CTL	0x1023200eu	/* burst-8, 4 words/sample, secondary, wm 8 */
#define CAP_PERIOD	512
#define CAP_FRAMES	(CAP_PERIOD / 16)
#define CAP_BYTES_MS	128		/* 8 kHz x 8 slots x 2 bytes */
#define CAP_MAX_MS	2000
#define TXQ_MAX		4096

static u8 *rx_va;
static u16 *tx_va;
static dma_addr_t rx_phys, tx_phys;
static u8 *cap_buf;
static size_t cap_len;
static u8 txq[TXQ_MAX];
static size_t txq_len, txq_pos;
static u16 tx_fill = 0xffff;	/* "fill <hex>": idle word of every TX slot */
static struct {
	u32 rx_min, rx_max, rx_halves, tx_min, tx_max, tx_halves, polls;
	u32 raw0, raw1;
	u32 tx_first_frame;	/* frame index of the first queued byte sent */
	int err, tx_slot;
} cap;

static void lp_dma_off(void)
{
	W(WRDMA0_CTL, R(WRDMA0_CTL) & ~(WRDMA_IF_MASK | 1));
	W(RDDMA1_CTL, R(RDDMA1_CTL) & ~(RDDMA_IF_MASK | 1));
}

static void lp_tx_idle(u16 *buf, unsigned int words)
{
	while (words--)
		*buf++ = tx_fill;
}

/* Disable, reset, release, then base/length/period, control, enable. */
static void lp_dma_arm(u32 ctl_reg, u32 ctl, u32 phys)
{
	unsigned int i;

	W(ctl_reg, R(ctl_reg) & ~1u);
	W(ctl_reg, 0x80000000);
	for (i = 0; i < 20; i++) {
		W(ctl_reg, ctl);
		if (!(R(ctl_reg) & BIT(31)))
			break;
		msleep(1);
	}
	W(ctl_reg + 4, phys & 0xfffffff0u);
	W(ctl_reg + 8, 2 * CAP_PERIOD / 4 - 1);
	W(ctl_reg + 0x10, CAP_PERIOD / 4 - 1);
	W(ctl_reg, ctl);
	OR(ctl_reg, 1);
}

static void lp_dma_free(void)
{
	struct device *dev = dect.misc.this_device;

	if (rx_va)
		dma_free_coherent(dev, 2 * CAP_PERIOD, rx_va, rx_phys);
	if (tx_va)
		dma_free_coherent(dev, 2 * CAP_PERIOD, tx_va, tx_phys);
	rx_va = NULL;
	tx_va = NULL;
}

/* Called from lp_tdm_start() with both interfaces in reset. */
static int lp_dma_setup(void)
{
	struct device *dev = dect.misc.this_device;

	rx_va = dma_alloc_coherent(dev, 2 * CAP_PERIOD, &rx_phys, GFP_KERNEL);
	tx_va = dma_alloc_coherent(dev, 2 * CAP_PERIOD, &tx_phys, GFP_KERNEL);
	if (!rx_va || !tx_va) {
		lp_dma_free();
		return -ENOMEM;
	}
	memset(rx_va, 0xee, 2 * CAP_PERIOD);
	lp_tx_idle(tx_va, CAP_PERIOD);
	lp_dma_arm(WRDMA0_CTL, RX_DMA_CTL, (u32)rx_phys);
	lp_dma_arm(RDDMA1_CTL, TX_DMA_CTL, (u32)tx_phys);
	return 0;
}

static void lp_dma_teardown(void)
{
	lp_dma_off();
	lp_dma_free();
}

/* Fill one TX half: idle frames, queued bytes in the control slot. */
static void lp_tx_fill(u16 *half, unsigned int *frame, unsigned int delay_fr)
{
	unsigned int f;

	lp_tx_idle(half, CAP_PERIOD / 2);
	for (f = 0; f < CAP_FRAMES; f++, (*frame)++) {
		if (cap.tx_slot < 0)
			continue;
		/* Unused control bytes are 0xFF (stub-pcm-control-channel.md). */
		half[f * 8 + cap.tx_slot] = 0xffff;
		if (*frame < delay_fr || txq_pos >= txq_len)
			continue;
		if (txq_pos == 0)
			cap.tx_first_frame = *frame;
		half[f * 8 + cap.tx_slot] = txq[txq_pos] |
			(txq_pos + 1 < txq_len ? txq[txq_pos + 1] << 8 : 0xff00);
		txq_pos += 2;
	}
}

static unsigned int lp_half(u32 cur_reg, dma_addr_t phys, bool *valid)
{
	u32 off = R(cur_reg) - (u32)phys;

	*valid = off < 2 * CAP_PERIOD;
	return off >= CAP_PERIOD;
}

static int lp_capture(unsigned int ms, int tx_slot, unsigned int delay_ms)
{
	size_t need = (size_t)ms * CAP_BYTES_MS;
	unsigned int next, tnext, tframe = 0, delay_fr = delay_ms * 8, extra = 0;
	bool ok;
	ktime_t t0;
	int ret = 0;

	if (!lp_running || !rx_va)
		return -ENOTCONN;
	if (!cap_buf)
		cap_buf = vmalloc(CAP_MAX_MS * CAP_BYTES_MS);
	if (!cap_buf)
		return -ENOMEM;

	memset(&cap, 0, sizeof(cap));
	cap.tx_slot = tx_slot;
	cap.tx_first_frame = ~0u;
	cap.rx_min = ~0u;
	cap.tx_min = ~0u;
	cap_len = 0;
	txq_pos = 0;
	next = lp_half(WRDMA0_CUR, rx_phys, &ok);
	tnext = lp_half(RDDMA1_CUR, tx_phys, &ok);
	t0 = ktime_get();
	/* After the capture, two more TX halves so the queue drains to idle. */
	while (cap_len < need || (tx_slot >= 0 && extra < 2)) {
		unsigned int h;
		bool moved = false;
		u32 c;

		cap.polls++;
		c = R(WRDMA0_CUR);
		cap.rx_min = min(cap.rx_min, c);
		cap.rx_max = max(cap.rx_max, c);
		c = R(RDDMA1_CUR);
		cap.tx_min = min(cap.tx_min, c);
		cap.tx_max = max(cap.tx_max, c);
		h = lp_half(RDDMA1_CUR, tx_phys, &ok);
		if (tx_slot >= 0 && ok && h != tnext) {
			/* The DMA has left half `tnext`: refill it. */
			lp_tx_fill(tx_va + tnext * CAP_PERIOD / 2, &tframe,
				   delay_fr);
			cap.tx_halves++;
			if (cap_len >= need && txq_pos >= txq_len)
				extra++;
			tnext ^= 1;
			moved = true;
		}
		h = lp_half(WRDMA0_CUR, rx_phys, &ok);
		if (ok && h != next && cap_len < need) {
			/* The DMA has left half `next`: copy it out. */
			memcpy(cap_buf + cap_len, rx_va + next * CAP_PERIOD,
			       CAP_PERIOD);
			cap_len += CAP_PERIOD;
			cap.rx_halves++;
			next ^= 1;
			moved = true;
		}
		if (moved)
			continue;
		if (ktime_ms_delta(ktime_get(), t0) > ms + 200) {
			ret = -ETIMEDOUT;
			break;
		}
		usleep_range(300, 600);
	}
	if (tx_slot >= 0)
		lp_tx_idle(tx_va, CAP_PERIOD);
	cap.raw0 = R(0x0a3c9008);
	cap.raw1 = R(0x0a3ca008);
	cap.err = ret;
	return ret;
}

/* ---- /dev/dect0 PCM transport (uAPI v2, as on the 7520) ---------------- */

/*
 * The same interface as opendectcell_pcm.c, so dect-stubd runs unchanged:
 * PCM_CONFIG, PCM_STEP 1..6, read() of whole dect_pcm_block records, write()
 * of whole transmit frames, poll(). Fixed geometry: 8 slots, 32 frames per
 * block (one DMA half), delay 0. Steps 1-3 and 5 only count; step 4 brings
 * LPASS up (lp_tdm_start(): clocks, master bit clock, interfaces, both DMA
 * channels looping); step 6 starts a 1 ms hrtimer that services the DMA
 * halves as the bench capture does, without the interrupt (SPI 27 has no
 * DT node to map it from). Empty transmit frames use the template, which on
 * this box defaults to 0xFFFF in the control slot 0 and 0x0000 elsewhere:
 * with 0xFFFF in every slot the STUB stays silent (docs/models/
 * 4050-DECT-analysis.md §2g).
 */
#define PCM_SLOTS	8
#define PCM_FPB		CAP_FRAMES
#define PCM_FRAME	(PCM_SLOTS * 2)
#define PCM_BLK		(sizeof(struct dect_pcm_block) + CAP_PERIOD)
#define PCM_RXQ		64		/* blocks: 256 ms */
#define PCM_TXQ		4096		/* frames: 64 KiB, 0.5 s */

static struct {
	unsigned int step;
	bool tx_on, timer_on;
	struct dect_pcm_config cfg;
	struct hrtimer timer;
	spinlock_t lock;
	wait_queue_head_t rwq, wwq;
	unsigned int rx_next, tx_next;
	u8 *rxq;
	unsigned int rx_head, rx_tail;	/* free-running block counters */
	u32 seq;
	bool lost;
	u8 *txq;
	unsigned int tx_head, tx_tail;	/* free-running frame counters */
	u8 tmpl[PCM_FRAME];
	struct dect_pcm_stats st;
} pcm;

static void pcm_tmpl_default(void)
{
	memset(pcm.tmpl, 0, sizeof(pcm.tmpl));
	pcm.tmpl[0] = 0xff;
	pcm.tmpl[1] = 0xff;
}

static void pcm_rx_block(unsigned int half)
{
	struct dect_pcm_block *b;

	if (pcm.rx_head - pcm.rx_tail >= PCM_RXQ) {
		pcm.st.dropped++;
		pcm.lost = true;
		pcm.seq++;
		return;
	}
	b = (struct dect_pcm_block *)(pcm.rxq + (pcm.rx_head % PCM_RXQ) * PCM_BLK);
	b->magic = DECT_PCM_BLOCK_MAGIC;
	b->seq = pcm.seq++;
	b->flags = pcm.lost ? DECT_PCM_BF_DROPPED : 0;
	b->len = CAP_PERIOD;
	b->ts_ns = ktime_get_ns();
	b->desc = half;
	b->desc_ctrl = 0;
	memcpy(b + 1, rx_va + half * CAP_PERIOD, CAP_PERIOD);
	pcm.lost = false;
	pcm.rx_head++;
	pcm.st.blocks++;
}

static void pcm_tx_half(unsigned int half)
{
	u8 *d = (u8 *)tx_va + half * CAP_PERIOD;
	unsigned int f;

	for (f = 0; f < PCM_FPB; f++, d += PCM_FRAME) {
		if (pcm.tx_on && pcm.tx_head != pcm.tx_tail) {
			memcpy(d, pcm.txq + (pcm.tx_tail % PCM_TXQ) * PCM_FRAME,
			       PCM_FRAME);
			pcm.tx_tail++;
			pcm.st.tx_frames++;
		} else {
			memcpy(d, pcm.tmpl, PCM_FRAME);
		}
	}
	pcm.st.tx_blocks++;
}

static enum hrtimer_restart pcm_tick(struct hrtimer *t)
{
	unsigned int h, n = 0;
	bool ok, tx = false;
	unsigned long flags;

	spin_lock_irqsave(&pcm.lock, flags);
	pcm.st.irqs++;
	h = lp_half(RDDMA1_CUR, tx_phys, &ok);
	if (ok && h != pcm.tx_next) {
		pcm_tx_half(pcm.tx_next);
		pcm.tx_next ^= 1;
		tx = true;
	}
	h = lp_half(WRDMA0_CUR, rx_phys, &ok);
	if (ok && h != pcm.rx_next) {
		pcm_rx_block(pcm.rx_next);
		pcm.rx_next ^= 1;
		n++;
	}
	if (!n)
		pcm.st.empty++;
	spin_unlock_irqrestore(&pcm.lock, flags);
	if (n)
		wake_up_interruptible(&pcm.rwq);
	if (tx)
		wake_up_interruptible(&pcm.wwq);
	hrtimer_forward_now(t, ms_to_ktime(1));
	return HRTIMER_RESTART;
}

static int pcm_config(struct dect_pcm_config *c)
{
	if (pcm.step)
		return -EBUSY;
	if ((c->slots && c->slots != PCM_SLOTS) ||
	    (c->frames_per_block && c->frames_per_block != PCM_FPB) ||
	    (c->n_desc && c->n_desc != 2) || c->rx_delay || c->tx_delay)
		return -EINVAL;
	c->slots = PCM_SLOTS;
	c->rx_delay = 0;
	c->tx_delay = 0;
	c->frames_per_block = PCM_FPB;
	c->n_desc = 2;
	c->flags = (c->flags & DECT_PCM_CF_TX) | DECT_PCM_CF_RX_DELAY_SET |
		   DECT_PCM_CF_TX_DELAY_SET;
	pcm.cfg = *c;
	return 0;
}

/* LPASS stays up for the next open (lp_kept): only idle frames go out. */
static void pcm_tx_idle_all(void)
{
	unsigned int f;

	for (f = 0; f < 2 * PCM_FPB; f++)
		memcpy((u8 *)tx_va + f * PCM_FRAME, pcm.tmpl, PCM_FRAME);
}

/* Undo everything but the running LPASS (lp_kept); lp_lock held. */
static void pcm_off(void)
{
	if (pcm.timer_on) {
		hrtimer_cancel(&pcm.timer);
		pcm.timer_on = false;
	}
	if (pcm.step >= DECT_PCM_STEP_TDM && lp_running) {
		if (tx_va)
			pcm_tx_idle_all();
		lp_kept = true;
	}
	vfree(pcm.rxq);
	vfree(pcm.txq);
	pcm.rxq = NULL;
	pcm.txq = NULL;
	pcm.step = 0;
	pcm.tx_on = false;
	wake_up_interruptible(&pcm.rwq);
	wake_up_interruptible(&pcm.wwq);
}

static int pcm_step(unsigned int n)
{
	int ret;

	if (n == DECT_PCM_STEP_OFF) {
		pcm_off();
		return 0;
	}
	if (n != pcm.step + 1 &&
	    !(n == DECT_PCM_STEP_DMA && pcm.step == DECT_PCM_STEP_TDM))
		return -EINVAL;
	switch (n) {
	case DECT_PCM_STEP_TDM:
		if (lp_running && !lp_kept)
			return -EBUSY;	/* the debugfs bench has it */
		if (!lp_running) {
			ret = lp_tdm_start();
			if (ret)
				return ret;
			lp_running = true;
		}
		lp_kept = false;	/* ours again, still in sync */
		break;
	case DECT_PCM_STEP_DMA:
		pcm.rxq = vmalloc(PCM_RXQ * PCM_BLK);
		pcm.txq = vmalloc(PCM_TXQ * PCM_FRAME);
		if (!pcm.rxq || !pcm.txq) {
			vfree(pcm.rxq);
			vfree(pcm.txq);
			pcm.rxq = NULL;
			pcm.txq = NULL;
			return -ENOMEM;
		}
		memset(&pcm.st, 0, sizeof(pcm.st));
		pcm.rx_head = pcm.rx_tail = pcm.tx_head = pcm.tx_tail = 0;
		pcm.seq = 0;
		pcm.lost = false;
		pcm.tx_on = pcm.cfg.flags & DECT_PCM_CF_TX;
		pcm.rx_next = lp_half(WRDMA0_CUR, rx_phys, &(bool){0});
		pcm.tx_next = lp_half(RDDMA1_CUR, tx_phys, &(bool){0});
		hrtimer_start(&pcm.timer, ms_to_ktime(1), HRTIMER_MODE_REL);
		pcm.timer_on = true;
		break;
	default:
		break;
	}
	pcm.step = n;
	return 0;
}

static ssize_t dect_read(struct file *file, char __user *ubuf, size_t len,
			 loff_t *ppos)
{
	size_t done = 0;
	int ret;

	if (len < PCM_BLK)
		return -EINVAL;
	mutex_lock(&lp_lock);
	for (;;) {
		unsigned long flags;
		unsigned int avail;

		if (pcm.step != DECT_PCM_STEP_DMA || !pcm.rxq) {
			ret = -ENODATA;
			break;
		}
		spin_lock_irqsave(&pcm.lock, flags);
		avail = pcm.rx_head - pcm.rx_tail;
		spin_unlock_irqrestore(&pcm.lock, flags);
		while (avail && done + PCM_BLK <= len) {
			if (copy_to_user(ubuf + done, pcm.rxq +
					 (pcm.rx_tail % PCM_RXQ) * PCM_BLK, PCM_BLK)) {
				mutex_unlock(&lp_lock);
				return done ? done : -EFAULT;
			}
			spin_lock_irqsave(&pcm.lock, flags);
			pcm.rx_tail++;
			spin_unlock_irqrestore(&pcm.lock, flags);
			done += PCM_BLK;
			avail--;
		}
		if (done) {
			ret = 0;
			break;
		}
		if (file->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;
			break;
		}
		mutex_unlock(&lp_lock);
		ret = wait_event_interruptible(pcm.rwq,
				pcm.rx_head != pcm.rx_tail ||
				pcm.step != DECT_PCM_STEP_DMA);
		if (ret)
			return ret;
		mutex_lock(&lp_lock);
	}
	mutex_unlock(&lp_lock);
	return done ? done : ret;
}

static ssize_t dect_write(struct file *file, const char __user *ubuf,
			  size_t len, loff_t *ppos)
{
	size_t done = 0;
	int ret = 0;

	if (!len || len % PCM_FRAME)
		return -EINVAL;
	mutex_lock(&lp_lock);
	while (done < len) {
		unsigned long flags;
		unsigned int room;

		if (pcm.step != DECT_PCM_STEP_DMA || !pcm.tx_on || !pcm.txq) {
			ret = -ENODATA;
			break;
		}
		spin_lock_irqsave(&pcm.lock, flags);
		room = PCM_TXQ - (pcm.tx_head - pcm.tx_tail);
		spin_unlock_irqrestore(&pcm.lock, flags);
		while (room && done < len) {
			if (copy_from_user(pcm.txq + (pcm.tx_head % PCM_TXQ) *
					   PCM_FRAME, ubuf + done, PCM_FRAME)) {
				ret = -EFAULT;
				goto out;
			}
			spin_lock_irqsave(&pcm.lock, flags);
			pcm.tx_head++;
			spin_unlock_irqrestore(&pcm.lock, flags);
			done += PCM_FRAME;
			room--;
		}
		if (done == len)
			break;
		if (file->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;
			break;
		}
		mutex_unlock(&lp_lock);
		ret = wait_event_interruptible(pcm.wwq,
				pcm.tx_head - pcm.tx_tail < PCM_TXQ ||
				pcm.step != DECT_PCM_STEP_DMA);
		if (ret)
			return done ? done : ret;
		mutex_lock(&lp_lock);
	}
out:
	mutex_unlock(&lp_lock);
	return done ? done : ret;
}

static __poll_t dect_poll(struct file *file, poll_table *wait)
{
	__poll_t m = 0;

	poll_wait(file, &pcm.rwq, wait);
	poll_wait(file, &pcm.wwq, wait);
	if (pcm.step != DECT_PCM_STEP_DMA)
		return EPOLLERR;
	if (pcm.rx_head != pcm.rx_tail)
		m |= EPOLLIN | EPOLLRDNORM;
	if (pcm.tx_on && pcm.tx_head - pcm.tx_tail < PCM_TXQ)
		m |= EPOLLOUT | EPOLLWRNORM;
	return m;
}

static long pcm_ioctl(unsigned int cmd, unsigned long arg)
{
	void __user *u = (void __user *)arg;
	struct dect_pcm_config c;
	struct dect_pcm_regs r;
	struct dect_pcm_tx_frame tf;
	struct dect_pcm_stats st;
	unsigned long flags;
	unsigned int i;
	__u32 v;
	long ret = 0;

	mutex_lock(&lp_lock);
	switch (cmd) {
	case DECT_IOC_PCM_CONFIG:
		if (copy_from_user(&c, u, sizeof(c))) {
			ret = -EFAULT;
			break;
		}
		ret = pcm_config(&c);
		if (!ret && copy_to_user(u, &c, sizeof(c)))
			ret = -EFAULT;
		break;
	case DECT_IOC_PCM_STEP:
		ret = copy_from_user(&v, u, sizeof(v)) ? -EFAULT : pcm_step(v);
		break;
	case DECT_IOC_PCM_REGS:
		memset(&r, 0, sizeof(r));
		r.step = pcm.step;
		for (i = 0; i < ARRAY_SIZE(r.tlmm); i++)
			r.tlmm[i] = readl(tlmm + 0x1000 * (23 + i));
		if (copy_to_user(u, &r, sizeof(r)))
			ret = -EFAULT;
		break;
	case DECT_IOC_PCM_STATS:
		spin_lock_irqsave(&pcm.lock, flags);
		st = pcm.st;
		spin_unlock_irqrestore(&pcm.lock, flags);
		st.step = pcm.step;
		st.block_bytes = CAP_PERIOD;
		if (lp_running)
			st.int_status = R(0x0a3c9008);
		if (copy_to_user(u, &st, sizeof(st)))
			ret = -EFAULT;
		break;
	case DECT_IOC_PCM_TX_FRAME:
		if (copy_from_user(&tf, u, sizeof(tf))) {
			ret = -EFAULT;
			break;
		}
		if (tf.len != PCM_FRAME) {
			ret = -EINVAL;
			break;
		}
		spin_lock_irqsave(&pcm.lock, flags);
		memcpy(pcm.tmpl, tf.frame, PCM_FRAME);
		spin_unlock_irqrestore(&pcm.lock, flags);
		break;
	default:
		ret = -ENOTTY;
	}
	mutex_unlock(&lp_lock);
	return ret;
}

static void pcm_init(void)
{
	spin_lock_init(&pcm.lock);
	init_waitqueue_head(&pcm.rwq);
	init_waitqueue_head(&pcm.wwq);
	hrtimer_setup(&pcm.timer, pcm_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	pcm_tmpl_default();
}

/* opendectcell/txq: write appends raw bytes, write of zero length clears. */
static ssize_t lp_txq_write(struct file *f, const char __user *ubuf,
			    size_t len, loff_t *ppos)
{
	ssize_t ret = len;

	mutex_lock(&lp_lock);
	if (*ppos == 0)
		txq_len = 0;	/* each open+write sequence replaces the queue */
	if (txq_len + len > TXQ_MAX)
		ret = -ENOSPC;
	else if (copy_from_user(txq + txq_len, ubuf, len))
		ret = -EFAULT;
	else {
		txq_len += len;
		*ppos += len;
	}
	mutex_unlock(&lp_lock);
	return ret;
}

static ssize_t lp_txq_read(struct file *f, char __user *ubuf, size_t len,
			   loff_t *ppos)
{
	ssize_t ret;

	mutex_lock(&lp_lock);
	ret = simple_read_from_buffer(ubuf, len, ppos, txq, txq_len);
	mutex_unlock(&lp_lock);
	return ret;
}

static const struct file_operations lp_txq_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = lp_txq_read,
	.write = lp_txq_write,
	.llseek = default_llseek,
};

static ssize_t lp_rx_read(struct file *f, char __user *ubuf, size_t len,
			  loff_t *ppos)
{
	ssize_t ret;

	mutex_lock(&lp_lock);
	ret = cap_buf ? simple_read_from_buffer(ubuf, len, ppos, cap_buf, cap_len)
		      : 0;
	mutex_unlock(&lp_lock);
	return ret;
}

static const struct file_operations lp_rx_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = lp_rx_read,
	.llseek = default_llseek,
};

static ssize_t lp_tdm_write(struct file *f, const char __user *ubuf,
			    size_t len, loff_t *ppos)
{
	char buf[48] = {};
	unsigned int ms;
	int ret = 0;

	if (copy_from_user(buf, ubuf, min(len, sizeof(buf) - 1)))
		return -EFAULT;
	mutex_lock(&lp_lock);
	if (pcm.step && strncmp(buf, "fill ", 5)) {
		ret = -EBUSY;	/* /dev/dect0 owns LPASS */
	} else if (!strncmp(buf, "capture ", 8)) {
		const char *o;
		int slot = -1;
		unsigned int delay = 0;

		o = strstr(buf + 8, "tx=");
		if (o && sscanf(o + 3, "%d", &slot) != 1)
			slot = 8;
		o = strstr(buf + 8, "delay=");
		if (o && sscanf(o + 6, "%u", &delay) != 1)
			delay = CAP_MAX_MS + 1;
		if (sscanf(buf + 8, "%u", &ms) == 1 && ms && ms <= CAP_MAX_MS &&
		    slot < 8 && delay <= CAP_MAX_MS)
			ret = lp_capture(ms, slot, delay);
		else
			ret = -EINVAL;
	} else if (!strncmp(buf, "fill ", 5)) {
		ret = kstrtou16(strim(buf + 5), 16, &tx_fill);
		if (!ret && tx_va)
			lp_tx_idle(tx_va, CAP_PERIOD);
	} else if (sysfs_streq(buf, "start") && !lp_running) {
		ret = lp_tdm_start();
		lp_running = !ret;
	} else if (sysfs_streq(buf, "stop") && lp_running) {
		lp_tdm_stop();
		lp_running = false;
		lp_kept = false;
	} else if (strncmp(buf, "capture ", 8) && strncmp(buf, "fill ", 5) &&
		   !sysfs_streq(buf, "start") && !sysfs_streq(buf, "stop")) {
		ret = -EINVAL;
	}
	mutex_unlock(&lp_lock);
	return ret ? ret : len;
}

static int lp_tdm_show(struct seq_file *m, void *v)
{
	mutex_lock(&lp_lock);
	seq_printf(m, "running %d kept %d\n", lp_running, lp_kept);
	if (lp_running) {
		seq_printf(m, "audio pll mode %08x digital pll mode %08x gdsc %08x\n",
			   R(0x0a000000), R(0x0a001000), R(0x0a00b000));
		seq_printf(m, "sec root cmd %08x cfg %08x  pcm ctl rx %08x tx %08x\n",
			   R(0x0a011000), R(0x0a011004), R(PCM_CTL(0)),
			   R(PCM_CTL(1)));
		seq_printf(m, "tdm ctl rx %08x tx %08x\n", R(TDM_CTL(0)),
			   R(TDM_CTL(1)));
	}
	seq_printf(m, "capture err %d bytes %zu rx halves %u tx slot %d halves %u polls %u\n",
		   cap.err, cap_len, cap.rx_halves, cap.tx_slot, cap.tx_halves,
		   cap.polls);
	seq_printf(m, "rx cur %08x-%08x tx cur %08x-%08x irq raw %08x %08x\n",
		   cap.rx_min, cap.rx_max, cap.tx_min, cap.tx_max, cap.raw0,
		   cap.raw1);
	seq_printf(m, "tx fill %04x\n", tx_fill);
	seq_printf(m, "txq %zu bytes, sent %zu, first at frame %d\n", txq_len,
		   min(txq_pos, txq_len), (int)cap.tx_first_frame);
	mutex_unlock(&lp_lock);
	return 0;
}

static int lp_tdm_open(struct inode *inode, struct file *file)
{
	return single_open(file, lp_tdm_show, NULL);
}

static const struct file_operations lp_tdm_fops = {
	.owner = THIS_MODULE,
	.open = lp_tdm_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = single_release,
	.write = lp_tdm_write,
};

/* Sample the TLMM input bits of the bus pins for ~200 ms, count edges. */
static int lp_pins_show(struct seq_file *m, void *v)
{
	unsigned int edges[ARRAY_SIZE(bus_pins)] = {}, high[ARRAY_SIZE(bus_pins)] = {};
	u32 last[ARRAY_SIZE(bus_pins)];
	unsigned int i, n = 0;
	ktime_t t0 = ktime_get(), t1;
	s64 us;

	for (i = 0; i < ARRAY_SIZE(bus_pins); i++)
		last[i] = readl(tlmm + 0x1000 * bus_pins[i] + 4) & 1;
	do {
		for (i = 0; i < ARRAY_SIZE(bus_pins); i++) {
			u32 b = readl(tlmm + 0x1000 * bus_pins[i] + 4) & 1;

			edges[i] += b != last[i];
			high[i] += b;
			last[i] = b;
		}
		n++;
		if (!(n & 0xfff))
			cond_resched();
		t1 = ktime_get();
	} while (ktime_us_delta(t1, t0) < 200000);
	us = ktime_us_delta(t1, t0);
	seq_printf(m, "%u samples/pin in %lld us\n", n, us);
	for (i = 0; i < ARRAY_SIZE(bus_pins); i++)
		seq_printf(m, "gpio%u: edges %u (%lld/s) high %u%% func %u\n",
			   bus_pins[i], edges[i], edges[i] * 1000000LL / us,
			   high[i] * 100 / n,
			   (readl(tlmm + 0x1000 * bus_pins[i]) >> 2) & 0xf);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(lp_pins);

static int lp_bench_init(void)
{
	lp = ioremap(LPASS_PHYS, LPASS_SIZE);
	tlmm = ioremap(TLMM_PHYS, TLMM_SIZE);
	gcc_bcr = ioremap(GCC_PHYS + GCC_LPASS_BCR_OFF, 4);
	if (!lp || !tlmm || !gcc_bcr)
		return -ENOMEM;
	lp_dir = debugfs_create_dir("opendectcell", NULL);
	debugfs_create_file("tdm", 0600, lp_dir, NULL, &lp_tdm_fops);
	debugfs_create_file("pins", 0400, lp_dir, NULL, &lp_pins_fops);
	debugfs_create_file("rx", 0400, lp_dir, NULL, &lp_rx_fops);
	debugfs_create_file("txq", 0600, lp_dir, NULL, &lp_txq_fops);
	return 0;
}

static void lp_bench_exit(void)
{
	unsigned int i;

	debugfs_remove_recursive(lp_dir);
	mutex_lock(&lp_lock);
	if (pcm.step)
		pcm_off();
	if (lp_running)
		lp_tdm_stop();
	lp_running = false;
	lp_kept = false;
	mutex_unlock(&lp_lock);
	for (i = 0; i < ARRAY_SIZE(lp_clk); i++) {
		if (lp_clk[i]) {
			clk_disable_unprepare(lp_clk[i]);
			clk_put(lp_clk[i]);
			lp_clk[i] = NULL;
		}
	}
	vfree(cap_buf);
	cap_buf = NULL;
	if (gcc_bcr)
		iounmap(gcc_bcr);
	if (tlmm)
		iounmap(tlmm);
	if (lp)
		iounmap(lp);
}

static int dect_open(struct inode *inode, struct file *file)
{
	struct opendectcell *dw = &dect;
	int ret;

	ret = nonseekable_open(inode, file);
	if (ret)
		return ret;

	mutex_lock(&dw->lock);
	if (dw->opened) {
		ret = -EBUSY;
		goto out;
	}
	/*
	 * Claim the line in the state it has: the boot loader and the stock
	 * firmware leave the chip in reset (line low) until a firmware load,
	 * so opening /dev/dect0 alone must not start it.
	 */
	dw->reset = gpiod_get(dw->misc.this_device, "reset", GPIOD_ASIS);
	if (IS_ERR(dw->reset)) {
		ret = PTR_ERR(dw->reset);
		dw->reset = NULL;
		goto out;
	}
	dw->opened = true;
	file->private_data = dw;
	ret = 0;
out:
	mutex_unlock(&dw->lock);
	return ret;
}

/*
 * Leave the line driven as the last ioctl set it: after a good upload the
 * chip must keep running for dect-stubd. gpiod_put() does not change the
 * output.
 */
static void dect_close_locked(struct opendectcell *dw)
{
	if (dw->reset) {
		gpiod_put(dw->reset);
		dw->reset = NULL;
	}
}

static int dect_release(struct inode *inode, struct file *file)
{
	struct opendectcell *dw = file->private_data;

	mutex_lock(&lp_lock);
	if (pcm.step)
		pcm_off();
	mutex_unlock(&lp_lock);
	mutex_lock(&dw->lock);
	dect_close_locked(dw);
	dw->opened = false;
	mutex_unlock(&dw->lock);
	return 0;
}

static long dect_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct opendectcell *dw = file->private_data;
	struct dect_ioc_info info = {};
	__u32 value;
	int ret;

	switch (cmd) {
	case DECT_IOC_INFO:
		info.version = DECT_IOC_VERSION;
		info.stage = DECT_STAGE_B;
		info.features = DECT_FEATURE_RESET | DECT_FEATURE_PCM_RX;
		strscpy(info.board, dw->board->compatible, sizeof(info.board));
		strscpy(info.transport, dw->board->transport,
			sizeof(info.transport));
		if (copy_to_user((void __user *)arg, &info, sizeof(info)))
			return -EFAULT;
		return 0;
	case DECT_IOC_RESET:
		if (copy_from_user(&value, (void __user *)arg, sizeof(value)))
			return -EFAULT;
		if (value > 1)
			return -EINVAL;
		/*
		 * A chip going into reset gets booted afresh: LPASS kept from the
		 * last daemon goes down, so the boot sees the order that worked
		 * (upload with the bus idle, the clock from dect-stubd's step 4).
		 */
		if (value) {
			mutex_lock(&lp_lock);
			if (lp_kept && !pcm.step) {
				lp_tdm_stop();
				lp_running = false;
				lp_kept = false;
			}
			mutex_unlock(&lp_lock);
		}
		mutex_lock(&dw->lock);
		/* RESET(1) -> the line low; RESET(0) -> high. */
		ret = dw->reset ? gpiod_direction_output(dw->reset, !value)
				: -ENODEV;
		mutex_unlock(&dw->lock);
		return ret;
	case DECT_IOC_STRAP:
		/* No strap on the DCX81: releasing is a no-op, driving is not. */
		if (copy_from_user(&value, (void __user *)arg, sizeof(value)))
			return -EFAULT;
		return value ? -EOPNOTSUPP : 0;
	case DECT_IOC_PCM_CONFIG:
	case DECT_IOC_PCM_STEP:
	case DECT_IOC_PCM_REGS:
	case DECT_IOC_PCM_STATS:
	case DECT_IOC_PCM_TX_FRAME:
		return pcm_ioctl(cmd, arg);
	case DECT_IOC_CAPTURE:
		return -EOPNOTSUPP;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations dect_fops = {
	.owner = THIS_MODULE,
	.open = dect_open,
	.release = dect_release,
	.read = dect_read,
	.write = dect_write,
	.poll = dect_poll,
	.unlocked_ioctl = dect_ioctl,
};

static int __init dect_init(void)
{
	const struct dect_board *board = NULL;
	struct device_node *root;
	const char *model = "unknown", *compatible = "unknown";
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(dect_boards); i++) {
		if (of_machine_is_compatible(dect_boards[i].compatible)) {
			board = &dect_boards[i];
			break;
		}
	}
	if (!board) {
		root = of_find_node_by_path("/");
		if (root) {
			of_property_read_string(root, "model", &model);
			of_property_read_string(root, "compatible", &compatible);
			of_node_put(root);
		}
		pr_err("opendectcell: unsupported board: model=%s compatible=%s\n",
		       model, compatible);
		return -ENODEV;
	}

	mutex_init(&dect.lock);
	dect.board = board;
	dect.misc.minor = MISC_DYNAMIC_MINOR;
	dect.misc.name = "dect0";
	dect.misc.mode = 0600;
	dect.misc.fops = &dect_fops;

	pcm_init();
	gpiod_add_lookup_table(board->gpio_lookup);
	ret = misc_register(&dect.misc);
	if (ret) {
		gpiod_remove_lookup_table(board->gpio_lookup);
		return ret;
	}
	dma_coerce_mask_and_coherent(dect.misc.this_device, DMA_BIT_MASK(32));
	ret = lp_bench_init();
	if (ret) {
		lp_bench_exit();
		misc_deregister(&dect.misc);
		gpiod_remove_lookup_table(board->gpio_lookup);
		return ret;
	}
	pr_info("openDECTcell: chip control loaded for %s\n", board->compatible);
	return 0;
}

static void __exit dect_exit(void)
{
	lp_bench_exit();
	misc_deregister(&dect.misc);
	mutex_lock(&dect.lock);
	dect_close_locked(&dect);
	mutex_unlock(&dect.lock);
	gpiod_remove_lookup_table(dect.board->gpio_lookup);
	pr_info("openDECTcell: chip control unloaded\n");
}

module_init(dect_init);
module_exit(dect_exit);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("openDECTcell contributors");
MODULE_DESCRIPTION("DECT chip control for the AVM FRITZ!Box 4050");
