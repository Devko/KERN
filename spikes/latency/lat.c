/*
 * SPIKE (M2) - throwaway; answers A04, A05 and A06 in docs/concept/ASSUMPTIONS.md as far as a test tool can.
 * Nothing in kern/ uses it.
 *
 * kern-lat: analog round trip and duplex stability of the Force's ADA2, written against the kernel's ALSA ioctl
 * interface (<sound/asound.h>) like spikes/tone, so it needs no libasound and links statically.
 *
 *   kern-lat info                      what playback and capture accept; which test settings HW_REFINE takes
 *   kern-lat rt [-o OUT] [-i IN] [-r REPS] [PxN ...]
 *                                      round trip through a loopback cable. First a scan: a -20 dBFS noise burst
 *                                      on each output in turn, both inputs captured, so the tool finds the
 *                                      cable. Then REPS takes (default 10) per setting PxN (period P frames,
 *                                      N periods per buffer; default 128x3 128x2 64x3 64x2 32x3 32x2)
 *   kern-lat pass SECS [PERIOD NPERIODS]
 *                                      duplex passthrough (default 64 x 2), inputs 1-2 to outputs that do not
 *                                      reach the inputs (checked first), SCHED_FIFO 80 on core 3, mlockall;
 *                                      xruns, period interval jitter, wake-up backlog, playback queue, drift
 *   kern-lat soak SECS [PERIOD NPERIODS] [LOADPCT] [WORKPCT]
 *                                      pass plus busy threads on cores 0-2 at LOADPCT duty (default 70, at most
 *                                      90) and, if WORKPCT > 0, that share of each period spun in the audio
 *                                      thread; core temperatures and cpufreq every 10 s (sysfs, read only)
 *
 * The card id comes from $KERN_LAT_CARD (default ADA2), resolved through /proc/asound/<id>. Rate 44100 Hz,
 * S32_LE, read/write interleaved, 4 playback and 2 capture channels (MPC's setup [V:S12 "ALSA"]). Nothing is
 * written to any file and no ALSA control is changed (ADA2 has none [V:S13]); output goes to stdout.
 * Every mode opens the PCMs, so MPC must be stopped (EBUSY otherwise).
 *
 * Build with -DLAT_TEST for the host self-test of the delay estimator (no ALSA, no device).
 *
 * Time-carrying ALSA structures (status, sync_ptr) are not used: Ubuntu's armhf toolchain builds with 64-bit
 * time_t, and DELAY gives the positions this tool needs without them.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#ifndef LAT_TEST
#include <sound/asound.h>
#endif

#define VERSION "kern-lat spike 1"
#define RATE 44100

/* ---- test signal and delay estimator (shared with the host self-test) ---- */

#define SIG_LEN 4096 /* pseudo-random +-1 burst, 92.9 ms */
#define SIG_AMP 0.1  /* -20 dBFS peak and RMS */
#define SIG_FADE 32  /* raised-cosine edges against clicks */
#define PRE 256      /* capture kept before the burst's playback index: negative lags down to -256 */
#define MAXLAG 4096  /* longest lag searched, 92.9 ms */
#define CAP_LEN (PRE + MAXLAG + SIG_LEN)
#define PNR_FOUND 20.0 /* correlation peak over correlation noise: above this the burst was found */
#define PNR_GUARD 10.0 /* above this, and above GUARD_DB, an output counts as reaching an input (feedback guard) */
#define GUARD_DB -40.0 /* a path weaker than this cannot ring audibly; crosstalk on the board stays below it */

static uint32_t rng_state = 0x4b45524e; /* "KERN" */

static uint32_t rng(void)
{
	uint32_t x = rng_state; /* xorshift32 */
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return rng_state = x;
}

static void make_signal(float *s, int n)
{
	rng_state = 0x4b45524e;
	for (int i = 0; i < n; i++) {
		double g = 1.0;
		if (i < SIG_FADE)
			g = 0.5 - 0.5 * cos(M_PI * (i + 0.5) / SIG_FADE);
		else if (n - 1 - i < SIG_FADE)
			g = 0.5 - 0.5 * cos(M_PI * (n - 1 - i + 0.5) / SIG_FADE);
		s[i] = (float)(SIG_AMP * g * ((rng() >> 31) ? 1.0 : -1.0));
	}
}

struct est {
	int found;
	double lag;     /* frames, capture index minus playback index of the burst start; sub-sample */
	int sign;       /* +1, or -1 when the path inverts polarity */
	double pnr;     /* |peak| / RMS of the correlation away from the peak */
	double ncc;     /* normalized correlation at the peak, 0..1 */
	double gain_db; /* level of the burst in the capture relative to what was sent (energy ratio, noise included) */
	double peak_dbfs; /* largest captured sample in the window */
};

/* cap[k] holds capture index (start of the burst's playback index) - pre + k. The lag tau is searched over
 * [-pre, ncap - n - pre]; corr(tau) = sum ref[i] * cap[i + tau + pre], after removing cap's mean (DC). */
static void estimate(const float *ref, int n, const float *cap, int ncap, int pre, struct est *e)
{
	static double corr[CAP_LEN];
	int nlag = ncap - n + 1;
	memset(e, 0, sizeof *e);
	if (nlag < 3 || nlag > CAP_LEN)
		return;
	double mean = 0, peak = 0, sref = 0, eref = 0;
	for (int k = 0; k < ncap; k++) {
		mean += cap[k];
		if (fabs(cap[k]) > peak)
			peak = fabs(cap[k]);
	}
	mean /= ncap;
	for (int i = 0; i < n; i++) {
		sref += ref[i];
		eref += (double)ref[i] * ref[i];
	}
	int best = 0;
	for (int k = 0; k < nlag; k++) {
		double acc = 0;
		const float *c = cap + k;
		for (int i = 0; i < n; i++)
			acc += (double)ref[i] * c[i];
		corr[k] = acc - mean * sref;
		if (fabs(corr[k]) > fabs(corr[best]))
			best = k;
	}
	double noise = 0;
	int nn = 0;
	for (int k = 0; k < nlag; k++)
		if (abs(k - best) > 64) {
			noise += corr[k] * corr[k];
			nn++;
		}
	noise = nn ? sqrt(noise / nn) : 0;
	e->sign = corr[best] < 0 ? -1 : 1;
	double y0 = e->sign * corr[best], frac = 0;
	if (best > 0 && best < nlag - 1) { /* parabola through the peak and its neighbours */
		double ym = e->sign * corr[best - 1], yp = e->sign * corr[best + 1], den = ym - 2 * y0 + yp;
		if (den < 0)
			frac = 0.5 * (ym - yp) / den;
		if (frac > 0.5)
			frac = 0.5;
		if (frac < -0.5)
			frac = -0.5;
	}
	double ecap = 0;
	for (int i = 0; i < n; i++) {
		double v = cap[best + i] - mean;
		ecap += v * v;
	}
	e->lag = best - pre + frac;
	e->pnr = noise > 0 ? y0 / noise : INFINITY;
	e->ncc = ecap > 0 ? y0 / sqrt(eref * ecap) : 0;
	e->gain_db = ecap > 0 ? 10.0 * log10(ecap / eref) : -INFINITY;
	e->peak_dbfs = peak > 0 ? 20.0 * log10(peak) : -INFINITY;
	e->found = e->pnr >= PNR_FOUND;
}

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

