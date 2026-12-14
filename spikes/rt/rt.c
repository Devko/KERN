/*
 * SPIKE (M2) - throwaway; answers A46 and prepares A30 in docs/concept/ASSUMPTIONS.md. Nothing in kern/ uses it.
 *
 * kern-rt: real-time measurements for the Force (RK3288, 4x Cortex-A17, PREEMPT_RT).
 *
 *   kern-rt join [SECS] [MODES] [WORK_US] [SPIN_US]
 *        The fork-join micro-benchmark of A46. A leader (SCHED_FIFO 80, core 3) and two workers (FIFO 79, cores 1
 *        and 2), as 02 §3 places the audio thread and the render workers. Every 1.45 ms (64 frames at 44.1 kHz,
 *        ADR-0005; clock_nanosleep TIMER_ABSTIME on CLOCK_MONOTONIC) the leader runs two joins, as 02 §4 plans
 *        (tracks, then buses): it releases the workers, all three burn WORK_US of calibrated dummy work, the
 *        leader waits for both. MODES: spin, spinfutex, futex, a comma list, or all (default). spinfutex spins
 *        SPIN_US (default 20) on a cache-line word, then sleeps on a futex; futex sleeps at once; spin never
 *        sleeps. Defaults: 30 s per mode, 100 us of work per thread per join. Prints percentiles of release-to-
 *        start latency per worker, last-finish-to-leader-wake latency, the join overhead (elapsed minus the
 *        longest work), the leader's wake-up jitter, and a RESULT line against A46 (under 10 us per join).
 *   kern-rt irqs [SECS]
 *        Read-only. Every IRQ thread with policy, priority, allowed CPUs and last CPU; other kernel and user
 *        threads with a real-time policy; /proc/interrupts twice SECS (default 5) apart as rates per CPU, with
 *        smp_affinity_list and effective_affinity_list; the running ALSA substreams and the period interrupts
 *        they imply. Marks the DMA controller at ffb20000 (presumed I2S DMA) and the EHCI controller (A30).
 *   kern-rt irqtest [--apply] [--ehci] [--irq N]... [--prio P] [--cpu C] [--secs S]
 *        A30's change test. Without --apply (default) it prints the plan and changes nothing. With --apply (root,
 *        MPC not running): records the old policy, priority and affinity in /tmp/kern-rt-irq.state, sets the
 *        audio DMA IRQ threads to FIFO P (default 85) and their IRQs' affinity to core C (default 3), reads both
 *        back, runs `join` in spinfutex mode for S seconds (default 10), restores the old values and reads them
 *        back. --ehci also raises the EHCI IRQ thread's priority (affinity unchanged). --irq N replaces the
 *        automatic choice of IRQs. A signal (INT, TERM, HUP, ALRM) ends the join early; the restore still runs.
 *   kern-rt irqrestore
 *        Restores from /tmp/kern-rt-irq.state if it exists (after a kill -9), reads back, removes the file.
 *        rt.sh calls it from its EXIT trap. A reboot also resets every value irqtest changes.
 *
 * Writes nothing but /tmp/kern-rt-irq.state and, in irqtest --apply and irqrestore only, /proc/irq/<n>/
 * smp_affinity_list and IRQ thread priorities. KERN_RT_NOPRIO=1 lets `join` run without real-time priority
 * (host smoke test only; its numbers mean nothing).
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "rtlib.h"

#define VERSION "kern-rt spike 1"

#define PERIOD_NS 1451247ULL /* 64 / 44100 s (ADR-0005) */
#define NW 2
#define LEADER_CPU 3
#define LEADER_PRIO 80
#define WORKER_PRIO 79
static const int worker_cpu[NW] = {1, 2};

#define SPIN_FOREVER UINT64_MAX
#define STALL_NS 20000ULL	   /* a gap above 20 us between two clock reads in a spin loop: the thread lost its core */
#define STUCK_NS 1000000000ULL /* the leader gives up on a join after 1 s */
#define A46_NS 10000U		   /* A46: under 10 us per join */
#define STATE_FILE "/tmp/kern-rt-irq.state"
#define AUDIO_DMA_NAME "ffb20000.dma-controller" /* A30 */

enum { M_SPIN, M_SPINFUTEX, M_FUTEX, M_COUNT };
static const char *const mode_name[M_COUNT] = {"spin", "spinfutex", "futex"};

static volatile sig_atomic_t g_stop;
static int g_noprio;

static void on_signal(int sig)
{
	(void)sig;
	g_stop = 1;
}

static void install_signals(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_signal; /* no SA_RESTART: a futex wait or sleep returns EINTR */
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGALRM, &sa, NULL);
}

static uint64_t now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static double us(uint64_t ns)
{
	return (double)ns / 1000.0;
}

/* ---- small file helpers ---- */

static int read_file(const char *path, char *buf, size_t size)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		buf[0] = '\0';
		return -1;
	}
	ssize_t n = read(fd, buf, size - 1);
	close(fd);
	if (n < 0) {
		buf[0] = '\0';
		return -1;
	}
	buf[n] = '\0';
	return (int)n;
}

static void chomp(char *s)
{
	size_t n = strlen(s);
	while (n && (s[n - 1] == '\n' || s[n - 1] == ' '))
		s[--n] = '\0';
}

static int write_file(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	ssize_t n = write(fd, s, strlen(s));
	int e = n < 0 ? -errno : 0;
	close(fd);
	return e;
}

static int is_digits(const char *s)
{
	if (!*s)
		return 0;
	for (; *s; s++)
		if (*s < '0' || *s > '9')
			return 0;
	return 1;
}

/* The pid of a process whose argv[0] ends in "/MPC" or is "MPC", or 0. */
static int mpc_pid(void)
{
	DIR *d = opendir("/proc");
	if (!d)
		return 0;
	struct dirent *e;
	int found = 0;
	while (!found && (e = readdir(d)) != NULL) {
		if (!is_digits(e->d_name))
			continue;
		char path[64], buf[256];
		snprintf(path, sizeof path, "/proc/%.16s/cmdline", e->d_name);
		if (read_file(path, buf, sizeof buf) <= 0)
			continue;
		const char *b = strrchr(buf, '/');
		b = b ? b + 1 : buf;
		if (strcmp(b, "MPC") == 0)
			found = atoi(e->d_name);
	}
	closedir(d);
	return found;
}

