/*
 * SPIKE (M0b) - throwaway; answers A01, A03 and A32 in docs/concept/ASSUMPTIONS.md. Nothing in kern/ uses it.
 *
 * kern-tone: a test player and inspector for the Force's ALSA cards, written against the kernel's ALSA ioctl
 * interface (<sound/asound.h>), so it needs no libasound (the device has no aplay) and links statically.
 *
 *   kern-tone controls [CARD]        card info and every control with its current value (reads only)
 *   kern-tone info [CARD]            what the playback and capture PCMs accept: access, formats, channels,
 *                                    period and buffer ranges, and each common rate tried
 *   kern-tone play [CARD] [RATE]     sines at -18 dBFS: 2 s of 440 Hz on outputs 1-2, 2 s of 660 Hz on 3-4,
 *                                    1.5 s of 880 Hz on all; prints the granted setup, xruns and wall time
 *   kern-tone ident [CARD] [RATE]    for listening: output n beeps n times (660 Hz, -18 dBFS), then 2 s on all
 *                                    outputs; three rounds, about 44 s. Counting beeps tells which jack is which
 *   kern-tone capture [CARD] [RATE]  records 3 s; prints peak, RMS and exact-zero samples per input
 *
 * CARD is an ALSA card id (default ADA2), resolved through /proc/asound/<id>. RATE defaults to 44100.
 * play, capture and info open the PCM; while MPC runs they fail with EBUSY. Nothing is written to any file
 * and no control is changed.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <sound/asound.h>

#define VERSION "kern-tone spike 2"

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

/* ---- hw_params: the same "configuration space" scheme as the kernel's refine and tinyalsa ---- */

static struct snd_mask *pmask(struct snd_pcm_hw_params *p, int n)
{
	return &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];
}

static struct snd_interval *pint(struct snd_pcm_hw_params *p, int n)
{
	return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
}

/* Everything allowed; the kernel narrows it down. */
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

static int mask_has(struct snd_pcm_hw_params *p, int n, unsigned bit)
{
	return (pmask(p, n)->bits[bit >> 5] >> (bit & 31)) & 1;
}

static void int_only(struct snd_pcm_hw_params *p, int n, unsigned v)
{
	struct snd_interval *i = pint(p, n);
	i->min = i->max = v;
	i->openmin = i->openmax = 0;
	i->integer = 1;
}

static const char *access_name(unsigned a)
{
	static const char *n[] = {"MMAP_INTERLEAVED", "MMAP_NONINTERLEAVED", "MMAP_COMPLEX", "RW_INTERLEAVED",
				  "RW_NONINTERLEAVED"};
	return a < sizeof n / sizeof n[0] ? n[a] : "?";
}