#ifdef LAT_TEST
/* ---- host self-test: a known delay through a band-limited, fractional-delay path, with noise ---- */

static double gauss(void)
{
	double u1 = (rng() + 1.0) / 4294967297.0, u2 = (rng() + 1.0) / 4294967297.0;
	return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

/* The burst sent at playback index 0, through a low-pass at 0.45 fs (about the converters' band edge),
 * delayed by d frames, gain g (dB), polarity, optional DC and a 10 Hz one-pole high-pass (AC coupling),
 * plus white noise at noise_dbfs RMS. cap[k] is capture index k - PRE. */
static void synth(const float *sig, float *cap, double d, double g_db, int sign, double dc, int hp,
		  double noise_dbfs, int with_signal)
{
	const int half = 48;
	const double fc = 0.45, g = pow(10.0, g_db / 20.0), nrms = pow(10.0, noise_dbfs / 20.0);
	for (int k = 0; k < CAP_LEN; k++) {
		double t = (double)(k - PRE) - d, acc = 0; /* time relative to the burst start */
		if (with_signal) {
			int i0 = (int)floor(t) - half, i1 = (int)floor(t) + half;
			for (int i = i0 < 0 ? 0 : i0; i <= i1 && i < SIG_LEN; i++) {
				double x = t - i, h;
				h = fabs(x) < 1e-12 ? 2 * fc : sin(2 * M_PI * fc * x) / (M_PI * x);
				h *= 0.5 + 0.5 * cos(M_PI * x / (half + 1)); /* Hann window */
				acc += sig[i] * h;
			}
		}
		cap[k] = (float)(sign * g * acc + dc + nrms * gauss());
	}
	if (hp) { /* y[n] = a (y[n-1] + x[n] - x[n-1]) */
		double a = 1.0 / (1.0 + 2 * M_PI * 10.0 / RATE), px = cap[0], py = 0; /* settled: no start transient */
		for (int k = 0; k < CAP_LEN; k++) {
			double x = cap[k], y = a * (py + x - px);
			px = x, py = y;
			cap[k] = (float)y;
		}
	}
}

int main(void)
{
	static float sig[SIG_LEN], cap[CAP_LEN];
	make_signal(sig, SIG_LEN);
	struct {
		const char *what;
		double d, g_db;
		int sign;
		double dc;
		int hp;
		double noise;
		int sig;
	} c[] = {
		{"integer delay, clean", 37.0, 0, 1, 0, 0, -140, 1},
		{"fractional 0.25", 123.25, 0, 1, 0, 0, -110, 1},
		{"fractional 0.5", 1000.5, -6, 1, 0, 0, -110, 1},
		{"fractional 0.75, near MAXLAG", 4000.75, -6, 1, 0, 0, -110, 1},
		{"negative lag", -10.3, 0, 1, 0, 0, -110, 1},
		{"inverted polarity", 211.6, -3, -1, 0, 0, -110, 1},
		{"-40 dB gain, DC offset 100x the burst", 88.4, -40, 1, 0.1, 0, -108, 1},
		{"noise 6 dB over the burst, AC coupling", 300.2, -20, 1, 0, 1, -34, 1},
		{"no burst, noise only", 0, 0, 1, 0, 0, -60, 0},
	};
	int fails = 0;
	printf("%s self-test: burst %d frames at %.0f dBFS, lags %d..%d, found above PNR %.0f\n", VERSION, SIG_LEN,
	       20 * log10(SIG_AMP), -PRE, MAXLAG, PNR_FOUND);
	for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
		synth(sig, cap, c[i].d, c[i].g_db, c[i].sign, c[i].dc, c[i].hp, c[i].noise, c[i].sig);
		struct est e;
		double t0 = now();
		estimate(sig, SIG_LEN, cap, CAP_LEN, PRE, &e);
		double ms = (now() - t0) * 1e3;
		int ok;
		if (c[i].sig)
			ok = e.found && fabs(e.lag - c[i].d) <= 0.25 && e.sign == c[i].sign &&
			     (c[i].noise > -80 || fabs(e.gain_db - c[i].g_db) < 1.0);
		else
			ok = !e.found;
		fails += !ok;
		printf("  %-4s %-40s true %8.2f  est %8.2f  err %+6.3f  sign %+d  pnr %8.1f  ncc %.3f  gain %6.1f dB  %.0f ms\n",
		       ok ? "ok" : "FAIL", c[i].what, c[i].d, e.lag, c[i].sig ? e.lag - c[i].d : 0.0, e.sign, e.pnr,
		       e.ncc, e.gain_db, ms);
	}
	printf("RESULT self-test: %s (%d of %zu cases failed)\n", fails ? "FAILED" : "passed", fails,
	       sizeof c / sizeof c[0]);
	return fails ? 1 : 0;
}

#else /* the device tool */

#define OUT_CH 4
#define IN_CH 2
#define MAX_PERIOD 4096

static volatile sig_atomic_t g_stop;

static void on_stop(int sig)
{
	(void)sig;
	g_stop = 1;
}

static void on_alarm(int sig)
{
	static const char m[] = "kern-lat: time limit reached: the stream stalled or the run overran; exiting\n";
	(void)sig;
	if (write(2, m, sizeof m - 1) < 0)
		_exit(4);
	_exit(3);
}

static void install_signals(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_stop; /* no SA_RESTART: a blocked read or write returns EINTR */
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sa.sa_handler = on_alarm;
	sigaction(SIGALRM, &sa, NULL);
}

static double ms(double frames)
{
	return frames * 1000.0 / RATE;
}

/* ---- card lookup and hw_params, copied from spikes/tone/tone.c ---- */

static int card_index(const char *id)
{
	char path[96], target[64];
	snprintf(path, sizeof path, "/proc/asound/%s", id);
	ssize_t n = readlink(path, target, sizeof target - 1);
	if (n <= 0)
		return -1;
	target[n] = '\0';
	if (strncmp(target, "card", 4) != 0)
		return -1;
	return atoi(target + 4);
}

static struct snd_mask *pmask(struct snd_pcm_hw_params *p, int n)
{
	return &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];
}

static struct snd_interval *pint(struct snd_pcm_hw_params *p, int n)
{
	return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
}

