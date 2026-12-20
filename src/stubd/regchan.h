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

/*
 * Restarts of the transport in a row, with not one right read-back
 * between them, after which a restart alone is taken not to help: the
 * register channel itself, not the alignment, is wrong. Observed on a
 * 7490 (2026-12-19/20): 100 973 restarts in about 28 h, none of them
 * brought the value back; a boot, which sends the FPGA's initialisation
 * again, did.
 */
#define REGCHAN_RESEND_AFTER	3u

/* regchan_restarted() verdicts */
#define REGCHAN_RESTART	0	/* restart the transport */
#define REGCHAN_RESEND	2	/* restart it and send the FPGA's initialisation again */
#define REGCHAN_GIVEUP	(-2)	/* wrong after that too: the check is off now */

struct regchan {
	uint16_t addr;		/* anchor address, in word 0 */
	uint32_t value;		/* its value, word 1 << 16 | word 2 */
	int armed;		/* the value was read back right at least once */
	int tried;		/* the unarmed restart was asked for */
	int off;		/* gave up: never matched */
	unsigned int misses;	/* armed: rounds with another value, in a row */
	unsigned int unarmed;	/* unarmed: rounds with another value */
	unsigned long long seen, bad;	/* anchor rounds, and those that missed */
	unsigned long long good_at;	/* seen - bad at the last restart */
	unsigned int noluck;	/* restarts in a row without a right value */
	int resent;		/* the FPGA's initialisation was asked for again */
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

/*
 * The transport is about to be restarted for a miss: say how. can_resend:
 * the caller can send the FPGA's initialisation again (-F). REGCHAN_RESEND
 * after REGCHAN_RESEND_AFTER restarts in a row without a right value
 * between them, once until a right value comes again; REGCHAN_GIVEUP the
 * next time it would be asked for (or at once without can_resend): the
 * check is off then; else REGCHAN_RESTART.
 */
int regchan_restarted(struct regchan *c, int can_resend);

/*
 * The check gave up unarmed (REGCHAN_OFF): may the caller send the FPGA's
 * initialisation again and look once more? 1 once (the check is on again,
 * unarmed, and turns off for good at its next REGCHAN_OFF), then 0.
 */
int regchan_retry(struct regchan *c);

#endif /* OPENDECTCELL_REGCHAN_H */
