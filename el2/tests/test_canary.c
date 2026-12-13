/* SPDX-License-Identifier: MIT */
/* Host tests: the layer canary (vgic/canary.c, include/wel2_canary.h), task U-22. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "wel2_canary.h"

static uint8_t A[100000], B[7], C[50000];

static void fill(void)
{
	for (size_t i = 0; i < sizeof(A); i++)
		A[i] = (uint8_t)(i * 7 + 3);
	for (size_t i = 0; i < sizeof(B); i++)
		B[i] = (uint8_t)(0xa0 + i);
	for (size_t i = 0; i < sizeof(C); i++)
		C[i] = (uint8_t)(i ^ (i >> 8));
}

static unsigned set3(struct wel2_canary_region *r)
{
	r[0] = (struct wel2_canary_region){ "TEXT", A, sizeof(A) };
	r[1] = (struct wel2_canary_region){ "RODATA", B, sizeof(B) };
	r[2] = (struct wel2_canary_region){ "S2", C, sizeof(C) };
	return 3;
}

static void t_crc_vector(void)
{
	uint32_t s;

	CHECK_EQ(wel2_crc32("123456789", 9), 0xCBF43926u);
	CHECK_EQ(wel2_crc32("", 0), 0u);
	s = wel2_crc32_update(0xffffffffu, "1234", 4);       /* incremental == one shot */
	s = wel2_crc32_update(s, "56789", 5);
	CHECK_EQ(s ^ 0xffffffffu, 0xCBF43926u);
}

static void t_unchanged_over_ticks(void)
{
	struct wel2_canary_region r[3];
	struct wel2_canary c;
	unsigned n = set3(r);

	fill();
	wel2_canary_init(&c, r, n, 4096);
	CHECK_EQ(c.total, sizeof(A) + sizeof(B) + sizeof(C));
	for (int i = 0; i < 500; i++)
		CHECK_EQ(wel2_canary_step(&c), 0);
	CHECK_EQ(c.bad_mask, 0);
	CHECK(c.passes >= 2);
	CHECK_EQ(c.slices, 500);
}

static void t_bounded_slice_and_pass_length(void)
{
	struct wel2_canary_region r[3];
	struct wel2_canary c;
	unsigned n = set3(r), slices = 0;

	fill();
	wel2_canary_init(&c, r, n, 0);
	CHECK_EQ(c.chunk, WEL2_CANARY_CHUNK);
	while (!c.passes && slices < 100) {
		uint32_t before = c.off, cur = c.cur;

		wel2_canary_step(&c);
		slices++;
		if (c.cur == cur)                                /* the bytes taken by one slice never exceed the chunk */
			CHECK(c.off - before <= WEL2_CANARY_CHUNK);
	}
	CHECK_EQ(slices, 4);                                     /* A = 100000 -> 2 slices, B -> 1, C -> 1 */
	CHECK_EQ(c.passes, 1);
}

static void t_flip_detected_within_one_pass(void)
{
	struct wel2_canary_region r[3];
	struct wel2_canary c;
	unsigned n = set3(r), slices = 0, per_pass = 0;
	uint32_t seen = 0;

	fill();
	wel2_canary_init(&c, r, n, 1000);
	for (unsigned k = 0; k < n; k++)
		per_pass += (r[k].len + 999) / 1000;
	for (int i = 0; i < 37; i++)        /* part way into the second pass */
		wel2_canary_step(&c);
	C[12345] ^= 0x10;                   /* a stray write into the S2 region */
	/* within one full pass (plus the rest of the current region) the change must be seen */
	while (slices < 2 * per_pass && !seen) {
		seen |= wel2_canary_step(&c);
		slices++;
	}
	CHECK_EQ(seen, 1u << 2);
	CHECK_EQ(c.bad_mask, 1u << 2);
	CHECK(slices <= per_pass + (r[2].len + 999) / 1000);
	for (int i = 0; i < 300; i++)       /* sticky, and reported once: later steps do not return it again */
		CHECK_EQ(wel2_canary_step(&c), 0);
	C[12345] ^= 0x10;                   /* put it back: a bad region stays bad */
	for (int i = 0; i < 300; i++)
		wel2_canary_step(&c);
	CHECK_EQ(c.bad_mask, 1u << 2);
}