static void hw_any(struct snd_pcm_hw_params *p)
{
	memset(p, 0, sizeof *p);
	for (int n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
		memset(pmask(p, n)->bits, 0xff, sizeof pmask(p, n)->bits);
	for (int n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++) {
		pint(p, n)->min = 0;
		pint(p, n)->max = UINT_MAX;
	}
	p->rmask = ~0u;
	p->info = ~0u;
}

static void mask_only(struct snd_pcm_hw_params *p, int n, unsigned bit)
{
	struct snd_mask *m = pmask(p, n);
	memset(m->bits, 0, sizeof m->bits);
	m->bits[bit >> 5] |= 1u << (bit & 31);
}

static void int_only(struct snd_pcm_hw_params *p, int n, unsigned v)
{
	struct snd_interval *i = pint(p, n);
	i->min = i->max = v;
	i->openmin = i->openmax = 0;
	i->integer = 1;
}

/* RW interleaved, S32_LE, 44100 Hz, ch channels; period and periods fixed unless 0. */
static void hw_base(struct snd_pcm_hw_params *p, unsigned ch, unsigned period, unsigned periods)
{
	hw_any(p);
	mask_only(p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	mask_only(p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S32_LE);
	mask_only(p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	int_only(p, SNDRV_PCM_HW_PARAM_RATE, RATE);
	int_only(p, SNDRV_PCM_HW_PARAM_CHANNELS, ch);
	if (period)
		int_only(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
	if (periods)
		int_only(p, SNDRV_PCM_HW_PARAM_PERIODS, periods);
}

static int pcm_open(int card, int capture, int flags)
{
	char path[64];
	snprintf(path, sizeof path, "/dev/snd/pcmC%dD0%c", card, capture ? 'c' : 'p');
	int fd = open(path, O_RDWR | O_CLOEXEC | flags);
	if (fd < 0)
		fprintf(stderr, "%s: %s\n", path, strerror(errno));
	return fd;
}

/* ---- the duplex pair ---- */

struct duplex {
	int pfd, cfd, linked;
	unsigned period, nper, pbuffer, cbuffer, pmsbits, cmsbits;
	int32_t pbuf[MAX_PERIOD * OUT_CH], cbuf[MAX_PERIOD * IN_CH];
};

static int set_params(int fd, unsigned ch, unsigned period, unsigned nper, unsigned *buffer, unsigned *msbits)
{
	struct snd_pcm_hw_params p;
	hw_base(&p, ch, period, nper);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &p) < 0)
		return -errno;
	*buffer = pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min;
	*msbits = p.msbits;
	struct snd_pcm_sw_params sw;
	memset(&sw, 0, sizeof sw);
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = period;
	sw.start_threshold = 0x7fffffff; /* never by itself: started explicitly, both at once */
	sw.stop_threshold = *buffer;     /* an empty playback or full capture buffer is an xrun */
	sw.proto = SNDRV_PCM_VERSION;
	if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0)
		return -errno;
	return 0;
}

static void duplex_close(struct duplex *d)
{
	if (d->pfd >= 0) {
		ioctl(d->pfd, SNDRV_PCM_IOCTL_DROP);
		if (d->linked)
			ioctl(d->pfd, SNDRV_PCM_IOCTL_UNLINK);
		close(d->pfd);
	}
	if (d->cfd >= 0) {
		ioctl(d->cfd, SNDRV_PCM_IOCTL_DROP);
		close(d->cfd);
	}
	d->pfd = d->cfd = -1;
	d->linked = 0;
}

/* Opens playback (4 ch) and capture (2 ch) at period x nper each and links them. Returns 0, or -errno with
 * what failed in why. */
static int duplex_open(struct duplex *d, int card, unsigned period, unsigned nper, char *why, size_t len)
{
	d->pfd = d->cfd = -1;
	d->linked = 0;
	d->period = period;
	d->nper = nper;
	if (period > MAX_PERIOD) {
		snprintf(why, len, "period over %d frames", MAX_PERIOD);
		return -EINVAL;
	}
	d->pfd = pcm_open(card, 0, 0);
	d->cfd = pcm_open(card, 1, 0);
	if (d->pfd < 0 || d->cfd < 0) {
		int e = errno;
		snprintf(why, len, "open: %s", strerror(e));
		duplex_close(d);
		return -e;
	}
	int e = set_params(d->pfd, OUT_CH, period, nper, &d->pbuffer, &d->pmsbits);
	if (e < 0) {
		snprintf(why, len, "playback hw/sw params: %s", strerror(-e));
		duplex_close(d);
		return e;
	}
	e = set_params(d->cfd, IN_CH, period, nper, &d->cbuffer, &d->cmsbits);
	if (e < 0) {
		snprintf(why, len, "capture hw/sw params: %s", strerror(-e));
		duplex_close(d);
		return e;
	}
	if (ioctl(d->cfd, SNDRV_PCM_IOCTL_LINK, d->pfd) == 0)
		d->linked = 1;
	else
		snprintf(why, len, "LINK: %s (running unlinked)", strerror(errno));
	return 0;
}

/* Prepare, fill the whole playback buffer with silence, start both. */
static int duplex_start(struct duplex *d)
{
	if (ioctl(d->pfd, SNDRV_PCM_IOCTL_PREPARE) < 0 || ioctl(d->cfd, SNDRV_PCM_IOCTL_PREPARE) < 0)
		return -errno;
	memset(d->pbuf, 0, sizeof d->pbuf);
	for (unsigned left = d->pbuffer; left > 0;) {
		unsigned k = left < d->period ? left : d->period;
		struct snd_xferi x = {.buf = d->pbuf, .frames = k};
		if (ioctl(d->pfd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) {
			if (errno == EINTR && !g_stop)
				continue;
			return -errno;
		}
		left -= x.result;
	}
	if (ioctl(d->pfd, SNDRV_PCM_IOCTL_START) < 0)
		return -errno;
	if (!d->linked && ioctl(d->cfd, SNDRV_PCM_IOCTL_START) < 0)
		return -errno;
	return 0;
}

static void duplex_stop(struct duplex *d)
{
	ioctl(d->pfd, SNDRV_PCM_IOCTL_DROP);
	ioctl(d->cfd, SNDRV_PCM_IOCTL_DROP);
}

/* One period into d->cbuf; 0, -EPIPE (xrun), -EINTR (stop requested) or another -errno. */
static int read_period(struct duplex *d)
{
	unsigned got = 0;
	while (got < d->period) {
		struct snd_xferi x = {.buf = d->cbuf + (size_t)got * IN_CH, .frames = d->period - got};
		if (ioctl(d->cfd, SNDRV_PCM_IOCTL_READI_FRAMES, &x) < 0) {
			if (errno == EINTR && !g_stop)
				continue;
			return -errno;
		}
		got += x.result;
	}
	return 0;
}

static int write_period(struct duplex *d)
{
	unsigned put = 0;
	while (put < d->period) {
		struct snd_xferi x = {.buf = d->pbuf + (size_t)put * OUT_CH, .frames = d->period - put};
		if (ioctl(d->pfd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) {
			if (errno == EINTR && !g_stop)
				continue;
			return -errno;
		}
		put += x.result;
	}
	return 0;
}

/* Playback: frames queued ahead of the hardware. Capture: frames ready to read. */
static long pcm_delay(int fd)
{
	snd_pcm_sframes_t v = 0;
	return ioctl(fd, SNDRV_PCM_IOCTL_DELAY, &v) < 0 ? LONG_MIN : (long)v;
}

/* ---- real-time setup, as kern-engine does it (02 §4) ---- */

static int rt_self(const char *who, int prio, int cpu)
{
	int ok = 1;
	struct sched_param sp = {.sched_priority = prio};
	int e = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
	if (e) {
		printf("%s: SCHED_FIFO %d refused: %s\n", who, prio, strerror(e));
		ok = 0;
	}
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	e = pthread_setaffinity_np(pthread_self(), sizeof set, &set);
	if (e) {
		printf("%s: pinning to core %d refused: %s\n", who, cpu, strerror(e));
		ok = 0;
	}
	if (ok)
		printf("%s: SCHED_FIFO %d, pinned to core %d\n", who, prio, cpu);
	return ok;
}

static int lock_memory(void)
{
	if (mlockall(MCL_CURRENT | MCL_FUTURE) < 0) {
		printf("mlockall: %s\n", strerror(errno));
		return 0;
	}
	printf("memory locked (mlockall current+future)\n");
	return 1;
}

/* ---- info ---- */

static const unsigned default_settings[][2] = {{128, 3}, {128, 2}, {64, 3}, {64, 2}, {32, 3}, {32, 2}};
#define NDEFAULT (sizeof default_settings / sizeof default_settings[0])

static int cmd_info(int card)
{
	for (int capture = 0; capture <= 1; capture++) {
		unsigned ch = capture ? IN_CH : OUT_CH;
		printf("%s pcmC%dD0%c, %u ch, S32_LE, %u Hz, RW interleaved:\n", capture ? "capture" : "playback", card,
		       capture ? 'c' : 'p', ch, RATE);
		int fd = pcm_open(card, capture, O_NONBLOCK);
		if (fd < 0)
			continue;
		struct snd_pcm_hw_params p;
		hw_base(&p, ch, 0, 0);
		if (ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p) < 0) {
			printf("  HW_REFINE: %s\n", strerror(errno));
			close(fd);
			continue;
		}
		printf("  period %u..%u frames, periods %u..%u, buffer %u..%u frames\n",
		       pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min, pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->max,
		       pint(&p, SNDRV_PCM_HW_PARAM_PERIODS)->min, pint(&p, SNDRV_PCM_HW_PARAM_PERIODS)->max,
		       pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min, pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->max);
		printf("  test settings:");
		for (size_t i = 0; i < NDEFAULT; i++) {
			struct snd_pcm_hw_params q;
			hw_base(&q, ch, default_settings[i][0], default_settings[i][1]);
			printf(" %ux%u %s", default_settings[i][0], default_settings[i][1],
			       ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &q) == 0 ? "yes" : "no");
		}
		printf("\n");
		close(fd);
	}
	char path[64];
	snprintf(path, sizeof path, "/dev/snd/controlC%d", card);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		struct snd_ctl_elem_list l;
		memset(&l, 0, sizeof l);
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) == 0)
			printf("ALSA controls on the card: %u (read only; this tool changes none)\n", l.count);
		close(fd);
	}
	printf("RESULT info: see above\n");
	return 0;
}

