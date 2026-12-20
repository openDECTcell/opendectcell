// SPDX-License-Identifier: GPL-2.0-or-later
/* Channel alignment check by content; see regchan.h. */
#include "regchan.h"

#include <stdlib.h>

int regchan_parse(struct regchan *c, const char *spec)
{
	char *end;
	unsigned long a, v;

	a = strtoul(spec, &end, 0);
	if (end == spec || *end != '=' || a > 0xffffu)
		return -1;
	spec = end + 1;
	v = strtoul(spec, &end, 0);
	if (end == spec || *end || v > 0xffffffffu)
		return -1;
	c->addr = (uint16_t)a;
	c->value = (uint32_t)v;
	c->seen = c->bad = 0;
	c->armed = c->tried = c->off = 0;
	c->misses = c->unarmed = 0;
	c->good_at = 0;
	c->noluck = 0;
	c->resent = 0;
	return 0;
}

void regchan_reset(struct regchan *c)
{
	c->misses = 0;
	c->unarmed = 0;
}

static unsigned int word(const uint8_t *p)
{
	return (unsigned int)p[0] << 8 | p[1];
}

int regchan_feed(struct regchan *c, const uint8_t *raw, size_t frames,
		 unsigned int slots)
{
	size_t f;

	if (slots < 3u || c->off)
		return REGCHAN_FINE;
	for (f = 0; f < frames; f++) {
		const uint8_t *w = raw + f * slots * 2u;

		if (word(w) != c->addr)
			continue;
		c->seen++;
		if (((uint32_t)word(w + 2) << 16 | word(w + 4)) == c->value) {
			c->armed = 1;
			c->misses = 0;
			continue;
		}
		c->bad++;
		if (c->armed) {
			if (++c->misses >= REGCHAN_MISSES)
				return REGCHAN_SLIP;
			continue;
		}
		if (++c->unarmed < REGCHAN_ARM_ROUNDS)
			continue;
		if (!c->tried) {
			c->tried = 1;
			return REGCHAN_SLIP;
		}
		c->off = 1;
		return REGCHAN_OFF;
	}
	return REGCHAN_FINE;
}

int regchan_restarted(struct regchan *c, int can_resend)
{
	unsigned long long good = c->seen - c->bad;

	if (good != c->good_at) {	/* a right value since the last one */
		c->noluck = 0;
		c->resent = 0;
	}
	c->good_at = good;
	if (++c->noluck < REGCHAN_RESEND_AFTER)
		return REGCHAN_RESTART;
	if (can_resend && !c->resent) {
		c->resent = 1;
		c->noluck = 0;
		return REGCHAN_RESEND;
	}
	c->off = 1;
	return REGCHAN_GIVEUP;
}

int regchan_retry(struct regchan *c)
{
	if (c->resent)
		return 0;
	c->resent = 1;
	c->off = 0;
	c->tried = 1;
	c->unarmed = 0;
	c->misses = 0;
	return 1;
}