static void print_system(void)
{
	struct utsname u;
	char buf[256];
	if (uname(&u) == 0)
		printf("kernel: %s %s\n", u.release, u.machine);
	int mpc = mpc_pid();
	if (mpc)
		printf("MPC: running (pid %d). Its RR 20 audio threads on cores 0-3 [V:S12 \"Threads and IRQs\"] compete "
		       "with these threads: results with MPC running are biased\n",
		       mpc);
	else
		printf("MPC: not running\n");
	long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
	read_file("/sys/devices/system/cpu/isolated", buf, sizeof buf);
	chomp(buf);
	printf("cpus online: %ld; isolated: %s\n", ncpu, buf[0] ? buf : "(none)");
	for (int c = 0; c < ncpu && c < RT_MAXCPU; c++) {
		char p[96], gov[64], cur[64];
		snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", c);
		read_file(p, gov, sizeof gov);
		chomp(gov);
		snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", c);
		read_file(p, cur, sizeof cur);
		chomp(cur);
		printf("  cpu%d: governor %s, cur %s kHz\n", c, gov[0] ? gov : "?", cur[0] ? cur : "?");
	}
	char rt[64], per[64];
	read_file("/proc/sys/kernel/sched_rt_runtime_us", rt, sizeof rt);
	read_file("/proc/sys/kernel/sched_rt_period_us", per, sizeof per);
	chomp(rt);
	chomp(per);
	printf("sched_rt_runtime_us %s / sched_rt_period_us %s\n", rt, per);
	struct timespec res;
	clock_getres(CLOCK_MONOTONIC, &res);
	uint32_t d[1001], scratch[1001];
	uint64_t prev = now_ns();
	for (int i = 0; i < 1001; i++) {
		uint64_t t = now_ns();
		d[i] = rt_clamp_u32(t - prev);
		prev = t;
	}
	struct rt_stats s;
	rt_stats_compute(d + 1, 1000, scratch, UINT32_MAX, &s);
	printf("CLOCK_MONOTONIC: resolution %ld ns; back-to-back reads p50 %u ns, max %u ns\n", res.tv_nsec, s.p50,
	       s.max);
}

/* =========================================================================================================
 * join: the fork-join micro-benchmark (A46)
 * ========================================================================================================= */

static long futex_wait(atomic_uint *a, unsigned val, const struct timespec *rel)
{
	return syscall(SYS_futex, (void *)a, FUTEX_WAIT_PRIVATE, val, rel, NULL, 0);
}

static long futex_wake(atomic_uint *a, int n)
{
	return syscall(SYS_futex, (void *)a, FUTEX_WAKE_PRIVATE, n, NULL, NULL, 0);
}

static void burn(uint32_t iters)
{
	uint32_t a = 12345;
	for (uint32_t i = 0; i < iters; i++) {
		a = a * 1664525u + 1013904223u;
		__asm__ volatile("" : "+r"(a));
	}
	volatile uint32_t sink = a;
	(void)sink;
}

struct spinrec {
	uint64_t hits;	  /* the wait ended while spinning (or found the word already changed) */
	uint64_t sleeps;  /* the wait went to the futex */
	uint64_t stalls;  /* gaps above STALL_NS between two clock reads while spinning */
	uint64_t max_gap; /* the largest such gap */
};

struct worker {
	_Alignas(64) atomic_uint sleeping;
	uint64_t t_start, t_fin; /* this join's; written before the done increment */
	struct spinrec rec;
	uint64_t work_max, interrupted;
	int cpu;
	pthread_t th;
};

static struct {
	_Alignas(64) atomic_uint release; /* join sequence; futex word for the workers */
	_Alignas(64) atomic_uint done;	  /* workers finished in this join; futex word for the leader */
	_Alignas(64) atomic_uint leader_sleeping;
	atomic_uint quit;
	atomic_uint ready;
	uint64_t spin_ns;
	uint32_t work_iters;
	uint64_t work_ns;
} S;

static struct worker W[NW];

static void spin_gap(struct spinrec *r, uint64_t *prev, uint64_t t)
{
	uint64_t gap = t - *prev;
	*prev = t;
	if (gap > r->max_gap)
		r->max_gap = gap;
	if (gap > STALL_NS)
		r->stalls++;
}

/* Waits until *w != old: spins up to spin_ns, then sleeps on the futex. Returns the new value. */
static unsigned wait_change(atomic_uint *w, unsigned old, uint64_t spin_ns, atomic_uint *sleeping,
			    struct spinrec *r)
{
	uint64_t t0 = now_ns(), prev = t0;
	for (;;) {
		unsigned v = atomic_load_explicit(w, memory_order_acquire);
		if (v != old) {
			r->hits++;
			return v;
		}
		uint64_t t = now_ns();
		spin_gap(r, &prev, t);
		if (spin_ns != SPIN_FOREVER && t - t0 >= spin_ns)
			break;
	}
	/* Dekker with the leader: it stores the sequence, then loads `sleeping`; all seq_cst. */
	atomic_store(sleeping, 1);
	for (;;) {
		unsigned v = atomic_load(w);
		if (v != old)
			break;
		futex_wait(w, old, NULL);
	}
	atomic_store(sleeping, 0);
	r->sleeps++;
	return atomic_load_explicit(w, memory_order_acquire);
}

static void *worker_main(void *arg)
{
	struct worker *w = arg;
	unsigned seen = atomic_load(&S.release);
	atomic_fetch_add(&S.ready, 1);
	for (;;) {
		seen = wait_change(&S.release, seen, S.spin_ns, &w->sleeping, &w->rec);
		uint64_t ts = now_ns();
		if (atomic_load_explicit(&S.quit, memory_order_acquire))
			break;
		burn(S.work_iters);
		uint64_t tf = now_ns();
		w->t_start = ts;
		w->t_fin = tf;
		if (tf - ts > w->work_max)
			w->work_max = tf - ts;
		if (tf - ts > S.work_ns + STALL_NS)
			w->interrupted++;
		unsigned n = atomic_fetch_add(&S.done, 1) + 1;
		if (n == NW && atomic_load(&S.leader_sleeping))
			futex_wake(&S.done, 1);
	}
	return NULL;
}

/* The leader's wait for both workers. 0, or -1 if they did not finish within STUCK_NS. */
static int wait_done(struct spinrec *r)
{
	uint64_t t0 = now_ns(), prev = t0;
	for (;;) {
		if (atomic_load_explicit(&S.done, memory_order_acquire) >= NW) {
			r->hits++;
			return 0;
		}
		uint64_t t = now_ns();
		spin_gap(r, &prev, t);
		if (S.spin_ns != SPIN_FOREVER && t - t0 >= S.spin_ns)
			break;
		if (t - t0 > STUCK_NS)
			return -1;
	}
	atomic_store(&S.leader_sleeping, 1);
	int rc = 0;
	for (;;) {
		unsigned v = atomic_load(&S.done);
		if (v >= NW)
			break;
		struct timespec to = {0, 100 * 1000 * 1000};
		futex_wait(&S.done, v, &to);
		if (now_ns() - t0 > STUCK_NS) {
			rc = -1;
			break;
		}
	}
	atomic_store(&S.leader_sleeping, 0);
	r->sleeps++;
	return rc;
}

static double g_iters_per_us;

static double calibrate(void)
{
	const uint32_t n = 2000000;
	uint64_t best = UINT64_MAX;
	for (int i = 0; i < 7; i++) {
		uint64_t t0 = now_ns();
		burn(n);
		uint64_t d = now_ns() - t0;
		if (d < best)
			best = d;
	}
	return (double)n * 1000.0 / (double)(best ? best : 1);
}

static int pin_self(int cpu, int policy, int prio)
{
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	int e = pthread_setaffinity_np(pthread_self(), sizeof set, &set);
	if (e)
		return e;
	struct sched_param sp = {.sched_priority = prio};
	return pthread_setschedparam(pthread_self(), policy, &sp);
}

static void row(const char *name, const struct rt_stats *s, uint32_t thr_ns)
{
	printf("  %-36s %7u %8.2f %8.2f %8.2f %8.2f %8.2f %8.2f  >%uus: %u\n", name, s->n, us(s->p50), us(s->p90),
	       us(s->p99), us(s->p999), us(s->p9999), us(s->max), thr_ns / 1000, s->over);
}

