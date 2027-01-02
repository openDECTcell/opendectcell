// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Tests for src/libopendectcell/dect_lc.c: the ISO 8073 Cs-channel checksum (against
 * the ETSI EN 300 175-4 Annex B golden vectors) and Cs reassembly/segmentation.
 * No hardware.
 */
#include "check.h"
#include "../src/libopendectcell/dect_lc.h"

#include <string.h>

/* Annex B.4 EXAMPLE 1: data FE02 -> checksum FE00. EXAMPLE 2: 910001 -> B7B5. */
static void test_checksum_vectors(void)
{
	uint8_t f1[4] = { 0xFE, 0x02, 0x00, 0x00 };	/* 2 data + 2 csum octets */
	uint8_t f2[5] = { 0x91, 0x00, 0x01, 0x00, 0x00 };
	uint8_t cs[2];

	dect_lc_checksum(f1, sizeof(f1), 0, cs);
	CHECK_EQ(cs[0], 0xFE);
	CHECK_EQ(cs[1], 0x00);

	dect_lc_checksum(f2, sizeof(f2), 0, cs);
	CHECK_EQ(cs[0], 0xB7);
	CHECK_EQ(cs[1], 0xB5);
}

/* The link signature XORs into the checksum octets (X=high byte, Y=low byte). */
static void test_checksum_lsig(void)
{
	uint8_t f[5] = { 0x91, 0x00, 0x01, 0x00, 0x00 };
	uint8_t cs[2];

	dect_lc_checksum(f, sizeof(f), 0x1234, cs);
	CHECK_EQ(cs[0], 0xB7 ^ 0x12);
	CHECK_EQ(cs[1], 0xB5 ^ 0x34);
}

/* The frame length dect_lc_build() gives a LAPC frame with info_len octets. */
static size_t built_flen(size_t info_len)
{
	uint8_t lapc[DECT_LC_LAPC_MAX] = { 0 };
	uint8_t frame[DECT_LC_FRAME_MAX];

	lapc[2] = (uint8_t)(info_len << 2 | 1u);	/* LI, N = 1 */
	return dect_lc_build(lapc, 3u + info_len, 0, frame, sizeof(frame));
}

/* FLEN rounds (info + 5 overhead) up to a multiple of 5, capped by the channel. */
static void test_flen(void)
{
	CHECK_EQ(built_flen(0), 5);
	CHECK_EQ(built_flen(1), 10);	/* 1+5 = 6 -> 10 */
	CHECK_EQ(built_flen(5), 10);	/* 5+5 = 10 */
	CHECK_EQ(built_flen(22), 30);	/* spec worked example */
	CHECK_EQ(built_flen(63), 70);	/* 63+5 = 68 -> 70 (max) */
}

/* Build a Cs frame, then reassemble it fragment by fragment back to the LAPC frame. */
static void test_build_reassemble_roundtrip(void)
{
	uint8_t lapc[5] = { 0x13, 0x00, 0x09, 0xAA, 0xBB };	/* addr,ctrl,LI,info[2] */
	uint8_t frame[DECT_LC_FRAME_MAX];
	uint8_t out[DECT_LC_LAPC_MAX];
	struct dect_lc_rx rx;
	size_t flen, off;
	int r = 0;

	flen = dect_lc_build(lapc, sizeof(lapc), 0, frame, sizeof(frame));
	CHECK_EQ(flen, 10);		/* info_len 2 -> FLEN 10 */
	CHECK_EQ(frame[0], 0x13);
	CHECK_EQ(frame[5], 0xF0);	/* fill begins after the info field */

	dect_lc_rx_init(&rx, 0);
	for (off = 0; off < flen; off += DECT_LC_FRAG_LEN)
		r = dect_lc_rx_fragment(&rx, &frame[off], out, sizeof(out));
	CHECK_EQ(r, (int)sizeof(lapc));	/* the last fragment delivers the frame */
	CHECK_EQ(rx.stats.frames, 1);
	CHECK_EQ(memcmp(out, lapc, sizeof(lapc)), 0);
}

/*
 * A corrupted frame is dropped on the checksum once the link signature is
 * locked, and reassembly resynchronises.
 *
 * The signature cannot be checked on the *first* frame of a link, because the
 * PP signs with the low 16 bits of its PMID and that is what the first frame
 * teaches us -- so a checksum failure there carries no information and the
 * frame is taken at face value. This test therefore locks the signature with
 * one good frame before corrupting the next.
 */
