// SPDX-License-Identifier: GPL-2.0-or-later
#include "dect_vendor.h"

#include <string.h>

const struct dect_vendor_ops *dect_vendor_ops_get(unsigned module)
{
	switch (module) {
#ifdef DECT_WITH_VENDOR_AVM
	case DECT_VENDOR_AVM:
		return &dect_vendor_avm;
#endif
	default:
		return NULL;
	}
}

void *dect_vendor_state(struct dect_vendor_hs *v, unsigned module)
{
	if (v->module != module) {
		memset(v, 0, sizeof(*v));
		v->module = (uint8_t)module;
	}
	return v->state;
}