struct joinsum {
	int ok;
	uint32_t joins;
	struct rt_stats ov, blk;
};

static int run_join(int mode, unsigned secs, unsigned work_us, unsigned spin_us, struct joinsum *sum)
{
	memset(sum, 0, sizeof *sum);
	memset(W, 0, sizeof W);
	atomic_store(&S.release, 0);
	atomic_store(&S.done, 0);
	atomic_store(&S.leader_sleeping, 0);
	atomic_store(&S.quit, 0);
	atomic_store(&S.ready, 0);
	S.spin_ns = mode == M_SPIN ? SPIN_FOREVER : mode == M_FUTEX ? 0 : (uint64_t)spin_us * 1000;

	uint32_t nblk = (uint32_t)((uint64_t)secs * 1000000000ULL / PERIOD_NS) + 1;
	uint32_t njoin = 2 * nblk;
	uint32_t *st[NW], *fw, *ov, *jit, *blk, *scratch;
	size_t bytes = (size_t)njoin * 4 * (NW + 3) + (size_t)nblk * 4 * 2;
	uint32_t *mem = malloc(bytes);
	if (!mem) {
		printf("join: out of memory (%zu bytes)\n", bytes);
		return -1;
	}
	memset(mem, 0, bytes); /* touch every page now; mlockall keeps them */
	uint32_t *p = mem;
	for (int i = 0; i < NW; i++, p += njoin)
		st[i] = p;
	fw = p;
	p += njoin;
	ov = p;
	p += njoin;
	scratch = p;
	p += njoin;
	jit = p;
	p += nblk;
	blk = p;

	cpu_set_t old_aff;
	int old_pol;
	struct sched_param old_sp;
	pthread_getaffinity_np(pthread_self(), sizeof old_aff, &old_aff);
	pthread_getschedparam(pthread_self(), &old_pol, &old_sp);

	int e = pin_self(LEADER_CPU, g_noprio ? SCHED_OTHER : SCHED_FIFO, g_noprio ? 0 : LEADER_PRIO);
	if (e) {
		printf("join: leader on core %d at FIFO %d failed: %s (needs root and 4 cores)\n", LEADER_CPU, LEADER_PRIO,
		       strerror(e));
		free(mem);
		return -1;
	}
	if (g_iters_per_us == 0) {
		g_iters_per_us = calibrate();
		printf("calibration on core %d: %.1f dummy iterations per us\n", LEADER_CPU, g_iters_per_us);
	}
	S.work_iters = (uint32_t)(g_iters_per_us * work_us);
	S.work_ns = (uint64_t)work_us * 1000;

	/* Workers: explicit FIFO 79, own core, signals blocked (they go to the leader, the main thread). */
	sigset_t all, oldmask;
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &oldmask);
	int created = 0;
	for (int i = 0; i < NW; i++) {
		pthread_attr_t a;
		pthread_attr_init(&a);
		pthread_attr_setstacksize(&a, 256 * 1024);
		cpu_set_t set;
		CPU_ZERO(&set);
		CPU_SET(worker_cpu[i], &set);
		pthread_attr_setaffinity_np(&a, sizeof set, &set);
		if (!g_noprio) {
			struct sched_param sp = {.sched_priority = WORKER_PRIO};
			pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
			pthread_attr_setschedpolicy(&a, SCHED_FIFO);
			pthread_attr_setschedparam(&a, &sp);
		} else {
			struct sched_param sp = {.sched_priority = 0};
			pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
			pthread_attr_setschedpolicy(&a, SCHED_OTHER);
			pthread_attr_setschedparam(&a, &sp);
		}
		W[i].cpu = worker_cpu[i];
		e = pthread_create(&W[i].th, &a, worker_main, &W[i]);
		pthread_attr_destroy(&a);
		if (e) {
			printf("join: worker %d on core %d failed: %s\n", i + 1, worker_cpu[i], strerror(e));
			break;
		}
		created++;
	}
	pthread_sigmask(SIG_SETMASK, &oldmask, NULL);

	int rc = 0;
	uint64_t overruns = 0, lwakes = 0, leader_last = 0, lwork_max = 0, linterrupted = 0, stuck = 0;
	struct spinrec lrec;
	memset(&lrec, 0, sizeof lrec);
	uint32_t b = 0;

	if (created < NW) {
		rc = -1;
		goto stop;
	}
	while (atomic_load(&S.ready) < NW)
		usleep(1000);

	printf("threads:");
	{
		int pol;
		struct sched_param sp;
		pthread_getschedparam(pthread_self(), &pol, &sp);
		printf(" leader core %d %s %d;", LEADER_CPU, rt_policy_name((unsigned)pol), sp.sched_priority);
		for (int i = 0; i < NW; i++) {
			pthread_getschedparam(W[i].th, &pol, &sp);
			printf(" worker %d core %d %s %d;", i + 1, W[i].cpu, rt_policy_name((unsigned)pol), sp.sched_priority);
		}
		printf("\n");
	}
	if (S.spin_ns == SPIN_FOREVER)
		printf("join %s: %u s, %u blocks of %.2f us, 2 joins each, work %u us per thread per join, workers never "
		       "sleep\n",
		       mode_name[mode], secs, nblk, us(PERIOD_NS), work_us);
	else
		printf("join %s: %u s, %u blocks of %.2f us, 2 joins each, work %u us per thread per join, spin %llu us "
		       "then futex\n",
		       mode_name[mode], secs, nblk, us(PERIOD_NS), work_us, (unsigned long long)(S.spin_ns / 1000));
	fflush(stdout);

	uint64_t next = now_ns() + 10 * 1000 * 1000;
	for (b = 0; b < nblk && !g_stop; b++) {
		next += PERIOD_NS;
		struct timespec ts = {(time_t)(next / 1000000000ULL), (long)(next % 1000000000ULL)};
		while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR && !g_stop)
			;
		uint64_t tw = now_ns();
		jit[b] = tw > next ? rt_clamp_u32(tw - next) : 0;
		uint64_t block_ov = 0;
		for (int ph = 0; ph < 2; ph++) {
			uint32_t j = 2 * b + (uint32_t)ph;
			atomic_store_explicit(&S.done, 0, memory_order_relaxed);
			uint64_t t_rel = now_ns();
			atomic_fetch_add(&S.release, 1); /* seq_cst: also publishes done = 0 */
			int any = 0;
			for (int i = 0; i < NW; i++)
				if (atomic_load(&W[i].sleeping))
					any = 1;
			if (any) {
				futex_wake(&S.release, NW);
				lwakes++;
			}
			uint64_t ls = now_ns();
			burn(S.work_iters);
			uint64_t lf = now_ns();
			if (lf - ls > lwork_max)
				lwork_max = lf - ls;
			if (lf - ls > S.work_ns + STALL_NS)
				linterrupted++;
			if (wait_done(&lrec)) {
				stuck++;
				printf("join: workers did not finish within 1 s (block %u, phase %d); stopping\n", b, ph + 1);
				rc = -1;
				goto stop;
			}
			uint64_t t_end = now_ns();
			uint64_t last = lf, longest = lf - ls;
			for (int i = 0; i < NW; i++) {
				if (W[i].t_fin > last)
					last = W[i].t_fin;
				uint64_t wk = W[i].t_fin - W[i].t_start;
				if (wk > longest)
					longest = wk;
				st[i][j] = W[i].t_start > t_rel ? rt_clamp_u32(W[i].t_start - t_rel) : 0;
			}
			if (last == lf)
				leader_last++;
			fw[j] = rt_clamp_u32(t_end - last);
			uint64_t el = t_end - t_rel;
			ov[j] = el > longest ? rt_clamp_u32(el - longest) : 0;
			block_ov += ov[j];
		}
		blk[b] = rt_clamp_u32(block_ov);
		uint64_t tend = now_ns();
		if (tend >= next + PERIOD_NS) {
			overruns++;
			next = tend;
		}
	}

