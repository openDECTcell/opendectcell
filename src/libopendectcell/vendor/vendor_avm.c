// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * AVM's FRITZ!Fon handsets (issue #36). Empty so far: it is in the build
 * with VENDOR=avm, takes no message and sends none.
 */
#include "dect_vendor.h"

const struct dect_vendor_ops dect_vendor_avm = {
	.name = "avm",
};