static void t_region_names(void)
{
	struct wel2_canary_region r[3];
	struct wel2_canary c;
	unsigned n = set3(r);
	char buf[64], small[16];

	fill();
	wel2_canary_init(&c, r, n, 0);
	CHECK_EQ(wel2_canary_format(buf, sizeof(buf), &c), 0);
	CHECK(!buf[0]);
	A[5] ^= 1;
	B[0] ^= 1;
	for (int i = 0; i < 20; i++)
		wel2_canary_step(&c);
	CHECK_EQ(c.bad_mask, 3);
	CHECK_EQ(wel2_canary_format(buf, sizeof(buf), &c), strlen("LAYER CRC BAD TEXT RODATA"));
	CHECK(!strcmp(buf, "LAYER CRC BAD TEXT RODATA"));
	wel2_canary_format(small, sizeof(small), &c);               /* cut, NUL terminated */
	CHECK(strlen(small) < sizeof(small));
	CHECK(!strncmp(small, "LAYER CRC BAD", 13));
	A[5] ^= 1;
	B[0] ^= 1;
}

static void t_empty_regions(void)
{
	struct wel2_canary_region r[2] = { { "TEXT", A, 0 }, { "S2", C, 100 } };
	struct wel2_canary_region none[1] = { { "X", A, 0 } };
	struct wel2_canary c;

	fill();
	wel2_canary_init(&c, r, 2, 64);
	for (int i = 0; i < 10; i++)
		CHECK_EQ(wel2_canary_step(&c), 0);
	CHECK(c.passes >= 2);
	wel2_canary_init(&c, none, 1, 64);
	CHECK_EQ(wel2_canary_step(&c), 0);
}

static void t_next_matches_step(void)
{
	struct wel2_canary_region r[3];
	struct wel2_canary c;
	const uint8_t *b;
	uint32_t l;

	fill();
	wel2_canary_init(&c, r, set3(r), 40000);
	wel2_canary_next(&c, &b, &l);
	CHECK(b == A && l == 40000);
	wel2_canary_step(&c);
	wel2_canary_next(&c, &b, &l);
	CHECK(b == A + 40000 && l == 40000);
	wel2_canary_step(&c);
	wel2_canary_step(&c);
	wel2_canary_next(&c, &b, &l);
	CHECK(b == B && l == sizeof(B));
}

static void t_parse(void)
{
	struct wel2_canary_cfg c;

	CHECK(wel2_canary_parse("", &c, false) == NULL && !c.on);
	CHECK(wel2_canary_parse(NULL, &c, false) == NULL && !c.on);
	CHECK(wel2_canary_parse("wel2.cpuif=trap wel2.canary=1 wel2.hold=1", &c, false) == NULL && c.on && !c.test_flip);
	CHECK(wel2_canary_parse("wel2.canary=0", &c, false) == NULL && !c.on);
	CHECK(wel2_canary_parse("wel2.usb=probe wel2.canary=1", &c, false) == NULL && c.on);
	CHECK(wel2_canary_parse("wel2.canary=2", &c, false) != NULL);
	CHECK(wel2_canary_parse("wel2.canary=", &c, false) != NULL);
	CHECK(wel2_canary_parse("wel2.canary=on", &c, false) != NULL);
	CHECK(wel2_canary_parse("wel2.canary", &c, false) != NULL);
	CHECK(wel2_canary_parse("wel2.canary=1 wel2.canary=0", &c, false) != NULL);
	CHECK(wel2_canary_parse("wel2.canaryx=1", &c, false) != NULL);
	/* the test token: refused in a normal build, whatever else is there */
	CHECK(wel2_canary_parse("wel2.canary=1 wel2.canary.test=flip", &c, false) != NULL);
	CHECK(wel2_canary_parse("wel2.canary.test=flip", &c, false) != NULL);
	/* accepted in the bench build, and only with the canary on */
	CHECK(wel2_canary_parse("wel2.canary=1 wel2.canary.test=flip", &c, true) == NULL && c.on && c.test_flip);
	CHECK(wel2_canary_parse("wel2.canary.test=flip wel2.canary=1", &c, true) == NULL && c.test_flip);
	CHECK(wel2_canary_parse("wel2.canary.test=flip", &c, true) != NULL);
	CHECK(wel2_canary_parse("wel2.canary=0 wel2.canary.test=flip", &c, true) != NULL);
	CHECK(wel2_canary_parse("wel2.canary=1 wel2.canary.test=bogus", &c, true) != NULL);
	CHECK(wel2_canary_parse("wel2.canary=1 wel2.canary.test=flip wel2.canary.test=flip", &c, true) != NULL);
	CHECK(wel2_canary_parse("wel2.catch=1 wel2.usb=host", &c, false) == NULL && !c.on);   /* not ours */
}

int main(void)
{
	RUN(t_crc_vector);
	RUN(t_unchanged_over_ticks);
	RUN(t_bounded_slice_and_pass_length);
	RUN(t_flip_detected_within_one_pass);
	RUN(t_region_names);
	RUN(t_empty_regions);
	RUN(t_next_matches_step);
	RUN(t_parse);
	TESTS_DONE();
}