stop:
	atomic_store(&S.quit, 1);
	atomic_fetch_add(&S.release, 1);
	futex_wake(&S.release, NW);
	for (int i = 0; i < created; i++)
		pthread_join(W[i].th, NULL);
	pthread_setschedparam(pthread_self(), old_pol, &old_sp);
	pthread_setaffinity_np(pthread_self(), sizeof old_aff, &old_aff);

	uint32_t done_blk = b, done_join = 2 * b;
	if (done_blk == 0) {
		free(mem);
		return -1;
	}
	if (g_stop)
		printf("join %s: stopped by a signal after %u blocks\n", mode_name[mode], done_blk);

	printf("  %-36s %7s %8s %8s %8s %8s %8s %8s  (us)\n", "", "n", "p50", "p90", "p99", "p99.9", "p99.99", "max");
	struct rt_stats s;
	char name[64];
	for (int ph = 0; ph < 2; ph++) {
		printf(" join %d (%s), %s:\n", ph + 1, ph ? "buses" : "tracks",
		       ph ? "released right after join 1" : "released after the leader's sleep to the block start");
		for (int i = 0; i < NW; i++) {
			snprintf(name, sizeof name, "release -> start, worker %d (core %d)", i + 1, W[i].cpu);
			rt_stats_strided(st[i], done_blk, 2, (uint32_t)ph, scratch, A46_NS, &s);
			row(name, &s, A46_NS);
		}
		rt_stats_strided(fw, done_blk, 2, (uint32_t)ph, scratch, A46_NS, &s);
		row("last finish -> leader sees it", &s, A46_NS);
		rt_stats_strided(ov, done_blk, 2, (uint32_t)ph, scratch, A46_NS, &s);
		row("join overhead (elapsed - longest)", &s, A46_NS);
	}
	printf(" both joins:\n");
	rt_stats_compute(ov, done_join, scratch, A46_NS, &sum->ov);
	row("join overhead, every join", &sum->ov, A46_NS);
	rt_stats_compute(blk, done_blk, scratch, 2 * A46_NS, &sum->blk);
	row("overhead per block (2 joins)", &sum->blk, 2 * A46_NS);
	rt_stats_compute(jit, done_blk, scratch, 50000, &s);
	row("leader wake-up jitter per block", &s, 50000);

	printf(" paths: leader wait spin-hit %llu / futex %llu, futex wakes issued %llu, leader finished last %llu of %u\n",
	       (unsigned long long)lrec.hits, (unsigned long long)lrec.sleeps, (unsigned long long)lwakes,
	       (unsigned long long)leader_last, done_join);
	for (int i = 0; i < NW; i++)
		printf("        worker %d wait spin-hit %llu / futex %llu\n", i + 1, (unsigned long long)W[i].rec.hits,
		       (unsigned long long)W[i].rec.sleeps);
	printf(" work (nominal %u us): max leader %.1f, worker 1 %.1f, worker 2 %.1f us; stretched by > %llu us: "
	       "leader %llu, worker 1 %llu, worker 2 %llu\n",
	       work_us, us(lwork_max), us(W[0].work_max), us(W[1].work_max), (unsigned long long)(STALL_NS / 1000),
	       (unsigned long long)linterrupted, (unsigned long long)W[0].interrupted,
	       (unsigned long long)W[1].interrupted);
	printf(" spin stalls (> %llu us between two clock reads): leader %llu (max %.1f us), worker 1 %llu (max %.1f us), "
	       "worker 2 %llu (max %.1f us)\n",
	       (unsigned long long)(STALL_NS / 1000), (unsigned long long)lrec.stalls, us(lrec.max_gap),
	       (unsigned long long)W[0].rec.stalls, us(W[0].rec.max_gap), (unsigned long long)W[1].rec.stalls,
	       us(W[1].rec.max_gap));
	printf(" block overruns (block ended after the next deadline): %llu\n", (unsigned long long)overruns);

	int holds = sum->ov.p999 < A46_NS;
	char spin_s[24];
	if (S.spin_ns == SPIN_FOREVER)
		snprintf(spin_s, sizeof spin_s, "inf");
	else
		snprintf(spin_s, sizeof spin_s, "%llu", (unsigned long long)(S.spin_ns / 1000));
	printf("RESULT join mode=%s spin_us=%s work_us=%u blocks=%u joins=%u overhead_us p50=%.2f p99=%.2f p99.9=%.2f "
	       "max=%.2f per_block_p99.9=%.2fus (%.2f%% of %.0f us) overruns=%llu stuck=%llu mpc=%s rt=%s A46(<10us/join "
	       "at p99.9)=%s\n",
	       mode_name[mode], spin_s, work_us,
	       done_blk, done_join, us(sum->ov.p50), us(sum->ov.p99), us(sum->ov.p999), us(sum->ov.max),
	       us(sum->blk.p999), 100.0 * sum->blk.p999 / (double)PERIOD_NS, us(PERIOD_NS),
	       (unsigned long long)overruns, (unsigned long long)stuck, mpc_pid() ? "running" : "stopped",
	       g_noprio ? "none(INVALID)" : "FIFO", holds ? "holds" : "fails");
	fflush(stdout);
	sum->ok = rc == 0;
	sum->joins = done_join;
	free(mem);
	return rc;
}

static int cmd_join(int argc, char **argv)
{
	unsigned secs = argc > 0 ? (unsigned)strtoul(argv[0], NULL, 10) : 30;
	const char *modes = argc > 1 ? argv[1] : "all";
	unsigned work = argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 100;
	unsigned spin = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 20;
	if (secs < 1 || secs > 600 || work > 600 || spin > 1000) {
		printf("join: SECS 1-600, WORK_US 0-600, SPIN_US 0-1000\n");
		return 2;
	}
	int run[M_COUNT] = {0}, n = 0;
	if (strcmp(modes, "all") == 0) {
		for (int m = 0; m < M_COUNT; m++)
			run[m] = 1;
		n = M_COUNT;
	} else {
		char buf[64];
		snprintf(buf, sizeof buf, "%s", modes);
		for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
			int found = 0;
			for (int m = 0; m < M_COUNT; m++)
				if (strcmp(t, mode_name[m]) == 0) {
					if (!run[m])
						n++;
					run[m] = found = 1;
				}
			if (!found) {
				printf("join: unknown mode '%s' (spin, spinfutex, futex, all)\n", t);
				return 2;
			}
		}
	}
	if (sysconf(_SC_NPROCESSORS_ONLN) < 4) {
		printf("join: needs 4 online CPUs (leader on 3, workers on 1 and 2)\n");
		return 1;
	}
	g_noprio = getenv("KERN_RT_NOPRIO") && strcmp(getenv("KERN_RT_NOPRIO"), "1") == 0;
	if (g_noprio)
		printf("KERN_RT_NOPRIO=1: no real-time priority; a smoke test of the logic, the numbers mean nothing\n");
	install_signals();
	alarm(secs * (unsigned)n + 60);
	print_system();
	if (mlockall(MCL_CURRENT | MCL_FUTURE))
		printf("mlockall failed: %s (continuing; page faults may show in the results)\n", strerror(errno));
	int rc = 0;
	for (int m = 0; m < M_COUNT && !g_stop; m++) {
		if (!run[m])
			continue;
		unsigned t = secs;
		if (m == M_SPIN) {
			/* Workers at FIFO 79 that never sleep starve everything below them on cores 1 and 2: the EHCI IRQ
			 * thread (FIFO 50 on core 2 [V:S12]), the per-CPU kernel threads, and MPC's audio threads there. */
			int mpc = mpc_pid();
			if (mpc) {
				printf("join spin: skipped, MPC is running (pid %d): spinning workers would starve its audio "
				       "threads on cores 1 and 2\n",
				       mpc);
				continue;
			}
			if (t > 10) {
				printf("join spin: capped at 10 s (it starves cores 1 and 2 below FIFO 79)\n");
				t = 10;
			}
		}
		struct joinsum s;
		if (run_join(m, t, work, spin, &s))
			rc = 1;
	}
	return rc;
}