static void test_reassemble_bad_checksum(void)
{
	uint8_t lapc[5] = { 0x13, 0x00, 0x09, 0xAA, 0xBB };
	uint8_t frame[DECT_LC_FRAME_MAX];
	uint8_t out[DECT_LC_LAPC_MAX];
	struct dect_lc_rx rx;
	size_t flen;
	int r1, r2;

	flen = dect_lc_build(lapc, sizeof(lapc), 0, frame, sizeof(frame));
	CHECK_EQ(flen, 10);

	dect_lc_rx_init(&rx, 0);
	dect_lc_rx_fragment(&rx, &frame[0], out, sizeof(out));
	r1 = dect_lc_rx_fragment(&rx, &frame[5], out, sizeof(out));
	CHECK_EQ(r1, 5);		/* good frame: signature now locked */
	CHECK_EQ(rx.lsig_locked, 1);

	frame[3] ^= 0x01;		/* flip one info bit */
	r1 = dect_lc_rx_fragment(&rx, &frame[0], out, sizeof(out));
	r2 = dect_lc_rx_fragment(&rx, &frame[5], out, sizeof(out));
	CHECK_EQ(r1, 0);		/* first fragment: more needed */
	CHECK_EQ(r2, -1);		/* checksum fails on the complete frame */
	CHECK_EQ(rx.stats.csum_errors, 1);
	CHECK_EQ(rx.stats.frames, 1);	/* only the good one */
	CHECK_EQ(rx.len, 0);		/* resynchronised */
	CHECK_EQ(rx.flen, 0);
}

/*
 * A link may open with a multi-fragment frame, not the short establishment
 * frame: when the FP pages a handset, the handset's page response is a full
 * message. The signature must be learned from it just the same -- getting
 * this wrong made every incoming call fail, on every retransmission.
 */
static void test_first_frame_multi_fragment(void)
{
	uint8_t lapc[23];
	uint8_t frame[DECT_LC_FRAME_MAX];
	uint8_t out[DECT_LC_LAPC_MAX];
	struct dect_lc_rx rx;
	size_t flen, i;
	int r = 0;

	/* A 20-octet information field, as a page response carries. */
	lapc[0] = 0x91;			/* an address the PP signs, not 0x11 */
	lapc[1] = 0x00;
	lapc[2] = (uint8_t)((20u << 2) | 1u);
	for (i = 3; i < sizeof(lapc); i++)
		lapc[i] = (uint8_t)i;

	flen = dect_lc_build(lapc, sizeof(lapc), 0x1234, frame, sizeof(frame));
	CHECK_EQ(flen, 25);

	dect_lc_rx_init(&rx, 0);	/* signature unknown, as on a new link */
	for (i = 0; i < flen; i += DECT_LC_FRAG_LEN)
		r = dect_lc_rx_fragment(&rx, &frame[i], out, sizeof(out));
	CHECK_EQ(r, (int)sizeof(lapc));
	CHECK_EQ(rx.lsig, 0x1234);
	CHECK_EQ(memcmp(out, lapc, sizeof(lapc)), 0);
	CHECK_EQ(rx.stats.csum_errors, 0);
}

/* A minimum (empty info) frame round-trips as a single 5-octet fragment. */
static void test_empty_info(void)
{
	uint8_t lapc[3] = { 0x11, 0x01, 0x01 };		/* RR-like, LI octet = 0 info */
	uint8_t frame[DECT_LC_FRAME_MAX];
	uint8_t out[DECT_LC_LAPC_MAX];
	struct dect_lc_rx rx;
	size_t flen;
	int r;

	flen = dect_lc_build(lapc, sizeof(lapc), 0, frame, sizeof(frame));
	CHECK_EQ(flen, 5);
	dect_lc_rx_init(&rx, 0);
	r = dect_lc_rx_fragment(&rx, frame, out, sizeof(out));
	CHECK_EQ(r, 3);
	CHECK_EQ(memcmp(out, lapc, 3), 0);
}

/*
 * A registered PP signs Cs frames with LSIG = low 16 bits of its PMID. The rx
 * learns that signature from the opening establishment frame and then validates
 * the rest of the link with it; a wrong signature is rejected once locked.
 */
