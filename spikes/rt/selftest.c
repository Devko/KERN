/*
 * SPIKE (M2) - throwaway; host self-test of rtlib.h (spikes/rt). Built and run natively by build.sh:
 *   gcc -std=c11 -O2 -Wall -Wextra -o build/rt-selftest selftest.c && build/rt-selftest
 * Exit 0 and "selftest: N checks, 0 failed" when every check passes.
 */
#define _GNU_SOURCE
#include "rtlib.h"

static int checks, failed;

#define CHECK(cond)                                                                                  \
	do {                                                                                         \
		checks++;                                                                            \
		if (!(cond)) {                                                                       \
			failed++;                                                                    \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                       \
		}                                                                                    \
	} while (0)

#define CHECK_EQ(a, b)                                                                               \
	do {                                                                                         \
		checks++;                                                                            \
		unsigned long long a_ = (unsigned long long)(a), b_ = (unsigned long long)(b);       \
		if (a_ != b_) {                                                                      \
			failed++;                                                                    \
			printf("FAIL %s:%d: %s = %llu, expected %llu\n", __FILE__, __LINE__, #a, a_, b_); \
		}                                                                                    \
	} while (0)

static void test_stats(void)
{
	static uint32_t v[10000], scratch[10000];
	struct rt_stats s;

	/* 1..1000 shuffled: nearest rank gives the value equal to the rank */
	for (uint32_t i = 0; i < 1000; i++)
		v[i] = i + 1;
	srand(7);
	for (uint32_t i = 999; i > 0; i--) {
		uint32_t j = (uint32_t)rand() % (i + 1), t = v[i];
		v[i] = v[j];
		v[j] = t;
	}
	uint32_t copy[1000];
	memcpy(copy, v, sizeof copy);
	rt_stats_compute(v, 1000, scratch, 990, &s);
	CHECK_EQ(s.n, 1000);
	CHECK_EQ(s.min, 1);
	CHECK_EQ(s.p50, 500);
	CHECK_EQ(s.p90, 900);
	CHECK_EQ(s.p99, 990);
	CHECK_EQ(s.p999, 999);
	CHECK_EQ(s.p9999, 1000);
	CHECK_EQ(s.max, 1000);
	CHECK_EQ(s.over, 10);
	CHECK(s.mean > 500.49 && s.mean < 500.51);
	CHECK(memcmp(copy, v, sizeof copy) == 0); /* source untouched */

	/* 10000 samples: p99.99 is the 9999th, not the max */
	for (uint32_t i = 0; i < 10000; i++)
		v[i] = 10000 - i;
	rt_stats_compute(v, 10000, scratch, UINT32_MAX, &s);
	CHECK_EQ(s.p9999, 9999);
	CHECK_EQ(s.p999, 9990);
	CHECK_EQ(s.max, 10000);
	CHECK_EQ(s.over, 0);

	/* one sample: every percentile is that sample */
	v[0] = 42;
	rt_stats_compute(v, 1, scratch, 0, &s);
	CHECK_EQ(s.p50, 42);
	CHECK_EQ(s.p9999, 42);
	CHECK_EQ(s.max, 42);
	CHECK_EQ(s.over, 1);

	/* empty: zeros, no crash */
	rt_stats_compute(v, 0, scratch, 0, &s);
	CHECK_EQ(s.n, 0);
	CHECK_EQ(s.max, 0);
	CHECK_EQ(s.p50, 0);

	/* duplicates and one outlier: p99 of 100 samples is the 99th, max the outlier */
	for (uint32_t i = 0; i < 100; i++)
		v[i] = 5;
	v[37] = 900;
	rt_stats_compute(v, 100, scratch, 10, &s);
	CHECK_EQ(s.p50, 5);
	CHECK_EQ(s.p99, 5);
	CHECK_EQ(s.max, 900);
	CHECK_EQ(s.over, 1);

	/* strided: phase 1 of interleaved joins (even = 1..50, odd = 1000+) */
	for (uint32_t i = 0; i < 100; i++)
		v[i] = (i % 2) ? 1000 + i : i / 2 + 1;
	rt_stats_strided(v, 50, 2, 0, scratch, UINT32_MAX, &s);
	CHECK_EQ(s.min, 1);
	CHECK_EQ(s.max, 50);
	CHECK_EQ(s.p50, 25);
	rt_stats_strided(v, 50, 2, 1, scratch, UINT32_MAX, &s);
	CHECK_EQ(s.min, 1001);
	CHECK_EQ(s.max, 1099);

	/* rank edges */
	uint32_t sorted[3] = {10, 20, 30};
	CHECK_EQ(rt_rank(sorted, 3, 0), 10);
	CHECK_EQ(rt_rank(sorted, 3, 3333), 10);
	CHECK_EQ(rt_rank(sorted, 3, 3334), 20);
	CHECK_EQ(rt_rank(sorted, 3, 10000), 30);
	CHECK_EQ(rt_clamp_u32(5000000000ULL), UINT32_MAX);
	CHECK_EQ(rt_clamp_u32(7), 7);
}

static void test_cpulist(void)
{
	uint32_t m;
	char buf[64];
	CHECK(rt_cpulist_parse("0-3\n", &m) == 0 && m == 0xf);
	CHECK(rt_cpulist_parse("3", &m) == 0 && m == 0x8);
	CHECK(rt_cpulist_parse("0-1,3", &m) == 0 && m == 0xb);
	CHECK(rt_cpulist_parse(" 2 ", &m) == 0 && m == 0x4);
	CHECK(rt_cpulist_parse("", &m) == 0 && m == 0);
	CHECK(rt_cpulist_parse("\n", &m) == 0 && m == 0);
	CHECK(rt_cpulist_parse("3-1", &m) == -1);
	CHECK(rt_cpulist_parse("a", &m) == -1);
	CHECK(rt_cpulist_parse("1-", &m) == -1);
	CHECK(rt_cpulist_parse("40", &m) == -1);
	rt_cpulist_format(0xf, buf, sizeof buf);
	CHECK(strcmp(buf, "0-3") == 0);
	rt_cpulist_format(0xb, buf, sizeof buf);
	CHECK(strcmp(buf, "0-1,3") == 0);
	rt_cpulist_format(0x5, buf, sizeof buf);
	CHECK(strcmp(buf, "0,2") == 0);
	rt_cpulist_format(0x8, buf, sizeof buf);
	CHECK(strcmp(buf, "3") == 0);
	rt_cpulist_format(0, buf, sizeof buf);
	CHECK(strcmp(buf, "-") == 0);
	rt_cpulist_format(0x80000001u, buf, sizeof buf);
	CHECK(strcmp(buf, "0,31") == 0);
	/* round trip */
	for (uint32_t mm = 0; mm < 256; mm++) {
		rt_cpulist_format(mm, buf, sizeof buf);
		uint32_t back = 0xdead;
		int r = rt_cpulist_parse(mm ? buf : "", &back);
		CHECK(r == 0 && back == mm);
	}
}

static void test_interrupts(void)
{
	/* lines in the shape of the probe's /proc/interrupts [V:S12 "Threads and IRQs"] */
	const char *hdr = "           CPU0       CPU1       CPU2       CPU3       \n";
	CHECK_EQ(rt_irq_header_cpus(hdr), 4);
	struct rt_irq q;
	CHECK(rt_irq_parse_line(" 41:          0          0          0     471654 GIC-0  32 Level     ffb20000.dma-controller\n", 4, &q) == 0);
	CHECK_EQ(q.irq, 41);
	CHECK_EQ(q.ncnt, 4);
	CHECK_EQ(q.cnt[3], 471654);
	CHECK(strcmp(q.desc, "GIC-0 32 Level ffb20000.dma-controller") == 0);
	CHECK(rt_irq_parse_line(" 46:      35959          0          0          0 GIC-0  48 Level     ff940300.iommu, ff940000.vop\n", 4, &q) == 0);
	CHECK_EQ(q.cnt[0], 35959);
	CHECK(strstr(q.desc, "ff940300.iommu, ff940000.vop") != NULL);
	CHECK(rt_irq_parse_line("IPI2:    268812     531329     497977     493980  Rescheduling interrupts\n", 4, &q) == 0);
	CHECK_EQ(q.irq, -1);
	CHECK(strcmp(q.label, "IPI2") == 0);
	CHECK_EQ(q.cnt[1], 531329);
	CHECK(strcmp(q.desc, "Rescheduling interrupts") == 0);
	CHECK(rt_irq_parse_line("Err:          0\n", 4, &q) == 0);
	CHECK_EQ(q.ncnt, 1);
	CHECK(strcmp(q.desc, "") == 0);
	CHECK(rt_irq_parse_line("no colon here\n", 4, &q) == -1);
	/* more CPU columns than RT_MAXCPU: the extra counts are consumed, not taken into the description */
	CHECK_EQ(rt_irq_header_cpus("  CPU0 CPU1 CPU2 CPU3 CPU4 CPU5 CPU6 CPU7 CPU8 CPU9\n"), 10);
	CHECK(rt_irq_parse_line("CAL: 1 2 3 4 5 6 7 8 9 10 Function call interrupts\n", 10, &q) == 0);
	CHECK_EQ(q.ncnt, 10);
	CHECK_EQ(q.cnt[7], 8);
	CHECK(strcmp(q.desc, "Function call interrupts") == 0);
}

static void test_stat(void)
{
	/* a kernel IRQ thread on CPU 3, FIFO 50 (fields 39-41: processor, rt_priority, policy) */
	const char *irq =
		"73 (irq/41-ffb20000.dma-controller) S 2 0 0 0 -1 2129984 0 0 0 0 0 1234 0 0 -51 0 1 0 120 0 0 "
		"4294967295 0 0 0 0 0 0 0 2147483647 0 0 0 0 0 3 50 1 0 0 0 0 0 0 0 0 0 0 0\n";
	struct rt_task_stat t;
	CHECK(rt_parse_stat(irq, &t) == 0);
	CHECK(strcmp(t.comm, "irq/41-ffb20000.dma-controller") == 0);
	CHECK_EQ(t.state, 'S');
	CHECK_EQ(t.ppid, 2);
	CHECK(t.flags & RT_PF_KTHREAD);
	CHECK_EQ(t.processor, 3);
	CHECK_EQ(t.rt_priority, 50);
	CHECK_EQ(t.policy, 1);
	/* a user thread whose comm has blanks and a parenthesis */
	const char *usr =
		"419 (Audio (Proc) x) R 1 335 335 0 -1 4194624 9 0 0 0 5 6 0 0 -21 0 46 0 900 1 2 "
		"4294967295 1 1 0 0 0 0 0 0 0 0 0 0 -1 3 20 2 0 0 0 0 0 0 0 0 0 0 0\n";
	CHECK(rt_parse_stat(usr, &t) == 0);
	CHECK(strcmp(t.comm, "Audio (Proc) x") == 0);
	CHECK_EQ(t.state, 'R');
	CHECK(!(t.flags & RT_PF_KTHREAD));
	CHECK_EQ(t.processor, 3);
	CHECK_EQ(t.rt_priority, 20);
	CHECK_EQ(t.policy, 2);
	CHECK(rt_parse_stat("12 (short) S 1 2 3\n", &t) == -1);
	CHECK(rt_parse_stat("garbage", &t) == -1);

	CHECK_EQ(rt_irq_of_thread("irq/41-ffb20000.dma-controller"), 41);
	CHECK_EQ(rt_irq_of_thread("irq/52-s-panfrost-mmu"), 52);
	CHECK_EQ((unsigned)rt_irq_of_thread("irq_work/3"), (unsigned)-1);
	CHECK_EQ((unsigned)rt_irq_of_thread("irq/x"), (unsigned)-1);
	CHECK_EQ((unsigned)rt_irq_of_thread("ksoftirqd/3"), (unsigned)-1);
	CHECK(strcmp(rt_policy_name(1), "FIFO") == 0);
	CHECK(strcmp(rt_policy_name(2), "RR") == 0);
	CHECK(strcmp(rt_policy_name(9), "?") == 0);
}

int main(void)
{
	test_stats();
	test_cpulist();
	test_interrupts();
	test_stat();
	printf("selftest: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