static const char *format_name(unsigned f)
{
	static char buf[16];
	switch (f) {
	case 0: return "S8";
	case 1: return "U8";
	case 2: return "S16_LE";
	case 3: return "S16_BE";
	case 6: return "S24_LE";
	case 7: return "S24_BE";
	case 10: return "S32_LE";
	case 11: return "S32_BE";
	case 14: return "FLOAT_LE";
	case 16: return "FLOAT64_LE";
	case 32: return "S24_3LE";
	case 34: return "U24_3LE";
	default:
		snprintf(buf, sizeof buf, "fmt%u", f);
		return buf;
	}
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

static void on_alarm(int sig)
{
	static const char m[] = "kern-tone: no progress within the time limit: the stream stalled\n";
	(void)sig;
	if (write(2, m, sizeof m - 1) < 0)
		_exit(4);
	_exit(3);
}

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

/* ---- info ---- */

static void print_interval(const char *name, struct snd_interval *i)
{
	printf("  %-12s %u..%u\n", name, i->min, i->max);
}

static int cmd_info(int card)
{
	static const unsigned rates[] = {8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000};
	for (int capture = 0; capture <= 1; capture++) {
		printf("%s, pcmC%dD0%c:\n", capture ? "capture" : "playback", card, capture ? 'c' : 'p');
		int fd = pcm_open(card, capture, O_NONBLOCK);
		if (fd < 0)
			continue;
		struct snd_pcm_info pi;
		memset(&pi, 0, sizeof pi);
		if (ioctl(fd, SNDRV_PCM_IOCTL_INFO, &pi) == 0)
			printf("  id '%s', name '%s', subdevices %u\n", (char *)pi.id, (char *)pi.name, pi.subdevices_count);
		struct snd_pcm_hw_params p;
		hw_any(&p);
		if (ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p) < 0) {
			printf("  HW_REFINE: %s\n", strerror(errno));
			close(fd);
			continue;
		}
		printf("  access      ");
		for (unsigned a = 0; a <= 4; a++)
			if (mask_has(&p, SNDRV_PCM_HW_PARAM_ACCESS, a))
				printf(" %s", access_name(a));
		printf("\n  formats     ");
		for (unsigned f = 0; f <= (unsigned)SNDRV_PCM_FORMAT_LAST; f++)
			if (mask_has(&p, SNDRV_PCM_HW_PARAM_FORMAT, f))
				printf(" %s", format_name(f));
		printf("\n");
		print_interval("channels", pint(&p, SNDRV_PCM_HW_PARAM_CHANNELS));
		print_interval("rate", pint(&p, SNDRV_PCM_HW_PARAM_RATE));
		print_interval("sample bits", pint(&p, SNDRV_PCM_HW_PARAM_SAMPLE_BITS));
		print_interval("period size", pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE));
		print_interval("periods", pint(&p, SNDRV_PCM_HW_PARAM_PERIODS));
		print_interval("buffer size", pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE));
		printf("  rates tried:");
		for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
			struct snd_pcm_hw_params q;
			hw_any(&q);
			int_only(&q, SNDRV_PCM_HW_PARAM_RATE, rates[i]);
			printf(" %u %s", rates[i], ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &q) == 0 ? "yes" : "no");
			printf(i + 1 < sizeof rates / sizeof rates[0] ? "," : "\n");
		}
		close(fd);
	}
	return 0;
}

/* ---- setup shared by play and capture ---- */

struct setup {
	unsigned rate, channels, period, buffer, msbits;
};

static int try_params(int fd, unsigned rate, unsigned ch, unsigned period, unsigned periods, struct setup *s)
{
	struct snd_pcm_hw_params p;
	hw_any(&p);
	mask_only(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	mask_only(&p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S32_LE);
	mask_only(&p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	int_only(&p, SNDRV_PCM_HW_PARAM_RATE, rate);
	int_only(&p, SNDRV_PCM_HW_PARAM_CHANNELS, ch);
	int_only(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
	int_only(&p, SNDRV_PCM_HW_PARAM_PERIODS, periods);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &p) < 0)
		return -errno;
	s->rate = pint(&p, SNDRV_PCM_HW_PARAM_RATE)->min;
	s->channels = pint(&p, SNDRV_PCM_HW_PARAM_CHANNELS)->min;
	s->period = pint(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min;
	s->buffer = pint(&p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min;
	s->msbits = p.msbits;
	return 0;
}

/* S32_LE, read/write interleaved, the given rate; MPC's channel count (4 out, 2 in) when the device allows it.
 * Period 1024 x 4 first (latency does not matter here), then MPC's own 128 x 3 (out) or 128 x 2 (in). */
static int pcm_setup(int fd, int capture, unsigned rate, struct setup *s)
{
	struct snd_pcm_hw_params p;
	hw_any(&p);
	mask_only(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	mask_only(&p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S32_LE);
	int_only(&p, SNDRV_PCM_HW_PARAM_RATE, rate);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p) < 0) {
		fprintf(stderr, "%u Hz, S32_LE, read/write interleaved: not accepted (%s)\n", rate, strerror(errno));
		return -1;
	}
	struct snd_interval *c = pint(&p, SNDRV_PCM_HW_PARAM_CHANNELS);
	unsigned want = capture ? 2 : 4;
	unsigned ch = (want >= c->min && want <= c->max) ? want : c->max;
	int e = try_params(fd, rate, ch, 1024, 4, s);
	if (e < 0) {
		fprintf(stderr, "period 1024 x 4 refused (%s); trying MPC's setup\n", strerror(-e));
		e = try_params(fd, rate, ch, 128, capture ? 2 : 3, s);
	}
	if (e < 0) {
		fprintf(stderr, "HW_PARAMS: %s\n", strerror(-e));
		return -1;
	}
	struct snd_pcm_sw_params sw;
	memset(&sw, 0, sizeof sw);
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = s->period;
	sw.start_threshold = capture ? 1 : s->buffer;
	sw.stop_threshold = s->buffer;
	sw.proto = SNDRV_PCM_VERSION;
	if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0) {
		fprintf(stderr, "SW_PARAMS: %s\n", strerror(errno));
		return -1;
	}
	if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) {
		fprintf(stderr, "PREPARE: %s\n", strerror(errno));
		return -1;
	}
	return 0;
}

