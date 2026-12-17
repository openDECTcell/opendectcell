// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Tests for src/stubd/fpgainit.c: the 7490 FPGA's initialisation. The
 * expected frames are the table of docs/models/7490-DECT-analysis.md §5b
 * ([CR WASP/A-0002 §1.7]); the code computes them from the register
 * writes, so the two must agree.
 */
#include "check.h"
#include "../src/stubd/fpgainit.h"

#include <string.h>

/* step, W0, W1, W2, W14: the doc's table, branch 0x3C bit 12 = 0 */
static const uint16_t table[23][5] = {
	{ 1, 0x0020, 0x0000, 0x0054, 0x0000 },
	{ 2, 0x0030, 0x0000, 0x0000, 0x0000 },
	{ 3, 0x0064, 0x0000, 0x0000, 0x0000 },
	{ 4, 0x0008, 0x0000, 0x0008, 0x0000 },
	{ 5, 0x0018, 0x0000, 0x0014, 0x0000 },
	{ 6, 0x0048, 0x0000, 0x0000, 0x0000 },
	{ 7, 0x0040, 0x0000, 0x0000, 0x0000 },
	{ 8, 0x0048, 0x0000, 0x0000, 0x0006 },
	{ 9, 0x0048, 0x0000, 0x0000, 0x00C6 },
	{ 10, 0x0048, 0x0000, 0x0000, 0x00C6 },
	{ 11, 0x0048, 0x0000, 0x0000, 0x00C2 },
	{ 12, 0x0048, 0x0000, 0x0000, 0x0042 },
	{ 13, 0x0040, 0x0000, 0x0000, 0x0042 },
	{ 14, 0x0048, 0x0000, 0x0000, 0x0042 },
	{ 15, 0x0064, 0x0000, 0x0000, 0x0042 },
	{ 16, 0x0040, 0x0000, 0x0006, 0x0042 },
	{ 17, 0x0048, 0x0000, 0x0006, 0x0042 },
	{ 18, 0x004C, 0x0000, 0x0001, 0x0042 },
	{ 19, 0x0050, 0x0000, 0x0001, 0x0042 },
	{ 20, 0x0028, 0x0009, 0xED00, 0x0042 },
	{ 21, 0x0028, 0x00A9, 0xED00, 0x0042 },
	{ 22, 0x0028, 0x0BA9, 0xED00, 0x0042 },
	{ 23, 0x0028, 0xCBA9, 0xED00, 0x0042 },
};

static void put(uint8_t *p, unsigned int w)
{
	p[0] = (uint8_t)(w >> 8);
	p[1] = (uint8_t)w;
}

int main(void)
{
	struct fpgainit f;
	struct fpgainit_cmd c[FPGAINIT_CMDS_MAX];
	size_t n1, n2, i;
	uint8_t frame[FPGAINIT_SLOTS * 2u], raw[4 * FPGAINIT_SLOTS * 2u];
	uint32_t v;

	CHECK(fpgainit_known("avm-tdm-fpga"));
	CHECK(!fpgainit_known("avm"));
	CHECK(!fpgainit_known(NULL));

	/* branch 0x3C bit 12 = 0: the whole table */
	fpgainit_reset(&f);
	n1 = fpgainit_first(&f, c, FPGAINIT_CMDS_MAX);
	CHECK_EQ(n1, 15);
	n2 = fpgainit_second(&f, 0, c + n1, FPGAINIT_CMDS_MAX - n1);
	CHECK_EQ(n2, 8);
	for (i = 0; i < n1 + n2 && i < 23; i++) {
		CHECK_EQ(c[i].step, table[i][0]);
		CHECK_EQ(c[i].w0, table[i][1]);
		CHECK_EQ(c[i].w1, table[i][2]);
		CHECK_EQ(c[i].w2, table[i][3]);
		CHECK_EQ(c[i].w14, table[i][4]);
		/* word 9 idles at 0 until the DECT writes */
		CHECK_EQ(c[i].w9, i < 19 ? 0x0000 : 0xFFFF);
		/* the 200 ms before B11 only */
		CHECK_EQ(c[i].pause_ms, i == 10 ? 200u : 0u);
	}
	/* the host's values behind the table ([CR WASP/A-0002 §1.7]) */
	CHECK_EQ(f.shadow[0x40 / 4], 0x01100776u);
	CHECK_EQ(f.shadow[0x48 / 4], 0x01100226u);
	CHECK_EQ(f.shadow[0x28 / 4], 0xCBA9ED00u);
	CHECK_EQ(f.shadow[0x50 / 4], 0u);	/* the one-shot bit went */
	CHECK_EQ(f.w14, 0x0042);

	/* branch 0x3C bit 12 = 1: one write of 0x3C instead of B16-B19 */
	fpgainit_reset(&f);
	n1 = fpgainit_first(&f, c, FPGAINIT_CMDS_MAX);
	n2 = fpgainit_second(&f, 0x0A0B1234u, c + n1,
			     FPGAINIT_CMDS_MAX - n1);
	CHECK_EQ(n2, 5);
	CHECK_EQ(c[n1].step, 16);
	CHECK_EQ(c[n1].w0, 0x003C);
	CHECK_EQ(c[n1].w1, 0x0020 | 0x0A0B);
	CHECK_EQ(c[n1].w2, 0x5060);
	CHECK_EQ(c[n1].w14, 0x0042);
	CHECK_EQ(c[n1 + 1].step, 20);
	CHECK_EQ(c[n1 + 4].w1, 0xCBA9);

	/* too little room: nothing */
	fpgainit_reset(&f);
	CHECK_EQ(fpgainit_first(&f, c, 14), 0);
	CHECK_EQ(fpgainit_second(&f, 0, c, 7), 0);

	/* a frame: words 0-2, 9 and 14 laid over, the rest kept */
	memset(frame, 0xAB, sizeof(frame));
	fpgainit_frame(frame, FPGAINIT_SLOTS, 0x0048, 0x0000, 0x0006,
		       0xFFFF, 0x0042);
	CHECK_EQ(frame[0], 0x00);
	CHECK_EQ(frame[1], 0x48);
	CHECK_EQ(frame[5], 0x06);
	CHECK_EQ(frame[18], 0xFF);
	CHECK_EQ(frame[28], 0x00);
	CHECK_EQ(frame[29], 0x42);
	CHECK_EQ(frame[6], 0xAB);
	CHECK_EQ(frame[27], 0xAB);

	/* read-back: the latest value of the register, words 0-2 */
	memset(raw, 0xff, sizeof(raw));
	put(raw, 0x003C);
	put(raw + 2, 0x0000);
	put(raw + 4, 0x1000);
	put(raw + 2 * FPGAINIT_SLOTS * 2u, 0x003C);
	put(raw + 2 * FPGAINIT_SLOTS * 2u + 2, 0x0001);
	put(raw + 2 * FPGAINIT_SLOTS * 2u + 4, 0x0000);
	CHECK(fpgainit_regread(raw, 4, FPGAINIT_SLOTS, 0x3C, &v));
	CHECK_EQ(v, 0x00010000u);
	CHECK(!fpgainit_regread(raw, 4, FPGAINIT_SLOTS, 0x28, &v));
	CHECK(!fpgainit_regread(raw, 4, 2, 0x3C, &v));

	return CHECK_DONE();
}