/* =========================================================================================================
 * irqs: read-only listing (A30)
 * ========================================================================================================= */

struct task {
	int pid, tid, irq;
	struct rt_task_stat st;
	uint32_t aff;
	char pcomm[32];
};

static struct task *g_tasks;
static int g_ntasks;

static uint32_t task_affinity(int tid)
{
	cpu_set_t set;
	CPU_ZERO(&set);
	if (sched_getaffinity(tid, sizeof set, &set))
		return 0;
	uint32_t m = 0;
	for (int c = 0; c < 32; c++)
		if (CPU_ISSET(c, &set))
			m |= 1u << c;
	return m;
}

/* Every thread that is an IRQ thread, a ksoftirqd, or has a real-time policy. */
static void collect_tasks(void)
{
	free(g_tasks);
	g_tasks = NULL;
	g_ntasks = 0;
	int cap = 0;
	DIR *d = opendir("/proc");
	if (!d)
		return;
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (!is_digits(e->d_name))
			continue;
		char path[96], pcomm[32];
		snprintf(path, sizeof path, "/proc/%.16s/comm", e->d_name);
		read_file(path, pcomm, sizeof pcomm);
		chomp(pcomm);
		snprintf(path, sizeof path, "/proc/%.16s/task", e->d_name);
		DIR *td = opendir(path);
		if (!td)
			continue;
		struct dirent *te;
		while ((te = readdir(td)) != NULL) {
			if (!is_digits(te->d_name))
				continue;
			char sp[128], buf[1024];
			snprintf(sp, sizeof sp, "/proc/%.16s/task/%.16s/stat", e->d_name, te->d_name);
			if (read_file(sp, buf, sizeof buf) <= 0)
				continue;
			struct rt_task_stat st;
			if (rt_parse_stat(buf, &st))
				continue;
			int irq = rt_irq_of_thread(st.comm);
			if (irq < 0 && st.policy == 0 && strncmp(st.comm, "ksoftirqd/", 10) != 0)
				continue;
			if (g_ntasks == cap) {
				cap = cap ? cap * 2 : 256;
				struct task *n = realloc(g_tasks, (size_t)cap * sizeof *n);
				if (!n)
					break;
				g_tasks = n;
			}
			struct task *t = &g_tasks[g_ntasks++];
			t->pid = atoi(e->d_name);
			t->tid = atoi(te->d_name);
			t->irq = irq;
			t->st = st;
			t->aff = task_affinity(t->tid);
			snprintf(t->pcomm, sizeof t->pcomm, "%s", pcomm);
		}
		closedir(td);
	}
	closedir(d);
}

static int task_cmp(const void *a, const void *b)
{
	const struct task *x = a, *y = b;
	if (x->irq != y->irq)
		return x->irq - y->irq;
	if (x->pid != y->pid)
		return x->pid - y->pid;
	return x->tid - y->tid;
}

struct irqsnap {
	int ncpu, n;
	uint64_t t;
	struct rt_irq q[256];
};

static int read_interrupts(struct irqsnap *s)
{
	FILE *f = fopen("/proc/interrupts", "re");
	s->n = 0;
	s->ncpu = 0;
	if (!f)
		return -1;
	char line[512];
	s->t = now_ns();
	if (fgets(line, sizeof line, f))
		s->ncpu = rt_irq_header_cpus(line);
	while (s->n < 256 && fgets(line, sizeof line, f))
		if (rt_irq_parse_line(line, s->ncpu, &s->q[s->n]) == 0)
			s->n++;
	fclose(f);
	return 0;
}

static const struct rt_irq *find_irq(const struct irqsnap *s, const char *label)
{
	for (int i = 0; i < s->n; i++)
		if (strcmp(s->q[i].label, label) == 0)
			return &s->q[i];
	return NULL;
}

static const char *irq_mark(const char *desc)
{
	if (strstr(desc, AUDIO_DMA_NAME))
		return "<- AUDIO DMA? (A30: presumed I2S DMA)";
	if (strstr(desc, "ehci"))
		return "<- EHCI: surface, SD card reader, drive bay";
	return "";
}

static const char *irq_desc_of(const struct irqsnap *s, int irq)
{
	char l[16];
	snprintf(l, sizeof l, "%d", irq);
	const struct rt_irq *q = find_irq(s, l);
	return q ? q->desc : "";
}

static void print_task(const struct task *t, const char *mark)
{
	char aff[64];
	rt_cpulist_format(t->aff, aff, sizeof aff);
	if (t->st.flags & RT_PF_KTHREAD)
		printf("  %6d %-5s %3u  cpus %-5s last %d  %s%s%s\n", t->tid, rt_policy_name(t->st.policy),
		       t->st.rt_priority, aff, t->st.processor, t->st.comm, mark[0] ? "  " : "", mark);
	else
		printf("  %6d %-5s %3u  cpus %-5s last %d  %s (process %d %s)\n", t->tid, rt_policy_name(t->st.policy),
		       t->st.rt_priority, aff, t->st.processor, t->st.comm, t->pid, t->pcomm);
}