/* ---- play ---- */

static int write_frames(int fd, const int32_t *buf, unsigned frames, unsigned ch, unsigned *xruns)
{
	while (frames > 0) {
		struct snd_xferi x = {.buf = (void *)buf, .frames = frames};
		if (ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EPIPE) {
				(*xruns)++;
				if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
					return -1;
				continue;
			}
			fprintf(stderr, "WRITEI: %s\n", strerror(errno));
			return -1;
		}
		frames -= x.result;
		buf += (size_t)x.result * ch;
	}
	return 0;
}

struct segment {
	double secs, freq;
	unsigned chmask;
	const char *what; /* printed when the segment starts; NULL prints nothing */
};

static int play_segments(int card, unsigned rate, const struct segment *seg, size_t nseg);

static int cmd_play(int card, unsigned rate)
{
	static const struct segment seg[] = {
		{2.0, 440.0, 0x3, "440 Hz on outputs 1-2"},
		{0.5, 0.0, 0x0, "silence"},
		{2.0, 660.0, 0xc, "660 Hz on outputs 3-4"},
		{0.5, 0.0, 0x0, "silence"},
		{1.5, 880.0, ~0u, "880 Hz on all outputs"},
	};
	return play_segments(card, rate, seg, sizeof seg / sizeof seg[0]);
}

/* Output c (1-based) beeps c times: 0.4 s beeps 0.3 s apart, 1.2 s of silence before the next output; then 2 s on
 * all outputs and 2 s of silence. Three rounds, so a listener who misses the start still hears a whole round. */
static int cmd_ident(int card, unsigned rate)
{
	enum { ROUNDS = 3, OUTS = 4 };
	static struct segment seg[ROUNDS * (2 * (OUTS * (OUTS + 1) / 2) + 2)];
	static char label[ROUNDS][OUTS + 1][48];
	size_t n = 0;
	for (int r = 0; r < ROUNDS; r++) {
		for (unsigned c = 0; c < OUTS; c++) {
			snprintf(label[r][c], sizeof label[r][c], "round %d: output %u, %u beep%s", r + 1, c + 1, c + 1,
				 c ? "s" : "");
			for (unsigned b = 0; b <= c; b++) {
				seg[n++] = (struct segment){0.4, 660.0, 1u << c, b == 0 ? label[r][c] : NULL};
				seg[n++] = (struct segment){b == c ? 1.2 : 0.3, 0.0, 0, NULL};
			}
		}
		snprintf(label[r][OUTS], sizeof label[r][OUTS], "round %d: all outputs, 2 s", r + 1);
		seg[n++] = (struct segment){2.0, 660.0, ~0u, label[r][OUTS]};
		seg[n++] = (struct segment){2.0, 0.0, 0, NULL};
	}
	return play_segments(card, rate, seg, n);
}