/* ---- one take: the burst on one output, both inputs captured around it ---- */

static float g_sig[SIG_LEN];
static float g_cap[IN_CH][CAP_LEN];

struct take {
	int ok, xrun, err;
	long app_min, app_max; /* playback index of a block minus capture index of the block it follows */
	struct est e[IN_CH];
};

static int run_take(struct duplex *d, int out, double warm_s, struct take *t)
{
	memset(t, 0, sizeof *t);
	memset(g_cap, 0, sizeof g_cap);
	t->app_min = LONG_MAX;
	t->app_max = LONG_MIN;
	const long P = d->period;
	long W = d->pbuffer, R = 0; /* frames written (silence prefill included) and read */
	const long w_sig = W + (long)ceil(warm_s * RATE / P) * P, base = w_sig - PRE, end = base + CAP_LEN;
	int e = duplex_start(d);
	if (e < 0) {
		t->err = e;
		return e;
	}
	while (R < end) {
		e = read_period(d);
		if (e < 0)
			break;
		for (long f = 0; f < P; f++) {
			long k = R + f - base;
			if (k >= 0 && k < CAP_LEN)
				for (int c = 0; c < IN_CH; c++)
					g_cap[c][k] = d->cbuf[f * IN_CH + c] / 2147483648.0f;
		}
		R += P;
		long app = W - (R - P);
		if (app < t->app_min)
			t->app_min = app;
		if (app > t->app_max)
			t->app_max = app;
		for (long f = 0; f < P; f++) {
			long k = W + f - w_sig;
			int32_t v = (k >= 0 && k < SIG_LEN) ? (int32_t)lrint(g_sig[k] * 2147483647.0) : 0;
			for (int c = 0; c < OUT_CH; c++)
				d->pbuf[f * OUT_CH + c] = c == out ? v : 0;
		}
		e = write_period(d);
		if (e < 0)
			break;
		W += P;
	}
	duplex_stop(d);
	if (e == -EPIPE) {
		t->xrun = 1;
		return 0;
	}
	if (e < 0) {
		t->err = e;
		return e;
	}
	for (int c = 0; c < IN_CH; c++)
		estimate(g_sig, SIG_LEN, g_cap[c], CAP_LEN, PRE, &t->e[c]);
	t->ok = 1;
	return 0;
}

/* Burst on each output in turn at 128 x 3 (MPC's playback setting). looped[o] = some input sees output o
 * above PNR_GUARD and GUARD_DB. Returns the loudest (output, input) pair above PNR_FOUND in *bo, *bi, or -1. */
static int scan(int card, int looped[OUT_CH], int *bo, int *bi, int verbose)
{
	struct duplex *d = calloc(1, sizeof *d);
	char why[96] = "";
	if (!d)
		return -1;
	int e = duplex_open(d, card, 128, 3, why, sizeof why);
	if (e < 0) {
		printf("scan: cannot open 128x3: %s\n", why);
		free(d);
		return -1;
	}
	if (why[0])
		printf("scan: %s\n", why);
	double best = -INFINITY;
	*bo = *bi = -1;
	for (int o = 0; o < OUT_CH; o++)
		looped[o] = 1; /* unknown counts as looped */
	for (int o = 0; o < OUT_CH && !g_stop; o++) {
		struct take t;
		int tries = 0;
		do
			run_take(d, o, o == 0 ? 1.5 : 0.4, &t);
		while (!t.ok && t.xrun && ++tries < 3 && !g_stop);
		if (!t.ok) {
			printf("  output %d: no valid take (%s)\n", o + 1, t.xrun ? "xruns" : strerror(-t.err));
			continue;
		}
		looped[o] = 0;
		for (int c = 0; c < IN_CH; c++) {
			struct est *x = &t.e[c];
			if (verbose)
				printf("  output %d -> input %d: %s, lag %8.2f frames, pnr %8.1f, ncc %.3f, gain %6.1f dB, "
				       "capture peak %6.1f dBFS%s%s\n",
				       o + 1, c + 1, x->found ? "FOUND    " : "not found", x->lag, x->pnr, x->ncc,
				       x->gain_db, x->peak_dbfs, x->found && x->sign < 0 ? ", inverted" : "",
				       x->peak_dbfs > -1.0 ? ", CLIPPING: turn the input gain or the volume knob down" : "");
			if (x->pnr >= PNR_GUARD && x->gain_db >= GUARD_DB)
				looped[o] = 1;
			if (x->found && x->gain_db > best) {
				best = x->gain_db;
				*bo = o;
				*bi = c;
			}
		}
	}
	duplex_close(d);
	free(d);
	return *bo;
}