/* Running ALSA substreams; returns the period interrupts per second they imply, in total. */
static double print_pcms(void)
{
	double total = 0;
	int any = 0;
	DIR *d = opendir("/proc/asound");
	if (!d)
		return 0;
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (strncmp(e->d_name, "card", 4) != 0 || !is_digits(e->d_name + 4))
			continue;
		char cp[128];
		snprintf(cp, sizeof cp, "/proc/asound/%.16s", e->d_name);
		DIR *cd = opendir(cp);
		if (!cd)
			continue;
		struct dirent *pe;
		while ((pe = readdir(cd)) != NULL) {
			size_t l = strlen(pe->d_name);
			if (strncmp(pe->d_name, "pcm", 3) != 0 || l < 5 ||
			    (pe->d_name[l - 1] != 'p' && pe->d_name[l - 1] != 'c'))
				continue;
			for (int sub = 0; sub < 8; sub++) {
				char hp[192], buf[1024], stp[192], stb[256];
				snprintf(hp, sizeof hp, "%s/%.16s/sub%d/hw_params", cp, pe->d_name, sub);
				if (read_file(hp, buf, sizeof buf) < 0)
					break;
				if (strncmp(buf, "closed", 6) == 0)
					continue;
				const char *r = strstr(buf, "rate: "), *ps = strstr(buf, "period_size: ");
				unsigned rate = r ? (unsigned)strtoul(r + 6, NULL, 10) : 0;
				unsigned period = ps ? (unsigned)strtoul(ps + 13, NULL, 10) : 0;
				snprintf(stp, sizeof stp, "%s/%.16s/sub%d/status", cp, pe->d_name, sub);
				read_file(stp, stb, sizeof stb);
				const char *sv = strstr(stb, "state: ");
				char state[24] = "?";
				if (sv)
					sscanf(sv + 7, "%23s", state);
				double rps = period ? (double)rate / period : 0;
				printf("  %s %s sub%d: %s, rate %u, period %u frames -> %.1f period interrupts/s\n", e->d_name,
				       pe->d_name, sub, state, rate, period, rps);
				if (strcmp(state, "RUNNING") == 0)
					total += rps;
				any = 1;
			}
		}
		closedir(cd);
	}
	closedir(d);
	if (!any)
		printf("  no open PCM substreams\n");
	return total;
}

static int cmd_irqs(int argc, char **argv)
{
	unsigned secs = argc > 0 ? (unsigned)strtoul(argv[0], NULL, 10) : 5;
	if (secs < 1 || secs > 120)
		secs = 5;
	static struct irqsnap a, b;
	printf("%s irqs (read-only)\n", VERSION);
	print_system();
	if (read_interrupts(&a)) {
		printf("cannot read /proc/interrupts\n");
		return 1;
	}
	collect_tasks();
	qsort(g_tasks, (size_t)g_ntasks, sizeof *g_tasks, task_cmp);

	printf("\n-- IRQ threads: tid policy prio, allowed cpus, last cpu, name\n");
	for (int i = 0; i < g_ntasks; i++)
		if (g_tasks[i].irq >= 0)
			print_task(&g_tasks[i], irq_mark(irq_desc_of(&a, g_tasks[i].irq)));
	printf("\n-- other kernel threads with a real-time policy, and ksoftirqd\n");
	for (int i = 0; i < g_ntasks; i++)
		if (g_tasks[i].irq < 0 && (g_tasks[i].st.flags & RT_PF_KTHREAD))
			print_task(&g_tasks[i], "");
	printf("\n-- user threads with a real-time policy\n");
	for (int i = 0; i < g_ntasks; i++)
		if (g_tasks[i].irq < 0 && !(g_tasks[i].st.flags & RT_PF_KTHREAD))
			print_task(&g_tasks[i], "");

	printf("\n-- ALSA substreams\n");
	double pcm_rate = print_pcms();

	printf("\n-- interrupts over %u s\n", secs);
	fflush(stdout);
	sleep(secs);
	read_interrupts(&b);
	double dt = (double)(b.t - a.t) / 1e9;
	int nc = b.ncpu > RT_MAXCPU ? RT_MAXCPU : b.ncpu;
	printf("  %-5s %-5s %-5s", "irq", "aff", "eff");
	for (int c = 0; c < nc; c++)
		printf(" %7s%d", "/s cpu", c);
	printf(" %9s  %-10s %s\n", "total/s", "thread", "description");

	char res_dma[512] = "", res_ehci[256] = "";
	size_t ld = 0, le = 0;
	for (int i = 0; i < b.n; i++) {
		const struct rt_irq *q = &b.q[i];
		const struct rt_irq *o = find_irq(&a, q->label);
		double rate[RT_MAXCPU], tot = 0;
		for (int c = 0; c < nc; c++) {
			uint64_t d = o && q->cnt[c] >= o->cnt[c] ? q->cnt[c] - o->cnt[c] : 0;
			rate[c] = (double)d / dt;
			tot += rate[c];
		}
		char aff[32] = "", eff[32] = "", thr[32] = "-";
		if (q->irq >= 0) {
			char p[96];
			snprintf(p, sizeof p, "/proc/irq/%d/smp_affinity_list", q->irq);
			read_file(p, aff, sizeof aff);
			chomp(aff);
			snprintf(p, sizeof p, "/proc/irq/%d/effective_affinity_list", q->irq);
			read_file(p, eff, sizeof eff);
			chomp(eff);
			size_t tl = 0;
			for (int t = 0; t < g_ntasks; t++)
				if (g_tasks[t].irq == q->irq && tl < sizeof thr - 12) {
					int n = snprintf(thr + tl, sizeof thr - tl, "%s%s%u", tl ? "," : "",
							 g_tasks[t].st.policy == 1 ? "F" : rt_policy_name(g_tasks[t].st.policy),
							 g_tasks[t].st.rt_priority);
					if (n > 0)
						tl += (size_t)n;
				}
		}
		if (tot == 0 && q->irq >= 0 && !irq_mark(q->desc)[0])
			continue; /* quiet lines are in the snapshot below */
		printf("  %-5s %-5s %-5s", q->label, aff[0] ? aff : "-", eff[0] ? eff : "-");
		for (int c = 0; c < nc; c++)
			printf(" %8.1f", rate[c]);
		const char *mark = irq_mark(q->desc);
		printf(" %9.1f  %-10s %s%s%s\n", tot, thr, q->desc, mark[0] ? "  " : "", mark);
		if (strstr(q->desc, AUDIO_DMA_NAME) && ld < sizeof res_dma - 64)
			ld += (size_t)snprintf(res_dma + ld, sizeof res_dma - ld, "%s%d:%s:cpus%s:%.1f/s", ld ? "," : "",
					       q->irq, thr, aff, tot);
		if (strstr(q->desc, "ehci") && le < sizeof res_ehci - 64)
			le += (size_t)snprintf(res_ehci + le, sizeof res_ehci - le, "%s%d:%s:cpus%s:%.1f/s", le ? "," : "",
					       q->irq, thr, aff, tot);
	}
	printf("  (IRQ lines with no interrupts in the window and no mark are left out; F = SCHED_FIFO)\n");

	printf("\n-- audio DMA check: running substreams imply %.1f period interrupts/s in total\n", pcm_rate);
	for (int i = 0; i < b.n; i++) {
		const struct rt_irq *q = &b.q[i];
		if (!strstr(q->desc, AUDIO_DMA_NAME))
			continue;
		const struct rt_irq *o = find_irq(&a, q->label);
		double tot = 0;
		for (int c = 0; c < nc; c++)
			tot += o && q->cnt[c] >= o->cnt[c] ? (double)(q->cnt[c] - o->cnt[c]) / dt : 0;
		if (pcm_rate > 0)
			printf("  IRQ %d: %.1f/s = %.2f x the period rate\n", q->irq, tot, tot / pcm_rate);
		else
			printf("  IRQ %d: %.1f/s; no running substream to compare with\n", q->irq, tot);
	}
	printf("RESULT irqs audio_dma=%s ehci=%s pcm_period_irqs=%.1f/s window=%.1fs mpc=%s\n", res_dma[0] ? res_dma : "none",
	       res_ehci[0] ? res_ehci : "none", pcm_rate, dt, mpc_pid() ? "running" : "stopped");
	return 0;
}

/* =========================================================================================================
 * irqtest and irqrestore (A30)
 * ========================================================================================================= */

