// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Tests for src/stubd/regchan.c: the channel alignment check by content.
 * No hardware. The model is what the 7490's VR9 TDM showed (2026-12-14):
 * the FPGA reads its registers back round robin in words 0-2 of each frame
 * (address, value high, value low), and a channel that slips a frame shows
 * the anchor's address with a neighbour's value.
 */
#include "check.h"
#include "../src/stubd/regchan.h"

#include <string.h>

#define SLOTS	15u
#define NREG	26u			/* addresses 0x00..0x64, step 4 */
#define NF	(NREG * 8u)

static uint32_t reg_value(unsigned int i)
{
	return i == 0x28u / 4u ? 0xcba9ed00u : 0x1000u * i + 0x76u;
}

static void put(uint8_t *p, unsigned int w)
{
	p[0] = (uint8_t)(w >> 8);
	p[1] = (uint8_t)w;
}

/*
 * NF frames; word 0 is shifted by w0 frames against words 1 and 2 (0: in
 * step, 1: word 0 a frame ahead, as observed).
 */
static void make(uint8_t *raw, unsigned int w0)
{
	unsigned int f;

	memset(raw, 0xff, NF * SLOTS * 2u);
	for (f = 0; f < NF; f++) {
		uint8_t *w = raw + f * SLOTS * 2u;
		uint32_t v = reg_value(f % NREG);

		put(w, ((f + w0) % NREG) * 4u);
		put(w + 2, v >> 16);
		put(w + 4, v & 0xffffu);
	}
}

int main(void)
{
	static uint8_t raw[NF * SLOTS * 2u];
	struct regchan c;
	unsigned int b;

	/* parsing */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	CHECK_EQ(c.addr, 0x28);
	CHECK_EQ(c.value, 0xcba9ed00u);
	CHECK(regchan_parse(&c, "0x28") != 0);
	CHECK(regchan_parse(&c, "=1") != 0);
	CHECK(regchan_parse(&c, "0x28=") != 0);
	CHECK(regchan_parse(&c, "0x28=1x") != 0);
	CHECK(regchan_parse(&c, "0x10000=1") != 0);

	/* aligned: never fires, every round seen */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	make(raw, 0);
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), 0);
	CHECK_EQ(c.seen, 8);
	CHECK_EQ(c.bad, 0);

	CHECK(c.armed);

	/* armed, then word 0 a frame ahead: fires on the second bad round */
	make(raw, 1);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(c.bad, 1);
	CHECK_EQ(regchan_feed(&c, raw + NREG * SLOTS * 2u, NREG, SLOTS),
		 REGCHAN_SLIP);
	CHECK_EQ(c.bad, 2);

	/* one bad round between good ones: no alarm */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	for (b = 0; b < 8u; b++) {
		make(raw, b == 3u);
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	}
	CHECK_EQ(c.bad, 1);

	/* reset forgets the misses, not the arming */
	make(raw, 1);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	regchan_reset(&c);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK(c.armed);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_SLIP);

	/*
	 * Misaligned from the start: never armed, so one restart after
	 * REGCHAN_ARM_ROUNDS; after it, aligned, the check arms.
	 */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	make(raw, 1);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_SLIP);
	regchan_reset(&c);
	make(raw, 0);
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_FINE);
	CHECK(c.armed);
	CHECK(!c.off);

	/* a wrong anchor value: one restart, then off for good */
	CHECK_EQ(regchan_parse(&c, "0x28=0x12345678"), 0);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_SLIP);
	regchan_reset(&c);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_OFF);
	CHECK(c.off);
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_FINE);

	/* an idle bus (all ones) never shows the anchor */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	memset(raw, 0xff, sizeof(raw));
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), 0);
	CHECK_EQ(c.seen, 0);

	/* fewer than three slots: nothing to check */
	CHECK_EQ(regchan_feed(&c, raw, NF, 2), 0);

	/*
	 * Armed, then the register channel wrong for good (a 7490,
	 * 2026-12-19/20): restarts, then the FPGA's initialisation again,
	 * then off -- not a restart a second for ever.
	 */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	make(raw, 0);
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_FINE);
	CHECK(c.armed);
	make(raw, 1);
	for (b = 1; b < REGCHAN_RESEND_AFTER; b++) {
		CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_SLIP);
		CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESTART);
		regchan_reset(&c);
	}
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_SLIP);
	CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESEND);
	regchan_reset(&c);
	for (b = 1; b < REGCHAN_RESEND_AFTER; b++) {
		CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_SLIP);
		CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESTART);
		regchan_reset(&c);
	}
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_SLIP);
	CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_GIVEUP);
	CHECK(c.off);
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_FINE);

	/* a right value between restarts starts the count again */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	for (b = 0; b < 3u * REGCHAN_RESEND_AFTER; b++) {
		make(raw, 0);
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
		make(raw, 1);
		CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_SLIP);
		CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESTART);
		regchan_reset(&c);
	}
	CHECK(!c.off);

	/* the restart that helped resets the resend too */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	make(raw, 1);
	for (b = 1; b < REGCHAN_RESEND_AFTER; b++)
		CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESTART);
	CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESEND);
	make(raw, 0);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	for (b = 1; b < REGCHAN_RESEND_AFTER; b++)
		CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESTART);
	CHECK_EQ(regchan_restarted(&c, 1), REGCHAN_RESEND);

	/* without -F: restarts, then off */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	for (b = 1; b < REGCHAN_RESEND_AFTER; b++)
		CHECK_EQ(regchan_restarted(&c, 0), REGCHAN_RESTART);
	CHECK_EQ(regchan_restarted(&c, 0), REGCHAN_GIVEUP);
	CHECK(c.off);

	/*
	 * Never right on a bus taken over: off once (REGCHAN_OFF), then the
	 * caller sends the FPGA's initialisation and looks once more; right
	 * now, the check arms. A second REGCHAN_OFF is final.
	 */
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	make(raw, 1);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_SLIP);
	regchan_reset(&c);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_OFF);
	CHECK_EQ(regchan_retry(&c), 1);
	CHECK(!c.off);
	CHECK_EQ(regchan_retry(&c), 0);
	make(raw, 0);
	CHECK_EQ(regchan_feed(&c, raw, NF, SLOTS), REGCHAN_FINE);
	CHECK(c.armed);
	CHECK_EQ(regchan_parse(&c, "0x28=0xcba9ed00"), 0);
	make(raw, 1);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_SLIP);
	regchan_reset(&c);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_OFF);
	CHECK_EQ(regchan_retry(&c), 1);
	for (b = 1; b < REGCHAN_ARM_ROUNDS; b++)
		CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_FINE);
	CHECK_EQ(regchan_feed(&c, raw, NREG, SLOTS), REGCHAN_OFF);
	CHECK(c.off);
	CHECK_EQ(regchan_retry(&c), 0);

	return CHECK_DONE();
}
