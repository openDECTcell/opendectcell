// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The 7490 FPGA's initialisation; see fpgainit.h. Written from
 * docs/models/7490-DECT-analysis.md §5b.
 */
#include "fpgainit.h"

#include <string.h>

int fpgainit_known(const char *name)
{
	return name && !strcmp(name, FPGAINIT_NAME);
}

void fpgainit_reset(struct fpgainit *f)
{
	memset(f, 0, sizeof(*f));
}

/*
 * Word 14 from the host's values: 0x48 bits 4-7 in bits 0-3, 0x48 bits
 * 8-11 in bits 5-8, 0x2C bit 17 in bit 4 and bit 18 in bit 9; the rest 0.
 */
static uint16_t ctrl_word(const struct fpgainit *f)
{
	uint32_t o = f->shadow[0x48 / 4], g = f->shadow[0x2C / 4];

	return (uint16_t)(((o >> 4) & 0xFu) | (((o >> 8) & 0xFu) << 5) |
			  (((g >> 17) & 1u) << 4) | (((g >> 18) & 1u) << 9));
}

/*
 * One write: the bits of mask from val, the others from the host's value,
 * or from what the FPGA read back (read, only bits outside mask count).
 * Appends the frame's words to out[*n].
 */
static void put(struct fpgainit *f, struct fpgainit_cmd *out, size_t *n,
		uint8_t step, uint8_t addr, uint32_t val, uint32_t mask,
		uint32_t read, unsigned int pause_ms)
{
	struct fpgainit_cmd *c = &out[(*n)++];
	uint32_t *sh = &f->shadow[addr / 4u];
	uint32_t v = (*sh & ~mask) | (val & mask) | (read & ~mask);

	*sh = v;
	c->step = step;
	c->pause_ms = pause_ms;
	c->w0 = addr;
	switch (addr) {
	case 0x40:
	case 0x48:
		/* bits 0-3 only; 0x48's bits 4-11 go by word 14 */
		c->w1 = 0;
		c->w2 = (uint16_t)(v & 0xFu);
		break;
	case 0x2C:
		/* bits 17 and 18 go by word 14 */
		c->w1 = (uint16_t)((v >> 16) & ~0x6u);
		c->w2 = (uint16_t)v;
		break;
	default:
		c->w1 = (uint16_t)(v >> 16);
		c->w2 = (uint16_t)v;
	}
	if (addr == 0x2C || addr == 0x40 || addr == 0x48)
		f->w14 = ctrl_word(f);
	if (addr == 0x50)
		*sh &= ~0x1111u;	/* one-shot bits, cleared once sent */
	c->w9 = f->w9;
	c->w14 = f->w14;
}

size_t fpgainit_first(struct fpgainit *f, struct fpgainit_cmd *out,
		      size_t cap)
{
	size_t n = 0;

	if (cap < 15)
		return 0;
	put(f, out, &n, 1, 0x20, 0x54, 0xFFu, 0, 0);	/* client registered */
	put(f, out, &n, 2, 0x30, 0, 0xFFFFFFFFu, 0, 0);	/* link ready */
	put(f, out, &n, 3, 0x64, 0, 0x1u, 0, 0);	/* FPGA init */
	put(f, out, &n, 4, 0x08, 0x08, 0x08u, 0, 0);	/* S0 TE */
	put(f, out, &n, 5, 0x18, 0x14, 0x14u, 0, 0);	/* S0 NT */
	/* SLIC reset */
	put(f, out, &n, 6, 0x48, 0x01100000u, 0x01100000u, 0, 0);
	put(f, out, &n, 7, 0x40, 0x01107770u, 0x0110FFF0u, 0, 0);
	put(f, out, &n, 8, 0x48, 0x60u, 0x60u, 0, 0);		/* SLIC 1 */
	put(f, out, &n, 9, 0x48, 0x600u, 0x600u, 0, 0);		/* SLIC 2 */
	put(f, out, &n, 10, 0x48, 0x6000u, 0x6000u, 0, 0);	/* SLIC 3 */
	/* 200 ms later: SLIC 1 and 2 found, SLIC 3 missing (the 7490) */
	put(f, out, &n, 11, 0x48, 0x20u, 0x70u, 0, 200);
	put(f, out, &n, 12, 0x48, 0x200u, 0x700u, 0, 0);
	put(f, out, &n, 13, 0x40, 0, 0x7000u, 0, 0);
	put(f, out, &n, 14, 0x48, 0, 0x7000u, 0, 0);
	put(f, out, &n, 15, 0x64, 0, 0x1u, 0, 0);
	return n;
}

size_t fpgainit_second(struct fpgainit *f, uint32_t reg3c,
		       struct fpgainit_cmd *out, size_t cap)
{
	size_t n = 0;

	if (cap < 8)
		return 0;
	if (reg3c & (1u << 12)) {
		/* bits 16-19 and 24-27 as the FPGA reported them */
		put(f, out, &n, 16, 0x3C, 0x00205060u, 0x0070F4FFu,
		    reg3c & 0x0F0F0000u, 0);
	} else {
		put(f, out, &n, 16, 0x40, 0x6u, 0xFu, 0, 0);
		put(f, out, &n, 17, 0x48, 0x6u, 0x6u, 0, 0);
		put(f, out, &n, 18, 0x4C, 0x1u, 0x1u, 0, 0);
		put(f, out, &n, 19, 0x50, 0x1u, 0x1u, 0, 0);
	}
	/* the DECT module: cross-connect DECT 1-4, and word 9 idles high */
	f->w9 = 0xFFFFu;
	put(f, out, &n, 20, 0x28, 0x0009ED00u, 0x000FFF00u, 0, 0);
	put(f, out, &n, 21, 0x28, 0x00A00000u, 0x00F00000u, 0, 0);
	put(f, out, &n, 22, 0x28, 0x0B000000u, 0x0F000000u, 0, 0);
	put(f, out, &n, 23, 0x28, 0xC0000000u, 0xF0000000u, 0, 0);
	return n;
}

static unsigned int word(const uint8_t *p)
{
	return (unsigned int)p[0] << 8 | p[1];
}

int fpgainit_regread(const uint8_t *raw, size_t frames, unsigned int slots,
		     uint16_t addr, uint32_t *val)
{
	size_t i;
	int got = 0;

	if (slots < 3u)
		return 0;
	for (i = 0; i < frames; i++) {
		const uint8_t *w = raw + i * slots * 2u;

		if (word(w) != addr)
			continue;
		*val = (uint32_t)word(w + 2) << 16 | word(w + 4);
		got = 1;
	}
	return got;
}

static void put_word(uint8_t *frame, unsigned int slots, unsigned int w,
		     uint16_t v)
{
	if (w >= slots)
		return;
	frame[2u * w] = (uint8_t)(v >> 8);
	frame[2u * w + 1u] = (uint8_t)v;
}

void fpgainit_frame(uint8_t *frame, unsigned int slots, uint16_t w0,
		    uint16_t w1, uint16_t w2, uint16_t w9, uint16_t w14)
{
	put_word(frame, slots, 0, w0);
	put_word(frame, slots, 1, w1);
	put_word(frame, slots, 2, w2);
	put_word(frame, slots, FPGAINIT_W_DECT1, w9);
	put_word(frame, slots, FPGAINIT_W_CTRL, w14);
}