/* Restores what the state file records; reads back; removes the file when everything is back. */
static int restore_from_file(void)
{
	FILE *f = fopen(STATE_FILE, "re");
	if (!f) {
		printf("irqrestore: no %s, nothing to restore\n", STATE_FILE);
		return 0;
	}
	char line[256];
	int bad = 0, n = 0;
	if (!fgets(line, sizeof line, f) || strncmp(line, "kern-rt-irq-state 1", 19) != 0) {
		printf("irqrestore: %s has an unknown format; left in place\n", STATE_FILE);
		fclose(f);
		return 1;
	}
	while (fgets(line, sizeof line, f)) {
		int tid, irq;
		unsigned pol, prio;
		char comm[64], aff[64];
		if (sscanf(line, "thread %d %u %u %63[^\n]", &tid, &pol, &prio, comm) == 4) {
			n++;
			char p[64], buf[1024];
			struct rt_task_stat st;
			snprintf(p, sizeof p, "/proc/%d/stat", tid);
			if (read_file(p, buf, sizeof buf) <= 0 || rt_parse_stat(buf, &st) || strcmp(st.comm, comm) != 0) {
				printf("  thread %d %s: gone or renamed, nothing to restore\n", tid, comm);
				continue;
			}
			struct sched_param sp = {.sched_priority = (int)prio};
			int e = sched_setscheduler(tid, (int)pol, &sp) ? errno : 0;
			int gp = sched_getscheduler(tid);
			struct sched_param gsp = {0};
			sched_getparam(tid, &gsp);
			int ok = !e && gp == (int)pol && gsp.sched_priority == (int)prio;
			printf("  thread %d %s: restore %s %u -> now %s %d: %s%s%s\n", tid, comm, rt_policy_name(pol), prio,
			       rt_policy_name((unsigned)gp), gsp.sched_priority, ok ? "ok" : "FAILED", e ? ", " : "",
			       e ? strerror(e) : "");
			if (!ok)
				bad++;
		} else if (sscanf(line, "irq %d %63s", &irq, aff) == 2) {
			n++;
			char p[96], back[64], w[72];
			snprintf(p, sizeof p, "/proc/irq/%d/smp_affinity_list", irq);
			snprintf(w, sizeof w, "%s\n", aff);
			int e = write_file(p, w);
			read_file(p, back, sizeof back);
			chomp(back);
			uint32_t want = 0, got = 1;
			int ok = !e && rt_cpulist_parse(aff, &want) == 0 && rt_cpulist_parse(back, &got) == 0 && want == got;
			printf("  irq %d: restore affinity %s -> now %s: %s%s%s\n", irq, aff, back, ok ? "ok" : "FAILED",
			       e ? ", " : "", e ? strerror(-e) : "");
			if (!ok)
				bad++;
		}
	}
	fclose(f);
	if (bad) {
		printf("irqrestore: %d of %d entries NOT restored; %s kept. A reboot resets them.\n", bad, n, STATE_FILE);
		return 1;
	}
	unlink(STATE_FILE);
	printf("irqrestore: %d entries restored and read back; %s removed\n", n, STATE_FILE);
	return 0;
}

struct target {
	int irq, set_aff;
	char desc[128], aff[64], eff[64];
};