static void test_lsig_autolearn(void)
{
	uint8_t est[3] = { 0x91, 0x00, 0x01 };		/* empty establishment frame */
	uint8_t data[5] = { 0x11, 0x02, 0x09, 0xAA, 0xBB };
	uint8_t frame[DECT_LC_FRAME_MAX];
	uint8_t out[DECT_LC_LAPC_MAX];
	struct dect_lc_rx rx;
	size_t flen, off;
	int r = 0;

	dect_lc_rx_init(&rx, 0);			/* start as if unregistered */

	flen = dect_lc_build(est, sizeof(est), 0x1101, frame, sizeof(frame));
	CHECK_EQ(flen, 5);
	r = dect_lc_rx_fragment(&rx, frame, out, sizeof(out));
	CHECK_EQ(r, 3);					/* accepted by learning LSIG */
	CHECK_EQ(rx.lsig, 0x1101);
	CHECK_EQ(rx.lsig_locked, 1);

	flen = dect_lc_build(data, sizeof(data), 0x1101, frame, sizeof(frame));
	for (off = 0; off < flen; off += DECT_LC_FRAG_LEN)
		r = dect_lc_rx_fragment(&rx, &frame[off], out, sizeof(out));
	CHECK_EQ(r, (int)sizeof(data));			/* same LSIG validates */
	CHECK_EQ(memcmp(out, data, sizeof(data)), 0);

	flen = dect_lc_build(data, sizeof(data), 0x2222, frame, sizeof(frame));
	for (off = 0; off < flen; off += DECT_LC_FRAG_LEN)
		r = dect_lc_rx_fragment(&rx, &frame[off], out, sizeof(out));
	CHECK_EQ(r, -1);				/* wrong LSIG now rejected */
}

/*
 * A LAPC I-frame of info_len octets with made-up contents; `seed` makes one
 * message differ from the next.
 */
static size_t make_lapc(uint8_t *lapc, size_t info_len, unsigned seed)
{
	size_t i;

	lapc[0] = 0x11;
	lapc[1] = (uint8_t)((seed & 1u) << 1);
	lapc[2] = (uint8_t)(info_len << 2 | 1u);
	for (i = 0; i < info_len; i++) {
		seed = seed * 1103515245u + 12345u;
		lapc[3 + i] = (uint8_t)(seed >> 16);
	}
	return 3u + info_len;
}

/*
 * Send a message with `lsig`, without fragment `drop` (-1: all of them) and with
 * one octet of fragment `spoil` changed (-1: none). *got counts what the
 * receiver delivers meanwhile, *same how often that was this very message,
 * intact.
 */
static void send_lapc(struct dect_lc_rx *rx, const uint8_t *lapc, size_t n, uint16_t lsig, int drop, int spoil,
		      unsigned *got, unsigned *same)
{
	uint8_t frame[DECT_LC_FRAME_MAX], out[DECT_LC_LAPC_MAX];
	size_t flen = dect_lc_build(lapc, n, lsig, frame, sizeof(frame)), off;

	CHECK(flen > 0);
	if (spoil >= 0)
		frame[(size_t)spoil * DECT_LC_FRAG_LEN + 2u] ^= 0x10u;	/* of the first fragment: the length */
	*got = *same = 0;
	for (off = 0; off < flen; off += DECT_LC_FRAG_LEN) {
		int r;

		if ((int)(off / DECT_LC_FRAG_LEN) == drop)
			continue;
		r = dect_lc_rx_fragment(rx, &frame[off], out, sizeof(out));
		if (r > 0) {
			(*got)++;
			/* with its last fragment, not before and not later */
			if ((size_t)r == n && !memcmp(out, lapc, n) && off + DECT_LC_FRAG_LEN == flen)
				(*same)++;
		}
	}
}

static const uint8_t info_lens[] = { 0, 5, 9, 15, 20, 63 };	/* 1 to 5 fragments, and 14 */
#define N_LENS	(sizeof(info_lens) / sizeof(info_lens[0]))

/*
 * One fragment of a message is lost, or arrives changed: that message is gone,
 * and the next one is received, whatever its length (EN 300 175-4 §6.1.2). The
 * fragments behind the gap used to be thrown away with the failed frame, the
 * start of the next message among them, and every repetition failed the same way
 * until LAPC gave the link up.
 */
static void test_next_message_after_a_damaged_fragment(void)
{
	static const uint16_t sigs[] = { 0x0000, 0x1234 };
	uint8_t first[DECT_LC_LAPC_MAX], next[DECT_LC_LAPC_MAX];
	unsigned got, same, k, a, c, seed, spoil;
	struct dect_lc_rx rx;

	for (k = 0; k < 2; k++)
	for (a = 0; a < N_LENS; a++)
	for (c = 0; c < N_LENS; c++)
	for (spoil = 0; spoil < 2; spoil++)
	for (seed = 1; seed <= 3; seed++) {
		size_t n1 = make_lapc(first, info_lens[a], seed);
		size_t n2 = make_lapc(next, info_lens[c], seed + 100u);
		int d, frags = (int)built_flen(info_lens[a]) / (int)DECT_LC_FRAG_LEN;

		for (d = 0; d < frags; d++) {
			dect_lc_rx_init(&rx, sigs[k]);
			send_lapc(&rx, first, n1, sigs[k], -1, -1, &got, &same);	/* the signature is known */
			CHECK_EQ(same, 1u);
			send_lapc(&rx, first, n1, sigs[k], spoil ? -1 : d, spoil ? d : -1, &got, &same);
			CHECK_EQ(got, 0u);			/* nothing of the damaged one */
			send_lapc(&rx, next, n2, sigs[k], -1, -1, &got, &same);
			CHECK_EQ(got, 1u);
			CHECK_EQ(same, 1u);
			send_lapc(&rx, first, n1, sigs[k], -1, -1, &got, &same);
			CHECK_EQ(got, 1u);
			CHECK_EQ(same, 1u);
			CHECK_EQ(rx.lsig, sigs[k]);
		}
	}
}

