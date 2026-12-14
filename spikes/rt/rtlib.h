/*
 * SPIKE (M2) - throwaway; part of kern-rt (spikes/rt). Nothing in kern/ uses it.
 *
 * rtlib.h: the pure helpers of kern-rt: percentiles, CPU lists, and parsers for /proc/interrupts lines and
 * /proc/<pid>/stat. No I/O and no device state, so selftest.c checks them natively on the host.
 */
#ifndef KERN_RT_LIB_H
#define KERN_RT_LIB_H

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- statistics over uint32 samples (nanoseconds in kern-rt) ---- */

struct rt_stats {
	uint32_t n;
	uint32_t min, p50, p90, p99, p999, p9999, max;
	double mean;
	uint32_t over; /* samples strictly above the threshold given to rt_stats_compute */
};

static int rt_cmp_u32(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return (x > y) - (x < y);
}

/* Nearest-rank percentile on sorted data; p in hundredths of a percent (9990 = p99.9). The smallest sample with
 * at least p of all samples at or below it. Integer arithmetic, so p99.9 of 1000 samples is the 999th. */
static uint32_t rt_rank(const uint32_t *sorted, uint32_t n, uint32_t p_x100)
{
	if (n == 0)
		return 0;
	uint64_t k = ((uint64_t)p_x100 * n + 9999) / 10000; /* ceil(p * n) */
	if (k < 1)
		k = 1;
	if (k > n)
		k = n;
	return sorted[k - 1];
}

/* Statistics of n samples taken from src[offset], src[offset + stride], ...; scratch holds at least n values.
 * src is not modified. */
static void rt_stats_strided(const uint32_t *src, uint32_t n, uint32_t stride, uint32_t offset, uint32_t *scratch,
			     uint32_t threshold, struct rt_stats *s)
{
	memset(s, 0, sizeof *s);
	s->n = n;
	if (n == 0)
		return;
	double sum = 0;
	for (uint32_t i = 0; i < n; i++) {
		uint32_t v = src[(size_t)offset + (size_t)i * stride];
		scratch[i] = v;
		sum += v;
		if (v > threshold)
			s->over++;
	}
	qsort(scratch, n, sizeof *scratch, rt_cmp_u32);
	s->mean = sum / n;
	s->min = scratch[0];
	s->max = scratch[n - 1];
	s->p50 = rt_rank(scratch, n, 5000);
	s->p90 = rt_rank(scratch, n, 9000);
	s->p99 = rt_rank(scratch, n, 9900);
	s->p999 = rt_rank(scratch, n, 9990);
	s->p9999 = rt_rank(scratch, n, 9999);
}

static void rt_stats_compute(const uint32_t *src, uint32_t n, uint32_t *scratch, uint32_t threshold,
			     struct rt_stats *s)
{
	rt_stats_strided(src, n, 1, 0, scratch, threshold, s);
}

static uint32_t rt_clamp_u32(uint64_t v)
{
	return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v;
}

/* ---- CPU lists ("0-1,3") <-> bit masks, up to 32 CPUs ---- */

/* Returns 0 and the mask, or -1 on a malformed list. An empty list (or only whitespace) is mask 0. */
static int rt_cpulist_parse(const char *s, uint32_t *mask)
{
	uint32_t m = 0;
	const char *p = s;
	while (*p && isspace((unsigned char)*p))
		p++;
	while (*p && !isspace((unsigned char)*p)) {
		if (!isdigit((unsigned char)*p))
			return -1;
		char *e;
		unsigned long a = strtoul(p, &e, 10), b = a;
		p = e;
		if (*p == '-') {
			p++;
			if (!isdigit((unsigned char)*p))
				return -1;
			b = strtoul(p, &e, 10);
			p = e;
		}
		if (a > b || b > 31)
			return -1;
		for (unsigned long c = a; c <= b; c++)
			m |= 1u << c;
		if (*p == ',')
			p++;
		else if (*p && !isspace((unsigned char)*p))
			return -1;
	}
	*mask = m;
	return 0;
}

static void rt_cpulist_format(uint32_t mask, char *buf, size_t size)
{
	size_t len = 0;
	buf[0] = '\0';
	for (int c = 0; c < 32; c++) {
		if (!(mask & (1u << c)))
			continue;
		int e = c;
		while (e + 1 < 32 && (mask & (1u << (e + 1))))
			e++;
		int n = e == c ? snprintf(buf + len, size - len, "%s%d", len ? "," : "", c)
			       : snprintf(buf + len, size - len, "%s%d-%d", len ? "," : "", c, e);
		if (n < 0 || (size_t)n >= size - len)
			return;
		len += (size_t)n;
		c = e;
	}
	if (len == 0)
		snprintf(buf, size, "-");
}

/* ---- /proc/interrupts ---- */

#define RT_MAXCPU 8

