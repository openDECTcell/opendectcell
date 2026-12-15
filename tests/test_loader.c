// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Tests for src/fwload/loader.c against docs/stub-loader-protocol.md:
 * the DCX81 stage 1 (§4) and that the 441 stage 1 is unchanged by it.
 * The "chip" is a script of bytes it sends; everything the host writes
 * is recorded.
 */
#include "check.h"
#include "../src/fwload/loader.h"

#include <errno.h>
#include <string.h>

#define TO (-1000) /* script entry: one read times out */

struct fake {
	const int *rx;
	size_t rx_len, rx_pos;
	uint8_t tx[512];
	size_t tx_len;
	unsigned strap_calls, resets, bauds[8], nbauds;
};

static int f_read(void *ctx, unsigned timeout_ms)
{
	struct fake *f = ctx;
	(void)timeout_ms;
	if (f->rx_pos >= f->rx_len)
		return -ETIMEDOUT;
	int b = f->rx[f->rx_pos++];
	return b == TO ? -ETIMEDOUT : b;
}

static int f_poll(void *ctx)
{
	(void)ctx;
	return -EAGAIN;
}

static int f_write(void *ctx, const uint8_t *buf, size_t len)
{
	struct fake *f = ctx;
	if (f->tx_len + len > sizeof(f->tx))
		return -ENOSPC;
	memcpy(f->tx + f->tx_len, buf, len);
	f->tx_len += len;
	return 0;
}

static int f_baud(void *ctx, unsigned baud)
{
	struct fake *f = ctx;
	if (f->nbauds < 8)
		f->bauds[f->nbauds++] = baud;
	return 0;
}

static int f_reset(void *ctx, int asserted)
{
	struct fake *f = ctx;
	f->resets += asserted;
	return 0;
}

static int f_strap(void *ctx, int low)
{
	struct fake *f = ctx;
	(void)low;
	f->strap_calls++;
	return 0;
}

static void f_sleep(void *ctx, unsigned ms)
{
	(void)ctx;
	(void)ms;
}

static struct fwl_io make_io(struct fake *f)
{
	struct fwl_io io = { .ctx = f, .read_byte = f_read, .poll_byte = f_poll,
			     .write = f_write, .set_baud = f_baud,
			     .reset = f_reset, .strap = f_strap,
			     .sleep_ms = f_sleep };
	return io;
}

/* A first-level image as fwi_build_firstlevel() lays it out. */
static uint8_t first_buf[] = { 0x05, 0x00, 'a', 'b', 'c', 'd', 'e', 0x00 };
static const struct fwi_image first = { first_buf, sizeof(first_buf) };

static void fix_xor(uint8_t *buf, size_t len, size_t hdr)
{
	uint8_t x = 0;
	for (size_t i = hdr; i < len - 1; i++)
		x ^= buf[i];
	buf[len - 1] = x;
}

static void push_str(int *rx, size_t *n, const char *s)
{
	while (*s)
		rx[(*n)++] = (unsigned char)*s++;
}

static void test_banner_and_command(void)
{
	int rx[64];
	size_t n = 0;
	rx[n++] = 0x00;
	rx[n++] = '\r';
	push_str(rx, &n, "xHELLO DCX81");
	struct fake f = { .rx = rx, .rx_len = n };
	struct fwl_io io = make_io(&f);
	struct fwl_result res = { 0 };

	CHECK_EQ(fwl_stage1_dcx81(&io, &first, &res), 0);
	const uint8_t want[] = { 0x11, 0xBA, 0x5E, 0xBA, 0x05, 0x00, 0x00, 0x00,
				 'a', 'b', 'c', 'd', 'e' };
	CHECK_EQ(f.tx_len, sizeof(want));
	CHECK(!memcmp(f.tx, want, sizeof(want)));
}

static void test_no_banner(void)
{
	int rx[] = { TO, TO, TO, TO, TO, 'H' };
	struct fake f = { .rx = rx, .rx_len = sizeof(rx) / sizeof(rx[0]) };
	struct fwl_io io = make_io(&f);
	struct fwl_result res = { 0 };

	CHECK_EQ(fwl_stage1_dcx81(&io, &first, &res), -ETIMEDOUT);
	CHECK_EQ(f.tx_len, 0);
}