static int play_segments(int card, unsigned rate, const struct segment *seg, size_t nseg)
{
	int fd = pcm_open(card, 0, 0);
	if (fd < 0)
		return 1;
	struct setup s;
	if (pcm_setup(fd, 0, rate, &s) < 0)
		return 1;
	printf("playback: %u Hz, %u channels, S32_LE, period %u, buffer %u frames, msbits %u\n", s.rate, s.channels,
	       s.period, s.buffer, s.msbits);
	int32_t *buf = malloc((size_t)s.period * s.channels * sizeof *buf);
	if (!buf)
		return 1;
	const double amp = pow(10.0, -18.0 / 20.0) * 2147483647.0;
	double total = 0;
	for (size_t i = 0; i < nseg; i++)
		total += seg[i].secs;
	signal(SIGALRM, on_alarm);
	alarm((unsigned)total + 5);
	unsigned xruns = 0;
	double t0 = now();
	for (size_t i = 0; i < nseg; i++) {
		if (seg[i].what)
			printf("  %.2f s: %s\n", now() - t0, seg[i].what);
		const unsigned n = (unsigned)(seg[i].secs * s.rate + 0.5), fade = s.rate / 100;
		const double dph = 2.0 * M_PI * seg[i].freq / s.rate;
		double ph = 0;
		for (unsigned done = 0; done < n;) {
			unsigned k = n - done < s.period ? n - done : s.period;
			for (unsigned f = 0; f < k; f++) {
				unsigned pos = done + f, left = n - pos;
				double g = 1.0; /* raised-cosine fades against clicks */
				if (pos < fade)
					g = 0.5 - 0.5 * cos(M_PI * pos / fade);
				else if (left <= fade)
					g = 0.5 - 0.5 * cos(M_PI * (left - 1) / fade);
				int32_t v = (int32_t)(amp * g * sin(ph));
				ph += dph;
				if (ph > 2.0 * M_PI)
					ph -= 2.0 * M_PI;
				for (unsigned c = 0; c < s.channels; c++)
					buf[(size_t)f * s.channels + c] = (c < 32 && ((seg[i].chmask >> c) & 1)) ? v : 0;
			}
			if (write_frames(fd, buf, k, s.channels, &xruns) < 0)
				return 1;
			done += k;
		}
	}
	if (ioctl(fd, SNDRV_PCM_IOCTL_DRAIN) < 0)
		fprintf(stderr, "DRAIN: %s\n", strerror(errno));
	double el = now() - t0;
	alarm(0);
	printf("played %.2f s of audio in %.2f s (ratio %.3f), %u xruns\n", total, el, el / total, xruns);
	free(buf);
	close(fd);
	return 0;
}

/* ---- capture ---- */

static double dbfs(double x)
{
	return x > 0 ? 20.0 * log10(x) : -INFINITY;
}