struct rt_irq {
	char label[16]; /* "41", "IPI2", "Err" */
	int irq;	/* the number, or -1 for IPIs and totals */
	int ncnt;	/* how many per-CPU counts the line had (all of them, also past RT_MAXCPU) */
	uint64_t cnt[RT_MAXCPU]; /* the first RT_MAXCPU of them */
	char desc[128]; /* the rest, runs of blanks collapsed: "GIC-0 32 Level ffb20000.dma-controller" */
};

/* The header line ("           CPU0       CPU1 ..."): the number of CPU columns. */
static int rt_irq_header_cpus(const char *line)
{
	int n = 0;
	for (const char *p = line; (p = strstr(p, "CPU")) != NULL; p += 3)
		n++;
	return n;
}

/* One line after the header, which has ncpu columns. Returns 0, or -1 if it has no "label:". */
static int rt_irq_parse_line(const char *line, int ncpu, struct rt_irq *q)
{
	memset(q, 0, sizeof *q);
	q->irq = -1;
	const char *p = line;
	while (*p == ' ' || *p == '\t')
		p++;
	const char *colon = strchr(p, ':');
	if (!colon || colon == p || (size_t)(colon - p) >= sizeof q->label)
		return -1;
	memcpy(q->label, p, (size_t)(colon - p));
	int numeric = 1;
	for (const char *c = q->label; *c; c++)
		if (!isdigit((unsigned char)*c))
			numeric = 0;
	if (numeric)
		q->irq = atoi(q->label);
	p = colon + 1;
	for (int i = 0; i < ncpu; i++) {
		while (*p == ' ' || *p == '\t')
			p++;
		if (!isdigit((unsigned char)*p))
			break;
		char *e;
		unsigned long long v = strtoull(p, &e, 10);
		if (i < RT_MAXCPU)
			q->cnt[i] = v;
		p = e;
		q->ncnt++;
	}
	size_t o = 0;
	int blank = 1;
	for (; *p && *p != '\n' && o + 1 < sizeof q->desc; p++) {
		if (*p == ' ' || *p == '\t') {
			blank = 1;
			continue;
		}
		if (blank && o)
			q->desc[o++] = ' ';
		if (o + 1 < sizeof q->desc)
			q->desc[o++] = *p;
		blank = 0;
	}
	q->desc[o] = '\0';
	return 0;
}

/* ---- /proc/<pid>/task/<tid>/stat ---- */

struct rt_task_stat {
	char comm[64];
	char state;
	int ppid;
	unsigned long flags; /* PF_KTHREAD = 0x00200000 */
	int processor;	     /* field 39: CPU it last ran on */
	unsigned rt_priority; /* field 40 */
	unsigned policy;      /* field 41: 0 OTHER, 1 FIFO, 2 RR, 3 BATCH, 5 IDLE, 6 DEADLINE */
};

#define RT_PF_KTHREAD 0x00200000UL

/* Returns 0, or -1 if the line is malformed or too short. comm may contain blanks and parentheses: it runs
 * from the first '(' to the last ')'. */
static int rt_parse_stat(const char *buf, struct rt_task_stat *t)
{
	memset(t, 0, sizeof *t);
	const char *l = strchr(buf, '('), *r = strrchr(buf, ')');
	if (!l || !r || r < l)
		return -1;
	size_t n = (size_t)(r - l - 1);
	if (n >= sizeof t->comm)
		n = sizeof t->comm - 1;
	memcpy(t->comm, l + 1, n);
	t->comm[n] = '\0';
	const char *p = r + 1;
	int field = 2; /* the ')' closes field 2 */
	int got = 0;
	while (*p) {
		while (*p == ' ')
			p++;
		if (!*p || *p == '\n')
			break;
		field++;
		char *e;
		switch (field) {
		case 3: t->state = *p; got++; break;
		case 4: t->ppid = (int)strtol(p, &e, 10); got++; break;
		case 9: t->flags = strtoul(p, &e, 10); got++; break;
		case 39: t->processor = (int)strtol(p, &e, 10); got++; break;
		case 40: t->rt_priority = (unsigned)strtoul(p, &e, 10); got++; break;
		case 41: t->policy = (unsigned)strtoul(p, &e, 10); got++; break;
		default: break;
		}
		while (*p && *p != ' ' && *p != '\n')
			p++;
	}
	return got == 6 ? 0 : -1;
}

/* "irq/41-ffb20000.dma-controller" -> 41; "irq/52-s-panfrost-mmu" -> 52; anything else -> -1. */
static int rt_irq_of_thread(const char *comm)
{
	if (strncmp(comm, "irq/", 4) != 0 || !isdigit((unsigned char)comm[4]))
		return -1;
	char *e;
	long n = strtol(comm + 4, &e, 10);
	return *e == '-' ? (int)n : -1;
}

static const char *rt_policy_name(unsigned policy)
{
	switch (policy) {
	case 0: return "OTHER";
	case 1: return "FIFO";
	case 2: return "RR";
	case 3: return "BATCH";
	case 5: return "IDLE";
	case 6: return "DEADLINE";
	default: return "?";
	}
}

#endif