static int cmd_irqtest(int argc, char **argv)
{
	int apply = 0, ehci = 0, prio = 85, cpu = LEADER_CPU, nforced = 0;
	unsigned secs = 10;
	int forced[16];
	for (int i = 0; i < argc; i++) {
		if (strcmp(argv[i], "--apply") == 0)
			apply = 1;
		else if (strcmp(argv[i], "--ehci") == 0)
			ehci = 1;
		else if (strcmp(argv[i], "--irq") == 0 && i + 1 < argc && nforced < 16)
			forced[nforced++] = atoi(argv[++i]);
		else if (strcmp(argv[i], "--prio") == 0 && i + 1 < argc)
			prio = atoi(argv[++i]);
		else if (strcmp(argv[i], "--cpu") == 0 && i + 1 < argc)
			cpu = atoi(argv[++i]);
		else if (strcmp(argv[i], "--secs") == 0 && i + 1 < argc)
			secs = (unsigned)strtoul(argv[++i], NULL, 10);
		else {
			printf("irqtest: unknown argument '%s'\n", argv[i]);
			return 2;
		}
	}
	if (prio < 1 || prio > 98 || cpu < 0 || cpu > 3 || secs < 1 || secs > 120) {
		printf("irqtest: --prio 1-98, --cpu 0-3, --secs 1-120\n");
		return 2;
	}
	printf("%s irqtest (%s)\n", VERSION, apply ? "APPLY" : "plan only, nothing is changed");
	static struct irqsnap snap, s0, s1;
	read_interrupts(&snap);
	collect_tasks();
	qsort(g_tasks, (size_t)g_ntasks, sizeof *g_tasks, task_cmp);

	struct target tg[16];
	int nt = 0;
	for (int i = 0; i < snap.n && nt < 16; i++) {
		const struct rt_irq *q = &snap.q[i];
		if (q->irq < 0)
			continue;
		int pick = 0, set_aff = 0;
		if (nforced) {
			for (int k = 0; k < nforced; k++)
				if (forced[k] == q->irq)
					pick = set_aff = 1;
		} else if (strstr(q->desc, AUDIO_DMA_NAME)) {
			pick = set_aff = 1;
		}
		if (!pick && ehci && strstr(q->desc, "ehci"))
			pick = 1;
		if (!pick)
			continue;
		struct target *t = &tg[nt++];
		t->irq = q->irq;
		t->set_aff = set_aff;
		snprintf(t->desc, sizeof t->desc, "%s", q->desc);
		char p[96];
		snprintf(p, sizeof p, "/proc/irq/%d/smp_affinity_list", q->irq);
		read_file(p, t->aff, sizeof t->aff);
		chomp(t->aff);
		snprintf(p, sizeof p, "/proc/irq/%d/effective_affinity_list", q->irq);
		read_file(p, t->eff, sizeof t->eff);
		chomp(t->eff);
	}
	if (nt == 0) {
		printf("irqtest: no IRQ matches (%s%s); nothing to do\n", nforced ? "--irq" : AUDIO_DMA_NAME,
		       ehci ? ", ehci" : "");
		return 1;
	}

	printf("plan (a reboot also resets every value):\n");
	int nthreads = 0;
	for (int i = 0; i < nt; i++) {
		struct target *t = &tg[i];
		printf("  IRQ %d (%s)  %s\n", t->irq, t->desc, irq_mark(t->desc));
		if (t->set_aff)
			printf("    affinity %s (effective %s) -> %d\n", t->aff, t->eff[0] ? t->eff : "?", cpu);
		else
			printf("    affinity %s (effective %s): unchanged\n", t->aff, t->eff[0] ? t->eff : "?");
		int found = 0;
		for (int k = 0; k < g_ntasks; k++) {
			if (g_tasks[k].irq != t->irq)
				continue;
			found = 1;
			nthreads++;
			char aff[64];
			rt_cpulist_format(g_tasks[k].aff, aff, sizeof aff);
			printf("    thread %d %s: %s %u (cpus %s) -> FIFO %d\n", g_tasks[k].tid, g_tasks[k].st.comm,
			       rt_policy_name(g_tasks[k].st.policy), g_tasks[k].st.rt_priority, aff, prio);
		}
		if (!found)
			printf("    no irq/%d-* thread (not threaded?): priority cannot be set\n", t->irq);
	}
	printf("  then: join spinfutex for %u s (leader FIFO %d on core %d, workers FIFO %d on cores 1 and 2), then "
	       "restore and read back\n",
	       secs, LEADER_PRIO, LEADER_CPU, WORKER_PRIO);
	if (!apply) {
		printf("RESULT irqtest plan-only targets=%d threads=%d; run with --apply (as root, MPC stopped) to apply\n", nt,
		       nthreads);
		return 0;
	}

	if (geteuid() != 0) {
		printf("irqtest: --apply needs root\n");
		return 1;
	}
	int mpc = mpc_pid();
	if (mpc) {
		printf("irqtest: MPC is running (pid %d); --apply runs only with MPC stopped (rt.sh irqtest)\n", mpc);
		return 1;
	}
	struct stat sb;
	if (stat(STATE_FILE, &sb) == 0) {
		printf("irqtest: %s exists from an earlier run: run `kern-rt irqrestore` first\n", STATE_FILE);
		return 1;
	}

	/* 1. record */
	FILE *f = fopen(STATE_FILE, "we");
	if (!f) {
		printf("irqtest: cannot write %s: %s\n", STATE_FILE, strerror(errno));
		return 1;
	}
	fprintf(f, "kern-rt-irq-state 1\n");
	for (int i = 0; i < nt; i++) {
		if (tg[i].set_aff)
			fprintf(f, "irq %d %s\n", tg[i].irq, tg[i].aff);
		for (int k = 0; k < g_ntasks; k++)
			if (g_tasks[k].irq == tg[i].irq)
				fprintf(f, "thread %d %u %u %s\n", g_tasks[k].tid, g_tasks[k].st.policy, g_tasks[k].st.rt_priority,
					g_tasks[k].st.comm);
	}
	fflush(f);
	fsync(fileno(f));
	fclose(f);
	printf("recorded the old values in %s\n", STATE_FILE);
	install_signals();
	alarm(secs + 60);

	/* 2. set and read back */
	int set_bad = 0;
	for (int i = 0; i < nt && !g_stop; i++) {
		if (tg[i].set_aff) {
			char p[96], w[16], back[64];
			snprintf(p, sizeof p, "/proc/irq/%d/smp_affinity_list", tg[i].irq);
			snprintf(w, sizeof w, "%d\n", cpu);
			int e = write_file(p, w);
			read_file(p, back, sizeof back);
			chomp(back);
			char ep[96], eff[64];
			snprintf(ep, sizeof ep, "/proc/irq/%d/effective_affinity_list", tg[i].irq);
			read_file(ep, eff, sizeof eff);
			chomp(eff);
			uint32_t got = 0;
			int ok = !e && rt_cpulist_parse(back, &got) == 0 && got == (1u << cpu);
			printf("  irq %d: affinity -> %d: now %s (effective %s): %s%s%s\n", tg[i].irq, cpu, back,
			       eff[0] ? eff : "?", ok ? "ok" : "FAILED", e ? ", " : "", e ? strerror(-e) : "");
			if (!ok)
				set_bad++;
		}
		for (int k = 0; k < g_ntasks; k++) {
			if (g_tasks[k].irq != tg[i].irq)
				continue;
			struct sched_param sp = {.sched_priority = prio};
			int e = sched_setscheduler(g_tasks[k].tid, SCHED_FIFO, &sp) ? errno : 0;
			int gp = sched_getscheduler(g_tasks[k].tid);
			struct sched_param gsp = {0};
			sched_getparam(g_tasks[k].tid, &gsp);
			int ok = !e && gp == SCHED_FIFO && gsp.sched_priority == prio;
			printf("  thread %d %s: -> FIFO %d: now %s %d: %s%s%s\n", g_tasks[k].tid, g_tasks[k].st.comm, prio,
			       rt_policy_name((unsigned)gp), gsp.sched_priority, ok ? "ok" : "FAILED", e ? ", " : "",
			       e ? strerror(e) : "");
			if (!ok)
				set_bad++;
		}
	}

	/* 3. join with the new values */
	int join_ok = 0;
	if (!set_bad && !g_stop) {
		if (mlockall(MCL_CURRENT | MCL_FUTURE))
			printf("mlockall failed: %s\n", strerror(errno));
		read_interrupts(&s0);
		struct joinsum js;
		join_ok = run_join(M_SPINFUTEX, secs, 100, 20, &js) == 0;
		read_interrupts(&s1);
		for (int i = 0; i < nt; i++) {
			char l[16];
			snprintf(l, sizeof l, "%d", tg[i].irq);
			const struct rt_irq *x = find_irq(&s0, l), *y = find_irq(&s1, l);
			if (!x || !y)
				continue;
			printf("  irq %d during the join:", tg[i].irq);
			for (int c = 0; c < s1.ncpu && c < RT_MAXCPU; c++)
				printf(" cpu%d +%llu", c, (unsigned long long)(y->cnt[c] - x->cnt[c]));
			printf("\n");
		}
		for (int k = 0; k < g_ntasks; k++)
			for (int i = 0; i < nt; i++)
				if (g_tasks[k].irq == tg[i].irq) {
					char aff[64];
					rt_cpulist_format(task_affinity(g_tasks[k].tid), aff, sizeof aff);
					printf("  thread %d %s: allowed cpus now %s (follows the IRQ's affinity when it next "
					       "fires)\n",
					       g_tasks[k].tid, g_tasks[k].st.comm, aff);
				}
	} else if (set_bad) {
		printf("irqtest: %d values did not take; no join, restoring\n", set_bad);
	}

	/* 4. restore and read back */
	alarm(0);
	printf("restore:\n");
	int rb = restore_from_file();
	printf("RESULT irqtest set=%s join=%s restore=%s prio=%d cpu=%d targets=%d\n", set_bad ? "FAILED" : "ok",
	       set_bad ? "skipped" : join_ok ? "ok" : "failed", rb ? "FAILED" : "ok", prio, cpu, nt);
	return set_bad || rb ? 1 : 0;
}

static void usage(void)
{
	printf("%s\n"
	       "  kern-rt join [SECS] [MODES] [WORK_US] [SPIN_US]   fork-join benchmark (A46); MODES spin,spinfutex,futex|all\n"
	       "  kern-rt irqs [SECS]                               read-only IRQ and RT thread listing (A30)\n"
	       "  kern-rt irqtest [--apply] [--ehci] [--irq N]... [--prio P] [--cpu C] [--secs S]\n"
	       "                                                    A30 change test; plan only without --apply\n"
	       "  kern-rt irqrestore                                restore from %s\n",
	       VERSION, STATE_FILE);
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 2) {
		usage();
		return 2;
	}
	const char *cmd = argv[1];
	if (strcmp(cmd, "join") == 0)
		return cmd_join(argc - 2, argv + 2);
	if (strcmp(cmd, "irqs") == 0)
		return cmd_irqs(argc - 2, argv + 2);
	if (strcmp(cmd, "irqtest") == 0)
		return cmd_irqtest(argc - 2, argv + 2);
	if (strcmp(cmd, "irqrestore") == 0)
		return restore_from_file();
	if (strcmp(cmd, "version") == 0) {
		printf("%s\n", VERSION);
		return 0;
	}
	usage();
	return 2;
}