static void test_noise(void)
{
	int rx[32];
	size_t n = 0;
	for (int i = 0; i < 4; i++)
		rx[n++] = 0xFF;
	push_str(rx, &n, "HELLO DCX81");
	struct fake f = { .rx = rx, .rx_len = n };
	struct fwl_io io = make_io(&f);
	struct fwl_result res = { 0 };

	CHECK_EQ(fwl_stage1_dcx81(&io, &first, &res), -ETIMEDOUT);
	CHECK_EQ(f.tx_len, 0);
}

/* Full upload on the DCX81: banner, then the 441-style stage 2. */
static void test_upload_dcx81(void)
{
	uint8_t second_buf[] = { 0x00, 0x00, 0x00, 0x03, 'x', 'y', 'z', 0 };
	fix_xor(second_buf, sizeof(second_buf), 4);
	const struct fwi_image second = { second_buf, sizeof(second_buf) };

	int rx[64];
	size_t n = 0;
	push_str(rx, &n, "HELLO DCX81");
	rx[n++] = FWL_STX;
	rx[n++] = FWL_ACK;
	rx[n++] = second_buf[sizeof(second_buf) - 1];
	struct fake f = { .rx = rx, .rx_len = n };
	struct fwl_io io = make_io(&f);
	struct fwl_params p = { .mode_word = 0x120, .stage2_baud = 460800,
				.dcx81 = 1 };
	struct fwl_result res;

	CHECK_EQ(fwl_upload(&io, &p, &first, &second, &res), 0);
	CHECK_EQ(f.strap_calls, 0);
	CHECK_EQ(f.resets, 1);
	CHECK_EQ(res.stage1_baud, 9600);
	CHECK_EQ(f.bauds[f.nbauds - 1], 460800);
	/* stage 1: 8 + 5 bytes; stage 2: SOH, 4 header, 3 data, ACK */
	CHECK_EQ(f.tx_len, 13 + 1 + 4 + 3 + 1);
	CHECK_EQ(f.tx[13], FWL_SOH);
	CHECK_EQ(f.tx[f.tx_len - 1], FWL_ACK);
}

/* The 441 stage 1 still uses STX/SOH and the strap. */
static void test_upload_441_unchanged(void)
{
	uint8_t first441[] = { 0x05, 0x00, 'a', 'b', 'c', 'd', 'e', 0 };
	fix_xor(first441, sizeof(first441), 2);
	const struct fwi_image f1 = { first441, sizeof(first441) };
	uint8_t second_buf[] = { 0x00, 0x00, 0x00, 0x03, 'x', 'y', 'z', 0 };
	fix_xor(second_buf, sizeof(second_buf), 4);
	const struct fwi_image second = { second_buf, sizeof(second_buf) };

	int rx[] = { FWL_STX, FWL_ACK, first441[sizeof(first441) - 1],
		     FWL_STX, FWL_ACK, second_buf[sizeof(second_buf) - 1] };
	struct fake f = { .rx = rx, .rx_len = sizeof(rx) / sizeof(rx[0]) };
	struct fwl_io io = make_io(&f);
	struct fwl_params p = { .mode_word = 0x105, .stage2_baud = 115200 };
	struct fwl_result res;

	CHECK_EQ(fwl_upload(&io, &p, &f1, &second, &res), 0);
	CHECK_EQ(f.strap_calls, 2); /* slow mode: strap low, then release */
	const uint8_t want1[] = { FWL_SOH, 0x05, 0x00, 'a', 'b', 'c', 'd', 'e',
				  FWL_ACK };
	CHECK(f.tx_len > sizeof(want1));
	CHECK(!memcmp(f.tx, want1, sizeof(want1)));
}

int main(void)
{
	test_banner_and_command();
	test_no_banner();
	test_noise();
	test_upload_dcx81();
	test_upload_441_unchanged();
	return CHECK_DONE();
}