/* ---- rt ---- */

static int cmp_double(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return x < y ? -1 : x > y;
}

struct rt_row {
	unsigned period, nper;
	int opened, takes, good, xruns, linked;
	long app;
	double lag_min, lag_med, lag_max, tot_min, tot_med, tot_max, gain;
	char note[96];
};

static int cmd_rt(int card, int argc, char **argv)
{
	int out = -1, in = -1, reps = 10;
	unsigned set[16][2], nset = 0;
	for (int i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "-o") && i + 1 < argc)
			out = atoi(argv[++i]) - 1;
		else if (!strcmp(argv[i], "-i") && i + 1 < argc)
			in = atoi(argv[++i]) - 1;
		else if (!strcmp(argv[i], "-r") && i + 1 < argc)
			reps = atoi(argv[++i]);
		else if (nset < 16 && sscanf(argv[i], "%ux%u", &set[nset][0], &set[nset][1]) == 2)
			nset++;
		else {
			fprintf(stderr, "rt: cannot read '%s' (expected -o OUT, -i IN, -r REPS or PxN such as 64x2)\n", argv[i]);
			return 2;
		}
	}
	if (out >= OUT_CH || in >= IN_CH || (out < 0) != (in < 0) || reps < 1 || reps > 100) {
		fprintf(stderr, "rt: -o 1..%d and -i 1..%d go together; -r 1..100\n", OUT_CH, IN_CH);
		return 2;
	}
	if (!nset)
		for (; nset < NDEFAULT; nset++)
			set[nset][0] = default_settings[nset][0], set[nset][1] = default_settings[nset][1];
	alarm((unsigned)(10 + (OUT_CH + nset * (reps + 1)) * 2.0 + 60));
	int rt = rt_self("rt", 80, 3) & lock_memory();
	make_signal(g_sig, SIG_LEN);

	printf("== scan: %.0f ms burst at -20 dBFS on each output in turn, 128x3\n", ms(SIG_LEN));
	int looped[OUT_CH], so, si;
	scan(card, looped, &so, &si, 1);
	if (g_stop)
		return 1;
	if (out < 0) {
		if (so < 0) {
			printf("RESULT rt: no output reaches an input: check the cable, the master volume knob and the input "
			       "gain knob\n");
			return 1;
		}
		out = so;
		in = si;
		printf("loop: output %d -> input %d (strongest in the scan)\n", out + 1, in + 1);
	} else {
		printf("loop: output %d -> input %d (given)\n", out + 1, in + 1);
	}

	static struct rt_row row[16];
	static struct duplex d;
	for (unsigned s = 0; s < nset && !g_stop; s++) {
		struct rt_row *r = &row[s];
		memset(r, 0, sizeof *r);
		r->period = set[s][0];
		r->nper = set[s][1];
		r->app = -1;
		printf("== %ux%u: buffer %u frames (%.2f ms), %d takes\n", r->period, r->nper, r->period * r->nper,
		       ms(r->period * r->nper), reps);
		int e = duplex_open(&d, card, r->period, r->nper, r->note, sizeof r->note);
		if (e < 0) {
			printf("  refused: %s\n", r->note);
			continue;
		}
		r->opened = 1;
		r->linked = d.linked;
		if (r->note[0])
			printf("  %s\n", r->note);
		double lag[100], tot[100], gsum = 0;
		long app_lo = LONG_MAX, app_hi = LONG_MIN;
		for (int k = 0; k < reps + 1 && !g_stop; k++) { /* take 0 settles the codec and is not counted */
			struct take t;
			if (run_take(&d, out, k == 0 ? 0.8 : 0.3, &t) < 0) {
				snprintf(r->note, sizeof r->note, "take failed: %s", strerror(-t.err));
				printf("  take %d: %s\n", k, r->note);
				break;
			}
			if (k == 0)
				continue;
			r->takes++;
			if (t.xrun) {
				r->xruns++;
				printf("  take %2d: xrun\n", k);
				continue;
			}
			struct est *x = &t.e[in];
			double total = t.app_min + x->lag;
			printf("  take %2d: buffer part %ld frames, remainder %8.2f frames, total %8.2f frames = %5.2f ms; "
			       "pnr %.0f, gain %.1f dB%s%s\n",
			       k, t.app_min, x->lag, total, ms(total), x->pnr, x->gain_db,
			       t.app_min != t.app_max ? ", buffer part varied" : "", x->found ? "" : ", NOT FOUND");
			if (!x->found)
				continue;
			lag[r->good] = x->lag;
			tot[r->good] = total;
			gsum += x->gain_db;
			r->good++;
			if (t.app_min < app_lo)
				app_lo = t.app_min;
			if (t.app_max > app_hi)
				app_hi = t.app_max;
		}
		duplex_close(&d);
		if (r->good) {
			qsort(lag, r->good, sizeof lag[0], cmp_double);
			qsort(tot, r->good, sizeof tot[0], cmp_double);
			r->lag_min = lag[0], r->lag_max = lag[r->good - 1], r->lag_med = lag[r->good / 2];
			r->tot_min = tot[0], r->tot_max = tot[r->good - 1], r->tot_med = tot[r->good / 2];
			if (r->good % 2 == 0) {
				r->lag_med = 0.5 * (lag[r->good / 2 - 1] + lag[r->good / 2]);
				r->tot_med = 0.5 * (tot[r->good / 2 - 1] + tot[r->good / 2]);
			}
			r->gain = gsum / r->good;
			r->app = app_lo == app_hi ? app_lo : -2;
		}
	}

	printf("RESULT rt: loop output %d -> input %d, %s, %s; frames at 44100 Hz; buffer part = playback queue at "
	       "wake-up + capture period = N x P\n",
	       out + 1, in + 1, rt ? "SCHED_FIFO 80 core 3 mlockall" : "NOT real-time (setup refused)",
	       "RW interleaved S32_LE");
	printf("RESULT setting  linked  takes  ok  xruns  buffer part      remainder min/med/max (ms)      "
	       "total min/med/max (ms)       target\n");
	for (unsigned s = 0; s < nset; s++) {
		struct rt_row *r = &row[s];
		if (!r->opened) {
			printf("RESULT %4ux%-2u  refused: %s\n", r->period, r->nper, r->note);
			continue;
		}
		if (!r->good) {
			printf("RESULT %4ux%-2u  %-6s  %5d  %2d  %5d  no valid take%s%s\n", r->period, r->nper,
			       r->linked ? "yes" : "NO", r->takes, r->good, r->xruns, r->note[0] ? ": " : "", r->note);
			continue;
		}
		const char *v = ms(r->tot_max) < 5.0 ? "under 5 ms" : ms(r->tot_max) < 8.0 ? "5-8 ms" : "over 8 ms";
		printf("RESULT %4ux%-2u  %-6s  %5d  %2d  %5d  %4ld (%5.2f ms)  %6.2f/%6.2f/%6.2f (%.3f/%.3f/%.3f)  "
		       "%6.1f/%6.1f/%6.1f (%.2f/%.2f/%.2f)  %s\n",
		       r->period, r->nper, r->linked ? "yes" : "NO", r->takes, r->good, r->xruns, r->app,
		       ms(r->app > 0 ? r->app : 0), r->lag_min, r->lag_med, r->lag_max, ms(r->lag_min), ms(r->lag_med),
		       ms(r->lag_max), r->tot_min, r->tot_med, r->tot_max, ms(r->tot_min), ms(r->tot_med),
		       ms(r->tot_max), v);
	}
	for (unsigned s = 0; s < nset; s++)
		if (row[s].good) {
			printf("RESULT remainder (converters, I2S, start skew; both directions together, A05): %.3f ms median "
			       "at %ux%u; A05 expects at most about 3 ms round trip: %s; loop gain %.1f dB\n",
			       ms(row[s].lag_med), row[s].period, row[s].nper, ms(row[s].lag_med) <= 3.0 ? "holds" : "EXCEEDED",
			       row[s].gain);
			break;
		}
	return 0;
}

