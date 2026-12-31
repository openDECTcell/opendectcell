// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Tests for src/libopendectcell/vendor/dect_vendor.c, with whatever modules
 * the build has (make check, make check VENDOR=avm). What dect_base does with
 * a module is in test_base.c.
 */
#include "check.h"
#include "../src/libopendectcell/vendor/dect_vendor.h"

#include <string.h>

static void test_a_build_has_the_modules_it_was_asked_for(void)
{
	const struct dect_vendor_ops *avm = dect_vendor_ops_get(DECT_VENDOR_AVM);

	CHECK(dect_vendor_ops_get(DECT_VENDOR_NONE) == NULL);
	CHECK(dect_vendor_ops_get(DECT_VENDOR_AVM + 1u) == NULL);
	CHECK(dect_vendor_ops_get(255u) == NULL);
#ifdef DECT_WITH_VENDOR_AVM
	CHECK(avm == &dect_vendor_avm);
	CHECK(avm && strcmp(avm->name, "avm") == 0);
#else
	CHECK(avm == NULL);
#endif
}

static void test_the_state_belongs_to_one_module(void)
{
	struct dect_vendor_hs v;
	uint8_t *s;

	memset(&v, 0, sizeof(v));
	CHECK_EQ(sizeof(v.state), DECT_VENDOR_STATE);
	s = dect_vendor_state(&v, DECT_VENDOR_AVM);
	CHECK_EQ(s[0] | s[DECT_VENDOR_STATE - 1u], 0);
	s[0] = s[DECT_VENDOR_STATE - 1u] = 0x5A;
	v.linked = v.paged = 1;
	/* the same module finds it again, another one an empty one */
	s = dect_vendor_state(&v, DECT_VENDOR_AVM);
	CHECK_EQ(s[0], 0x5A);
	CHECK_EQ(s[DECT_VENDOR_STATE - 1u], 0x5A);
	CHECK_EQ(v.paged, 1u);
	s = dect_vendor_state(&v, DECT_VENDOR_AVM + 1u);
	CHECK_EQ(s[0] | s[DECT_VENDOR_STATE - 1u], 0);
	CHECK_EQ(v.linked | v.paged, 0);
	CHECK_EQ(v.module, DECT_VENDOR_AVM + 1u);
}

int main(void)
{
	test_a_build_has_the_modules_it_was_asked_for();
	test_the_state_belongs_to_one_module();
	return CHECK_DONE();
}