static int cmd_capture(int card, unsigned rate)
{
	int fd = pcm_open(card, 1, 0);
	if (fd < 0)
		return 1;
	struct setup s;
	if (pcm_setup(fd, 1, rate, &s) < 0)
		return 1;
	printf("capture: %u Hz, %u channels, S32_LE, period %u, buffer %u frames, msbits %u; recording 3 s\n", s.rate,
	       s.channels, s.period, s.buffer, s.msbits);
	if (s.channels > 16)
		s.channels = 16; /* the statistics below hold 16 */
	int32_t *buf = malloc((size_t)s.period * s.channels * sizeof *buf);
	if (!buf)
		return 1;
	double sumsq[16] = {0};
	int64_t peak[16] = {0};
	int32_t lo[16], hi[16];
	unsigned long zeros[16] = {0};
	for (unsigned c = 0; c < 16; c++)
		lo[c] = INT32_MAX, hi[c] = INT32_MIN;
	const unsigned total = 3 * s.rate;
	unsigned got = 0, xruns = 0;
	signal(SIGALRM, on_alarm);
	alarm(3 + 5);
	while (got < total) {
		struct snd_xferi x = {.buf = buf, .frames = total - got < s.period ? total - got : s.period};
		if (ioctl(fd, SNDRV_PCM_IOCTL_READI_FRAMES, &x) < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EPIPE) {
				xruns++;
				if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
					return 1;
				continue;
			}
			fprintf(stderr, "READI: %s\n", strerror(errno));
			return 1;
		}
		for (long f = 0; f < x.result; f++)
			for (unsigned c = 0; c < s.channels; c++) {
				int32_t v = buf[(size_t)f * s.channels + c];
				int64_t a = v < 0 ? -(int64_t)v : v;
				if (a > peak[c])
					peak[c] = a;
				if (v < lo[c])
					lo[c] = v;
				if (v > hi[c])
					hi[c] = v;
				sumsq[c] += (double)v * v;
				if (v == 0)
					zeros[c]++;
			}
		got += x.result;
	}
	alarm(0);
	for (unsigned c = 0; c < s.channels; c++)
		printf("  input %u: peak %.1f dBFS, RMS %.1f dBFS, exact zeros %lu of %u, raw %d..%d\n", c + 1,
		       dbfs(peak[c] / 2147483648.0), dbfs(sqrt(sumsq[c] / got) / 2147483648.0), zeros[c], got, lo[c],
		       hi[c]);
	printf("%u xruns\n", xruns);
	free(buf);
	close(fd);
	return 0;
}

/* ---- controls (reads only) ---- */

static const char *iface_name(unsigned i)
{
	static const char *n[] = {"card", "hwdep", "mixer", "pcm", "rawmidi", "timer", "seq"};
	return i < sizeof n / sizeof n[0] ? n[i] : "?";
}

static const char *type_name(unsigned t)
{
	static const char *n[] = {"none", "bool", "int", "enum", "bytes", "iec958", "int64"};
	return t < sizeof n / sizeof n[0] ? n[t] : "?";
}

static void enum_item(int fd, const struct snd_ctl_elem_info *info, unsigned item, char *out, size_t len)
{
	struct snd_ctl_elem_info e;
	memset(&e, 0, sizeof e);
	e.id = info->id;
	e.value.enumerated.item = item;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &e) == 0)
		snprintf(out, len, "%s", e.value.enumerated.name);
	else
		snprintf(out, len, "#%u", item);
}