/* ---- pass and soak ---- */

#define HBINS 5000 /* 10 us bins up to 50 ms */
#define FBINS 8193 /* frame bins 0..8192 */

struct hist {
	uint32_t n[HBINS + 1];
	uint64_t count;
	double max, min, sum;
};

static void hist_add(struct hist *h, double us)
{
	int b = (int)(us / 10.0);
	h->n[b < 0 ? 0 : b > HBINS ? HBINS : b]++;
	if (!h->count || us > h->max)
		h->max = us;
	if (!h->count || us < h->min)
		h->min = us;
	h->sum += us;
	h->count++;
}

static double hist_pct(const struct hist *h, double p) /* upper edge of the bin holding percentile p */
{
	uint64_t want = (uint64_t)ceil(p / 100.0 * h->count), acc = 0;
	for (int b = 0; b <= HBINS; b++) {
		acc += h->n[b];
		if (acc >= want && want)
			return b == HBINS ? h->max : (b + 1) * 10.0;
	}
	return h->max;
}

struct fhist {
	uint32_t n[FBINS];
	uint64_t count;
	long max, min;
};

static void frame_add(struct fhist *h, long v)
{
	h->n[v < 0 ? 0 : v >= FBINS ? FBINS - 1 : v]++;
	if (!h->count || v > h->max)
		h->max = v;
	if (!h->count || v < h->min)
		h->min = v;
	h->count++;
}

static long frame_pct(const struct fhist *h, double p)
{
	uint64_t want = (uint64_t)ceil(p / 100.0 * h->count), acc = 0;
	for (int b = 0; b < FBINS; b++) {
		acc += h->n[b];
		if (acc >= want && want)
			return b;
	}
	return h->max;
}

#define MAX_XRUN_LOG 32

struct pass {
	struct duplex d;
	double secs, work_frac, work_after; /* work_after: seconds before the work spin starts (KERN_LAT_WORK_AFTER) */
	int map[OUT_CH]; /* input index copied to each output, or -1 */
	int rt_ok;
	volatile int done, err;
	volatile uint64_t periods;
	volatile uint32_t xruns, drift_valid;
	volatile long drift_lo, drift_hi; /* capture hw position minus playback hw position, frames, relative to its
					   * value 1 s after each (re)start */
	double t_start, xrun_at[MAX_XRUN_LOG], xrun_last;
	struct hist interval, body;
	struct fhist backlog, queue;
};

static void *audio_thread(void *arg)
{
	struct pass *ps = arg;
	struct duplex *d = &ps->d;
	sigset_t all;
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, NULL); /* the main thread takes the signals */
	ps->rt_ok = rt_self("audio", 80, 3);
	const long P = d->period;
	const double period_s = (double)P / RATE;
	long W = 0, R = 0, drift0 = 0;
	double t_prev = 0, t_seg = 0;
	int have0 = 0;
	int restart = 1;
	ps->t_start = now();
	while (!g_stop && now() - ps->t_start < ps->secs) {
		if (restart) {
			int e = duplex_start(d);
			if (e < 0) {
				ps->err = e;
				break;
			}
			W = d->pbuffer;
			R = 0;
			t_prev = 0;
			t_seg = now();
			have0 = 0;
			restart = 0;
		}
		int e = read_period(d);
		double t = now();
		if (e == -EPIPE) {
			if (ps->xruns < MAX_XRUN_LOG)
				ps->xrun_at[ps->xruns] = t - ps->t_start;
			ps->xruns++;
			ps->xrun_last = now() - ps->t_start;
			restart = 1;
			continue;
		}
		if (e < 0) {
			if (e != -EINTR)
				ps->err = e;
			break;
		}
		R += P;
		long cd = pcm_delay(d->cfd), pd = pcm_delay(d->pfd);
		if (t_prev > 0)
			hist_add(&ps->interval, (t - t_prev) * 1e6);
		t_prev = t;
		if (cd != LONG_MIN)
			frame_add(&ps->backlog, cd);
		if (pd != LONG_MIN)
			frame_add(&ps->queue, pd);
		if (cd != LONG_MIN && pd != LONG_MIN && t - t_seg > 1.0) {
			long drift = (R + cd) - (W - pd);
			if (!have0) {
				drift0 = drift;
				have0 = 1;
			}
			drift -= drift0;
			if (!ps->drift_valid) {
				ps->drift_lo = ps->drift_hi = drift;
				ps->drift_valid = 1;
			}
			if (drift < ps->drift_lo)
				ps->drift_lo = drift;
			if (drift > ps->drift_hi)
				ps->drift_hi = drift;
		}
		for (long f = 0; f < P; f++)
			for (int c = 0; c < OUT_CH; c++)
				d->pbuf[f * OUT_CH + c] = ps->map[c] >= 0 ? d->cbuf[f * IN_CH + ps->map[c]] : 0;
		if (ps->work_frac > 0 && t - ps->t_start >= ps->work_after) {
			double until = t + ps->work_frac * period_s;
			while (now() < until)
				;
		}
		e = write_period(d);
		if (e == -EPIPE) {
			if (ps->xruns < MAX_XRUN_LOG)
				ps->xrun_at[ps->xruns] = now() - ps->t_start;
			ps->xruns++;
			ps->xrun_last = now() - ps->t_start;
			restart = 1;
			continue;
		}
		if (e < 0) {
			if (e != -EINTR)
				ps->err = e;
			break;
		}
		W += P;
		hist_add(&ps->body, (now() - t) * 1e6);
		ps->periods++;
	}
	duplex_stop(d);
	ps->done = 1;
	return NULL;
}

/* Synthetic load: busy on a 512 KiB buffer for duty x 1 ms, then sleeps to the next 1 ms. */
struct load {
	pthread_t th;
	int cpu, fifo_prio;
	double duty, busy, total;
	volatile int stop;
	float *buf;
};

