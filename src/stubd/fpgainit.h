/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The register writes that initialise an FPGA in the PCM path, and the
 * frames that carry them; no I/O. One sequence so far, "avm-tdm-fpga": the
 * FRITZ!Box 7490's FPGA as FRITZ!OS initialises it after configuration
 * (docs/models/7490-DECT-analysis.md §5b, [CR WASP/A-0002 §1.7, §2]).
 *
 * The FPGA takes one register command per frame in words 0-2 (byte address,
 * value bits 31-16, value bits 15-0); 0xFFFF there is no command. Word 14
 * is a control word that follows the host's value of register 0x48 (and
 * 0x2C) and stays in every frame. The host keeps a value per register
 * (the shadow): a write sets the bits of its mask, and the frame carries
 * the shadow, not the bits written. For registers 0x40 and 0x48 only bits
 * 0-3 travel in word 2 (word 1 is 0); bits 4-7 and 8-11 of 0x48 travel in
 * word 14.
 */
#ifndef OPENDECTCELL_FPGAINIT_H
#define OPENDECTCELL_FPGAINIT_H

#include <stddef.h>
#include <stdint.h>

#define FPGAINIT_NAME		"avm-tdm-fpga"
#define FPGAINIT_SLOTS		15u	/* words per frame */
#define FPGAINIT_W_DECT1	9u	/* DECT 1: idle 0 before the DECT writes */
#define FPGAINIT_W_CTRL		14u	/* the control word */
#define FPGAINIT_REG_POTS_ID	0x3Cu	/* bit 12 picks the POTS branch */
#define FPGAINIT_CMDS_MAX	32u
#define FPGAINIT_NO_REG		(26u * 4u)	/* word 0 at or above: no register */

/* One register command and the words that change with it. */
struct fpgainit_cmd {
	uint8_t  step;		/* B number of the doc's table (16 for 16') */
	uint16_t w0, w1, w2;	/* the command's words 0-2 */
	uint16_t w9;		/* word 9 from this frame on */
	uint16_t w14;		/* word 14 from this frame on */
	unsigned int pause_ms;	/* idle frames only, before this command */
};

/* The host's values of the registers the sequence touches (index: addr/4). */
struct fpgainit {
	uint32_t shadow[26];
	uint16_t w9, w14;
};

/* Is NAME a sequence this file knows? */
int fpgainit_known(const char *name);

/* A fresh host state: shadows 0, word 9 and word 14 at 0x0000. */
void fpgainit_reset(struct fpgainit *f);

/*
 * The commands before the POTS branch (B1-B15) into out; returns how
 * many, 0 if cap is too small.
 */
size_t fpgainit_first(struct fpgainit *f, struct fpgainit_cmd *out,
		      size_t cap);

/*
 * The rest (B16-B23), after register 0x3C was read back as reg3c (0 if it
 * was not: the vendor's host takes an unread register as 0). Bit 12 set:
 * one write of 0x3C replaces B16-B19. Returns how many, 0 if cap is too
 * small.
 */
size_t fpgainit_second(struct fpgainit *f, uint32_t reg3c,
		       struct fpgainit_cmd *out, size_t cap);

/*
 * The FPGA's read-back: in frames of raw transport data (slots 16-bit words
 * each, high byte first) find register addr in words 0-2. 1 and *val (its
 * latest value) if it came, else 0.
 */
int fpgainit_regread(const uint8_t *raw, size_t frames, unsigned int slots,
		     uint16_t addr, uint32_t *val);

/*
 * Lay the given words over a frame (slots words, high byte first): words 0-2,
 * 9 and 14. Other words keep what frame holds.
 */
void fpgainit_frame(uint8_t *frame, unsigned int slots, uint16_t w0,
		    uint16_t w1, uint16_t w2, uint16_t w9, uint16_t w14);

#endif /* OPENDECTCELL_FPGAINIT_H */