/*
 * The first fragment is lost and the second looks like the start of the longest
 * frame: the repetition does not wait for that one's end.
 */
static void test_a_false_length_does_not_hold_up_the_repetition(void)
{
	uint8_t lapc[DECT_LC_LAPC_MAX];
	size_t n = make_lapc(lapc, 20, 7);
	struct dect_lc_rx rx;
	unsigned got, same;

	lapc[5] = 0x11;		/* octets 1 to 3 of the second fragment: address, control, LI = 63 */
	lapc[6] = 0x00;
	lapc[7] = 0xFD;
	dect_lc_rx_init(&rx, 0x1234);
	send_lapc(&rx, lapc, n, 0x1234, -1, -1, &got, &same);
	CHECK_EQ(same, 1u);
	send_lapc(&rx, lapc, n, 0x1234, 0, -1, &got, &same);
	CHECK_EQ(got, 0u);
	send_lapc(&rx, lapc, n, 0x1234, -1, -1, &got, &same);
	CHECK_EQ(got, 1u);
	CHECK_EQ(same, 1u);
}

/*
 * With link signature 0 five zero octets have a valid checksum and a length of
 * 0, but not the address and length octets of a frame: inside a message they are
 * not taken for one. Neither is a frame with another signature.
 */
static void test_what_is_not_a_frame_is_not_delivered(void)
{
	uint8_t zeros[23] = { 0x11, 0x00, 20u << 2 | 1u }, other[8];
	struct dect_lc_rx rx;
	unsigned got, same;
	int d;

	for (d = -1; d < 5; d++) {
		dect_lc_rx_init(&rx, 0);
		send_lapc(&rx, zeros, sizeof(zeros), 0, -1, -1, &got, &same);
		CHECK_EQ(got, 1u);
		CHECK_EQ(same, 1u);
		if (d != 0) {		/* (a zero fragment where a frame is due is taken, as ever) */
			send_lapc(&rx, zeros, sizeof(zeros), 0, d, -1, &got, &same);
			CHECK_EQ(got, d < 0 ? 1u : 0u);
		}
		send_lapc(&rx, other, make_lapc(other, 5, 3), 0x2222, -1, -1, &got, &same);
		CHECK_EQ(got, 0u);
		send_lapc(&rx, zeros, sizeof(zeros), 0, -1, -1, &got, &same);
		CHECK_EQ(got, 1u);
		CHECK_EQ(same, 1u);
		CHECK_EQ(rx.lsig, 0u);
	}
}

/*
 * A part of a message may pass for a frame by chance. The message around it is
 * delivered all the same: each repetition has that part again, so if it cost the
 * message, no repetition would ever arrive.
 */
static void test_a_hit_inside_a_message_does_not_cost_the_message(void)
{
	static const uint8_t inner[] = { 0x11, 0x00, 0x01 };
	uint8_t lapc[DECT_LC_LAPC_MAX], frame[DECT_LC_FRAG_LEN];
	size_t n = make_lapc(lapc, 20, 7);
	struct dect_lc_rx rx;
	unsigned got, same;
	int i;

	CHECK_EQ(dect_lc_build(inner, sizeof(inner), 0x1234, frame, sizeof(frame)), sizeof(frame));
	memcpy(&lapc[10], frame, sizeof(frame));	/* the third fragment */
	dect_lc_rx_init(&rx, 0x1234);
	send_lapc(&rx, inner, sizeof(inner), 0x1234, -1, -1, &got, &same);
	CHECK_EQ(same, 1u);
	for (i = 0; i < 3; i++) {
		send_lapc(&rx, lapc, n, 0x1234, -1, -1, &got, &same);
		CHECK_EQ(same, 1u);
	}
	CHECK_EQ(rx.stats.csum_errors, 0u);
}

int main(void)
{
	test_checksum_vectors();
	test_checksum_lsig();
	test_flen();
	test_build_reassemble_roundtrip();
	test_reassemble_bad_checksum();
	test_first_frame_multi_fragment();
	test_empty_info();
	test_lsig_autolearn();
	test_next_message_after_a_damaged_fragment();
	test_a_false_length_does_not_hold_up_the_repetition();
	test_what_is_not_a_frame_is_not_delivered();
	test_a_hit_inside_a_message_does_not_cost_the_message();
	return CHECK_DONE();
}