#define LOAD_FLOATS (128 * 1024)

static void *load_thread(void *arg)
{
	struct load *l = arg;
	sigset_t all;
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, NULL);
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(l->cpu, &set);
	pthread_setaffinity_np(pthread_self(), sizeof set, &set);
	if (l->fifo_prio) {
		struct sched_param sp = {.sched_priority = l->fifo_prio};
		pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
	}
	struct timespec next;
	clock_gettime(CLOCK_MONOTONIC, &next);
	double t0 = now();
	size_t i = 0;
	float acc = 0;
	while (!l->stop) {
		double start = now(), until = start + l->duty * 1e-3;
		while (now() < until)
			for (int k = 0; k < 1024; k++, i = (i + 17) % LOAD_FLOATS) {
				acc = acc * 0.999f + l->buf[i];
				l->buf[i] = acc * 0.5f;
			}
		l->busy += now() - start;
		next.tv_nsec += 1000000;
		if (next.tv_nsec >= 1000000000) {
			next.tv_nsec -= 1000000000;
			next.tv_sec++;
		}
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
	}
	l->total = now() - t0;
	return NULL;
}

static long read_long(const char *path)
{
	FILE *f = fopen(path, "r");
	long v = LONG_MIN;
	if (f) {
		if (fscanf(f, "%ld", &v) != 1)
			v = LONG_MIN;
		fclose(f);
	}
	return v;
}

/* "cpu-thermal 41.2 gpu-thermal 38.9 | MHz 1800 1800 1800 1800"; tracks the highest temperature and the lowest
 * frequency seen. */
static void thermal_line(char *out, size_t len, double *tmax, long *fmin)
{
	size_t o = 0;
	out[0] = '\0';
	for (int z = 0; z < 16; z++) {
		char p[96], type[32] = "?";
		snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/temp", z);
		long t = read_long(p);
		if (t == LONG_MIN)
			break;
		snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", z);
		FILE *f = fopen(p, "r");
		if (f) {
			if (fscanf(f, "%31s", type) != 1)
				strcpy(type, "?");
			fclose(f);
		}
		if (t / 1000.0 > *tmax)
			*tmax = t / 1000.0;
		o += snprintf(out + o, o < len ? len - o : 0, "%s %.1f C  ", type, t / 1000.0);
	}
	o += snprintf(out + o, o < len ? len - o : 0, "| MHz");
	for (int c = 0; c < 8; c++) {
		char p[96];
		snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", c);
		long f = read_long(p);
		if (f == LONG_MIN)
			break;
		if (*fmin == 0 || f < *fmin)
			*fmin = f;
		o += snprintf(out + o, o < len ? len - o : 0, " %ld", f / 1000);
	}
}

