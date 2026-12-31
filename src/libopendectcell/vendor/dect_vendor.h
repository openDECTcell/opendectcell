/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Vendor modules (docs/vendor-specific-support.md §3, step C, and §8): what a
 * handset wants beyond the standards when it is a conversation and not a
 * value. One module per vendor. A handset gets one only by its profile
 * (vendor.module), and a build holds only those it was asked for
 * (make VENDOR=avm), by default none.
 *
 * A module reads the NWK messages of its own handset and offers messages for
 * it. It sees no keys, no other handset and no chip, and does no I/O.
 *
 * Nothing here depends on the build switch but dect_vendor_ops_get(): the
 * structures have the same layout with and without modules.
 */
#ifndef OPENDECTCELL_DECT_VENDOR_H
#define OPENDECTCELL_DECT_VENDOR_H

#include <stddef.h>
#include <stdint.h>

/* struct dect_hs_profile.vendor_module, in the order of the key's words */
#define DECT_VENDOR_NONE	0u
#define DECT_VENDOR_AVM		1u

/* Octets a module may keep per handset. */
#define DECT_VENDOR_STATE	128u

/* One handset's state, in the owner's table. All zero: nothing said yet. */
struct dect_vendor_hs {
	uint64_t state[DECT_VENDOR_STATE / 8u];	/* the module's own, see dect_vendor_state() */
	uint8_t  module;	/* whose state it is, DECT_VENDOR_* */
	uint8_t  linked;	/* the handset had a link at the last tick */
	uint8_t  paged;		/* paged once since its last location registration */
};

/*
 * A module. `state` is its DECT_VENDOR_STATE octets for this handset, aligned
 * for a uint64_t and all zero at first. Any of the functions may be NULL.
 */
struct dect_vendor_ops {
	const char *name;
	/* The handset registered its location: it may have forgotten what it was told. */
	void (*located)(void *state);
	/*
	 * A NWK message from the handset, len > 0, after the standard's own
	 * handling: radio data, not to be trusted. A word for the log if it was
	 * the module's, else NULL. With struct dect_base_cfg.auth_first the
	 * base calls rx and poll only once the handset has proved its key on
	 * this link; the last DECT_LINK_VENDOR_HELD (dect_link.h) with an
	 * <<ESCAPE-TO-PROPRIETARY>> from before are held and come first.
	 */
	const char *(*rx)(void *state, const uint8_t *msg, size_t len);
	/*
	 * The next NWK message for the handset, 0: none now. answers_only: the
	 * link is in a call, or the handset is not through its location
	 * registration, so nothing but answers to what it sent; the module has
	 * to see to that, the base cannot tell the two apart. *what is a word
	 * for the log. Asked once per tick, and only while nothing else waits
	 * on the link: one message at a time.
	 */
	size_t (*poll)(void *state, uint64_t now, int answers_only,
		       uint8_t *out, size_t cap, const char **what);
	/*
	 * Something to say, or an answer to wait for: a handset without a link
	 * is paged for it, once per location registration, a link paged up is
	 * kept a little longer, and a handset that has not proved its key is
	 * asked for it.
	 */
	int (*busy)(const void *state);
	/* The link went; what was not acknowledged was perhaps not heard. */
	void (*link_down)(void *state);
};

/* The module with this number, NULL: none, or not in this build. */
const struct dect_vendor_ops *dect_vendor_ops_get(unsigned module);

/* The module's state for a handset, emptied if it was another module's. */
void *dect_vendor_state(struct dect_vendor_hs *v, unsigned module);

/* vendor_avm.c, in a build with VENDOR=avm */
extern const struct dect_vendor_ops dect_vendor_avm;

#endif /* OPENDECTCELL_DECT_VENDOR_H */