static int cmd_controls(int card)
{
	char path[64], name[64];
	snprintf(path, sizeof path, "/dev/snd/controlC%d", card);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "%s: %s\n", path, strerror(errno));
		return 1;
	}
	struct snd_ctl_card_info ci;
	memset(&ci, 0, sizeof ci);
	if (ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci) == 0)
		printf("card %d: id '%s', driver '%s', name '%s', longname '%s', mixer '%s', components '%s'\n", ci.card,
		       (char *)ci.id, (char *)ci.driver, (char *)ci.name, (char *)ci.longname, (char *)ci.mixername,
		       (char *)ci.components);
	struct snd_ctl_elem_list l;
	memset(&l, 0, sizeof l);
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) < 0) {
		fprintf(stderr, "ELEM_LIST: %s\n", strerror(errno));
		return 1;
	}
	struct snd_ctl_elem_id *ids = calloc(l.count ? l.count : 1, sizeof *ids);
	if (!ids)
		return 1;
	l.space = l.count;
	l.pids = ids;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) < 0) {
		fprintf(stderr, "ELEM_LIST: %s\n", strerror(errno));
		return 1;
	}
	printf("%u controls\n", l.used);
	for (unsigned i = 0; i < l.used; i++) {
		struct snd_ctl_elem_info info;
		memset(&info, 0, sizeof info);
		info.id = ids[i];
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0) {
			printf("  %3u ELEM_INFO: %s\n", ids[i].numid, strerror(errno));
			continue;
		}
		printf("  %3u %-5s '%s'", info.id.numid, iface_name(info.id.iface), (char *)info.id.name);
		if (info.id.index)
			printf("[%u]", info.id.index);
		if (info.id.device || info.id.subdevice)
			printf(" dev %u.%u", info.id.device, info.id.subdevice);
		printf(" %s x%u %c%c%s", type_name(info.type), info.count,
		       info.access & SNDRV_CTL_ELEM_ACCESS_READ ? 'r' : '-',
		       info.access & SNDRV_CTL_ELEM_ACCESS_WRITE ? 'w' : '-',
		       info.access & SNDRV_CTL_ELEM_ACCESS_INACTIVE ? " inactive" : "");
		if (info.type == SNDRV_CTL_ELEM_TYPE_INTEGER)
			printf(" %ld..%ld/%ld", info.value.integer.min, info.value.integer.max, info.value.integer.step);
		if (info.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
			unsigned items = info.value.enumerated.items;
			printf(" {");
			for (unsigned k = 0; k < items && k < 16; k++) {
				enum_item(fd, &info, k, name, sizeof name);
				printf("%s%s", k ? "|" : "", name);
			}
			printf("%s}", items > 16 ? "|..." : "");
		}
		if ((info.access & SNDRV_CTL_ELEM_ACCESS_READ) && info.type != SNDRV_CTL_ELEM_TYPE_IEC958) {
			struct snd_ctl_elem_value v;
			memset(&v, 0, sizeof v);
			v.id = info.id;
			if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &v) == 0) {
				unsigned n = info.count > 16 ? 16 : info.count;
				printf(" =");
				for (unsigned j = 0; j < n; j++) {
					switch (info.type) {
					case SNDRV_CTL_ELEM_TYPE_BOOLEAN:
					case SNDRV_CTL_ELEM_TYPE_INTEGER:
						printf(" %ld", v.value.integer.value[j]);
						break;
					case SNDRV_CTL_ELEM_TYPE_INTEGER64:
						printf(" %lld", (long long)v.value.integer64.value[j]);
						break;
					case SNDRV_CTL_ELEM_TYPE_ENUMERATED:
						enum_item(fd, &info, v.value.enumerated.item[j], name, sizeof name);
						printf(" %s", name);
						break;
					case SNDRV_CTL_ELEM_TYPE_BYTES:
						printf(" %02x", v.value.bytes.data[j]);
						break;
					default:
						break;
					}
				}
				if (info.count > n)
					printf(" ...");
			} else {
				printf(" (read: %s)", strerror(errno));
			}
		}
		printf("\n");
	}
	free(ids);
	close(fd);
	return 0;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 2) {
		fprintf(stderr, "usage: kern-tone controls|info|play|ident|capture [CARD] [RATE]\n");
		return 2;
	}
	const char *cmd = argv[1], *id = argc > 2 ? argv[2] : "ADA2";
	unsigned rate = argc > 3 ? (unsigned)strtoul(argv[3], NULL, 10) : 44100;
	int card = card_index(id);
	printf("%s; card '%s' is card %d\n", VERSION, id, card);
	if (card < 0) {
		fprintf(stderr, "no ALSA card with id '%s' (/proc/asound/%s)\n", id, id);
		return 2;
	}
	if (!strcmp(cmd, "controls"))
		return cmd_controls(card);
	if (!strcmp(cmd, "info"))
		return cmd_info(card);
	if (!strcmp(cmd, "play"))
		return cmd_play(card, rate);
	if (!strcmp(cmd, "ident"))
		return cmd_ident(card, rate);
	if (!strcmp(cmd, "capture"))
		return cmd_capture(card, rate);
	fprintf(stderr, "unknown command '%s'\n", cmd);
	return 2;
}