static int cmd_pass(int card, int soak, int argc, char **argv)
{
	if (argc < 1) {
		fprintf(stderr, "usage: kern-lat %s SECS [PERIOD NPERIODS]%s\n", soak ? "soak" : "pass",
			soak ? " [LOADPCT] [WORKPCT]" : "");
		return 2;
	}
	double secs = atof(argv[0]);
	unsigned period = argc > 2 ? (unsigned)atoi(argv[1]) : 64, nper = argc > 2 ? (unsigned)atoi(argv[2]) : 2;
	double load = soak ? (argc > 3 ? atof(argv[3]) : 70.0) : 0, work = soak && argc > 4 ? atof(argv[4]) : 0;
	if (secs <= 0 || secs > 6 * 3600 || load < 0 || work < 0 || work > 95) {
		fprintf(stderr, "SECS 1..21600, WORKPCT 0..95\n");
		return 2;
	}
	if (load > 90) {
		printf("LOADPCT %.0f capped at 90: SCHED_FIFO busy loops near 100%% meet the RT throttle (950 ms of 1000)\n",
		       load);
		load = 90;
	}
	alarm((unsigned)secs + 90);
	int locked = lock_memory();
	make_signal(g_sig, SIG_LEN);

	/* Feedback guard: inputs go only to outputs that do not reach an input through the cable. */
	printf("== feedback guard: %.0f ms burst at -20 dBFS on each output in turn, 128x3\n", ms(SIG_LEN));
	int looped[OUT_CH], so, si;
	scan(card, looped, &so, &si, 1);
	if (g_stop)
		return 1;
	static struct pass ps;
	memset(&ps, 0, sizeof ps);
	for (int c = 0; c < OUT_CH; c++)
		ps.map[c] = -1;
	const char *route;
	if (!looped[2] && !looped[3]) {
		ps.map[2] = 0, ps.map[3] = 1;
		route = "input 1 -> output 3, input 2 -> output 4; outputs 1-2 silent";
	} else if (!looped[0] && !looped[1]) {
		ps.map[0] = 0, ps.map[1] = 1;
		route = "input 1 -> output 1, input 2 -> output 2 (3 or 4 reaches an input); outputs 3-4 silent";
	} else {
		route = "all outputs silent (outputs in both pairs reach an input; a copy would feed back)";
	}
	printf("route: %s\n", route);

	char why[96] = "";
	int e = duplex_open(&ps.d, card, period, nper, why, sizeof why);
	if (e < 0) {
		printf("RESULT %s %ux%u: refused: %s\n", soak ? "soak" : "pass", period, nper, why);
		return 1;
	}
	if (why[0])
		printf("%s\n", why);
	printf("== %s %ux%u: buffer %u frames (%.2f ms), round trip by the buffer N x P %.2f ms, %.0f s, playback "
	       "msbits %u, capture msbits %u\n",
	       soak ? "soak" : "pass", period, nper, ps.d.pbuffer, ms(ps.d.pbuffer), ms(period * nper), secs,
	       ps.d.pmsbits, ps.d.cmsbits);
	ps.secs = secs;
	ps.work_frac = work / 100.0;
	ps.work_after = getenv("KERN_LAT_WORK_AFTER") ? atof(getenv("KERN_LAT_WORK_AFTER")) : 0;
	if (ps.work_after > 0)
		printf("work spin starts after %.0f s (KERN_LAT_WORK_AFTER)\n", ps.work_after);

	static struct load ld[3];
	int nload = 0;
	if (soak && load > 0) {
		for (int c = 0; c < 3; c++) {
			ld[c].cpu = c;
			ld[c].fifo_prio = c == 0 ? 0 : 70; /* cores 1-2: render workers' class; core 0: system's */
			ld[c].duty = load / 100.0;
			ld[c].buf = calloc(LOAD_FLOATS, sizeof(float));
			if (!ld[c].buf || pthread_create(&ld[c].th, NULL, load_thread, &ld[c])) {
				free(ld[c].buf);
				ld[c].buf = NULL;
				printf("load thread on core %d: could not start\n", c);
				continue;
			}
			nload++;
		}
		printf("load: %d threads at %.0f%% duty of 1 ms on cores 0 (SCHED_OTHER), 1 and 2 (SCHED_FIFO 70); "
		       "512 KiB each; audio thread spins %.0f%% of each period\n",
		       nload, load, work);
	}

	pthread_t th;
	if (pthread_create(&th, NULL, audio_thread, &ps)) {
		printf("RESULT: cannot start the audio thread\n");
		duplex_close(&ps.d);
		return 1;
	}
	double tmax = -1e9;
	long fmin = 0;
	char therm[512];
	thermal_line(therm, sizeof therm, &tmax, &fmin);
	if (soak)
		printf("t=0 s: %s\n", therm);
	double t0 = now(), next = 10;
	while (!ps.done) {
		struct timespec ts = {0, 200000000};
		nanosleep(&ts, NULL);
		if (g_stop)
			break;
		double el = now() - t0;
		if (soak && fmod(el, 1.0) < 0.2)
			thermal_line(therm, sizeof therm, &tmax, &fmin);
		if (el >= next) {
			next += 10;
			printf("t=%.0f s: periods %llu, xruns %u, interval max %.0f us, backlog max %ld, playback queue min "
			       "%ld frames, drift %ld..%ld",
			       el, (unsigned long long)ps.periods, ps.xruns, ps.interval.max, ps.backlog.max, ps.queue.min,
			       ps.drift_lo, ps.drift_hi);
			if (soak) {
				thermal_line(therm, sizeof therm, &tmax, &fmin);
				printf(" | %s", therm);
			}
			printf("\n");
		}
	}
	/* A blocked read wakes on DROP from here. */
	struct timespec dl;
	clock_gettime(CLOCK_REALTIME, &dl);
	dl.tv_sec += 2;
	if (pthread_timedjoin_np(th, NULL, &dl)) {
		ioctl(ps.d.pfd, SNDRV_PCM_IOCTL_DROP);
		ioctl(ps.d.cfd, SNDRV_PCM_IOCTL_DROP);
		pthread_join(th, NULL);
	}
	double el = now() - ps.t_start;
	for (int c = 0; c < 3; c++)
		if (ld[c].buf) {
			ld[c].stop = 1;
			pthread_join(ld[c].th, NULL);
		}
	int was_linked = ps.d.linked; /* duplex_close clears it; the RESULT line reports the run */
	duplex_close(&ps.d);
	if (soak)
		thermal_line(therm, sizeof therm, &tmax, &fmin);

	const char *m = soak ? "soak" : "pass";
	const double nominal = period * 1e6 / RATE;
	printf("RESULT %s %ux%u: %.1f s%s, %llu periods, xruns %u, linked %s, %s, %s%s\n", m, period, nper, el,
	       g_stop ? " (stopped by signal)" : "", (unsigned long long)ps.periods, ps.xruns, was_linked ? "yes" : "NO",
	       ps.rt_ok ? "SCHED_FIFO 80 core 3" : "NOT real-time", locked ? "mlockall" : "NOT locked",
	       ps.err ? " - stream error" : "");
	if (ps.err)
		printf("RESULT %s error: %s\n", m, strerror(-ps.err));
	for (uint32_t i = 0; i < ps.xruns && i < MAX_XRUN_LOG; i++)
		printf("RESULT %s xrun %u at %.3f s\n", m, i + 1, ps.xrun_at[i]);
	if (ps.xruns)
		printf("RESULT %s last xrun at %.3f s\n", m, ps.xrun_last);
	if (ps.interval.count)
		printf("RESULT %s period interval us (nominal %.1f): min %.0f p50 %.0f p99 %.0f p99.9 %.0f p99.99 %.0f "
		       "max %.0f; mean %.2f\n",
		       m, nominal, ps.interval.min, hist_pct(&ps.interval, 50), hist_pct(&ps.interval, 99),
		       hist_pct(&ps.interval, 99.9), hist_pct(&ps.interval, 99.99), ps.interval.max,
		       ps.interval.sum / ps.interval.count);
	if (ps.backlog.count)
		printf("RESULT %s capture backlog at wake-up frames (0 = woken on time): p50 %ld p99 %ld p99.9 %ld max %ld\n",
		       m, frame_pct(&ps.backlog, 50), frame_pct(&ps.backlog, 99), frame_pct(&ps.backlog, 99.9), ps.backlog.max);
	if (ps.queue.count)
		printf("RESULT %s playback queue at wake-up frames (nominal %u; 0 = underrun): min %ld p0.1 %ld p1 %ld "
		       "p50 %ld\n",
		       m, period * (nper - 1), ps.queue.min, frame_pct(&ps.queue, 0.1), frame_pct(&ps.queue, 1), frame_pct(&ps.queue, 50));
	if (ps.body.count)
		printf("RESULT %s loop body us (wake-up to write done): p50 %.0f p99 %.0f p99.9 %.0f max %.0f\n", m,
		       hist_pct(&ps.body, 50), hist_pct(&ps.body, 99), hist_pct(&ps.body, 99.9), ps.body.max);
	if (ps.drift_valid)
		printf("RESULT %s drift (capture minus playback hardware position, from its value after 1 s): %ld..%ld "
		       "frames%s\n",
		       m, ps.drift_lo, ps.drift_hi, ps.xruns ? " (re-based after each xrun)" : "");
	for (int c = 0; c < 3; c++)
		if (ld[c].buf) {
			printf("RESULT soak load core %d: busy %.1f%% of %.0f s\n", ld[c].cpu,
			       ld[c].total > 0 ? 100.0 * ld[c].busy / ld[c].total : 0, ld[c].total);
			free(ld[c].buf);
		}
	if (soak)
		printf("RESULT soak thermal: highest %.1f C, lowest core frequency %ld MHz (1800 expected); end: %s\n", tmax,
		       fmin / 1000, therm);
	printf("RESULT %s verdict: %s\n", m, ps.err ? "stream error" : ps.xruns ? "XRUNS" : "no xruns");
	return ps.err || ps.xruns ? 1 : 0;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 2) {
		fprintf(stderr, "usage: kern-lat info | rt [-o OUT -i IN] [-r REPS] [PxN ...] | pass SECS [PERIOD NPERIODS]"
				" | soak SECS [PERIOD NPERIODS] [LOADPCT] [WORKPCT]\n");
		return 2;
	}
	const char *cmd = argv[1], *id = getenv("KERN_LAT_CARD") ? getenv("KERN_LAT_CARD") : "ADA2";
	int card = card_index(id);
	printf("%s; card '%s' is card %d\n", VERSION, id, card);
	if (card < 0) {
		fprintf(stderr, "no ALSA card with id '%s' (/proc/asound/%s)\n", id, id);
		return 2;
	}
	install_signals();
	if (!strcmp(cmd, "info"))
		return cmd_info(card);
	if (!strcmp(cmd, "rt"))
		return cmd_rt(card, argc - 2, argv + 2);
	if (!strcmp(cmd, "pass"))
		return cmd_pass(card, 0, argc - 2, argv + 2);
	if (!strcmp(cmd, "soak"))
		return cmd_pass(card, 1, argc - 2, argv + 2);
	fprintf(stderr, "unknown command '%s'\n", cmd);
	return 2;
}

#endif
