/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Channel alignment check by content, for a transport whose channels can
 * slip a frame apart (the VR9 TDM block on the 7490; work notes and
 * docs/models/7490-DECT-analysis.md §5a). On the 7490 the FPGA reads its
 * registers back in the first three words of every frame, round robin:
 * word 0 the address, words 1 and 2 the value's high and low half. One
 * register holds a known value (the anchor); when its address comes round
 * with another value, the three words are no longer from the same frame.
 * No I/O.
 */
#ifndef OPENDECTCELL_REGCHAN_H
#define OPENDECTCELL_REGCHAN_H

#include <stddef.h>
#include <stdint.h>

/* Anchor misses in a row that count as misaligned, once armed. */
#define REGCHAN_MISSES	2u
/*
 * Anchor rounds without a single match before the check acts unarmed
 * (about 1 s on the 7490: 26 registers, 8 kHz): a start that was
 * misaligned from the first frame gets one restart; if the value still
 * never comes, it is the wrong one (another bitstream) and the check
 * turns itself off.
 */
#define REGCHAN_ARM_ROUNDS	300u

/* regchan_feed() results */
#define REGCHAN_FINE	0
#define REGCHAN_SLIP	1	/* misaligned: restart the transport */
#define REGCHAN_OFF	(-1)	/* never matched: the check is off now */

struct regchan {
	uint16_t addr;		/* anchor address, in word 0 */
	uint32_t value;		/* its value, word 1 << 16 | word 2 */
	int armed;		/* the value was read back right at least once */
	int tried;		/* the unarmed restart was asked for */
	int off;		/* gave up: never matched */
	unsigned int misses;	/* armed: rounds with another value, in a row */
	unsigned int unarmed;	/* unarmed: rounds with another value */
	unsigned long long seen, bad;	/* anchor rounds, and those that missed */
};

/* "ADDR=VALUE", both numbers as strtoul() base 0 reads them; 0 if parsed. */
int regchan_parse(struct regchan *c, const char *spec);

/* Forget the misses (after a restart of the transport); armed stays. */
void regchan_reset(struct regchan *c);

/*
 * Feed frames of raw transport data: slots 16-bit words per frame, each high
 * byte first (bus order, as the TDM transport delivers it). REGCHAN_SLIP
 * once armed and REGCHAN_MISSES anchor rounds in a row carried another
 * value, or once unarmed after REGCHAN_ARM_ROUNDS; REGCHAN_OFF when it
 * gives up (once; afterwards REGCHAN_FINE); else REGCHAN_FINE. A block in
 * which the anchor address does not come round changes nothing.
 */
int regchan_feed(struct regchan *c, const uint8_t *raw, size_t frames,
		 unsigned int slots);

#endif /* OPENDECTCELL_REGCHAN_H */
