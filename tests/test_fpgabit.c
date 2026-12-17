// SPDX-License-Identifier: GPL-2.0-or-later
/* Tests for src/fwload/fpgabit.c on synthetic .bit files (no vendor data). */
#include "check.h"
#include "../src/fwload/fpgabit.h"

#include <errno.h>
#include <string.h>

static uint8_t buf[512];

static size_t put16(size_t p, unsigned v)
{
	buf[p] = (uint8_t)(v >> 8);
	buf[p + 1] = (uint8_t)v;
	return p + 2;
}

static size_t put_str(size_t p, char key, const char *s)
{
	size_t n = strlen(s) + 1u;

	buf[p++] = (uint8_t)key;
	p = put16(p, (unsigned)n);
	memcpy(buf + p, s, n);
	return p + n;
}

/* A well-formed file with data_len bytes of data and extra bytes after. */
static size_t build(unsigned data_len, unsigned extra)
{
	static const uint8_t opening[9] = { 0x0f, 0xf0, 0x0f, 0xf0, 0x0f,
					    0xf0, 0x0f, 0xf0, 0x00 };
	size_t p = 0;

	memset(buf, 0, sizeof(buf));
	p = put16(p, 9);
	memcpy(buf + p, opening, 9);
	p += 9;
	p = put16(p, 1);
	p = put_str(p, 'a', "test.ncd;UserID=0xFFFFFFFF");
	p = put_str(p, 'b', "3s100evq100");
	p = put_str(p, 'c', "2026/12/14");
	p = put_str(p, 'd', "12:00:00");
	buf[p++] = 'e';
	buf[p++] = 0;
	buf[p++] = 0;
	buf[p++] = (uint8_t)(data_len >> 8);
	buf[p++] = (uint8_t)data_len;
	for (unsigned i = 0; i < data_len + extra; i++)
		buf[p++] = (uint8_t)(0xA0 + i);
	return p;
}

int main(void)
{
	struct fpgabit_info info;
	size_t len;

	len = build(16, 0);
	CHECK_EQ(fpgabit_parse(buf, len, &info), 0);
	CHECK(!strcmp(info.part, "3s100evq100"));
	CHECK(!strcmp(info.date, "2026/12/14"));
	CHECK(!strcmp(info.time, "12:00:00"));
	CHECK(!strncmp(info.design, "test.ncd", 8));
	CHECK_EQ(info.data_len, 16);
	CHECK_EQ(info.trailing, 0);
	CHECK(info.data == buf + len - 16);
	CHECK_EQ(info.data[0], 0xA0);

	/* bytes after the data are reported, not taken */
	len = build(16, 3);
	CHECK_EQ(fpgabit_parse(buf, len, &info), 0);
	CHECK_EQ(info.data_len, 16);
	CHECK_EQ(info.trailing, 3);

	/* data length past the end */
	len = build(16, 0);
	CHECK_EQ(fpgabit_parse(buf, len - 1, &info), -EINVAL);
	/* every truncation fails cleanly */
	for (size_t cut = 0; cut < len; cut++)
		CHECK_EQ(fpgabit_parse(buf, cut, &info), -EINVAL);
	/* zero-length data */
	len = build(0, 0);
	CHECK_EQ(fpgabit_parse(buf, len, &info), -EINVAL);
	/* not a .bit file: raw data */
	memset(buf, 0xFF, 64);
	CHECK_EQ(fpgabit_parse(buf, 64, &info), -EINVAL);
	/* unknown key */
	len = build(4, 0);
	buf[13] = 'z';
	CHECK_EQ(fpgabit_parse(buf, len, &info), -EINVAL);
	CHECK_EQ(fpgabit_parse(NULL, 0, &info), -EINVAL);

	return CHECK_DONE();
}
