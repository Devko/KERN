/*
 * SPIKE (M1) - throwaway; answers A07-A13, A44 and part of A47 in docs/concept/ASSUMPTIONS.md. Nothing in kern/
 * uses it.
 *
 * kern-surf: talks to the Force's surface MCU through the kernel's rawmidi interface (<sound/asound.h>), so it
 * needs no libasound and links statically, like spikes/tone.
 *
 *   kern-surf info [CARD]          rawmidi devices and subdevices with names and how many are free (reads only;
 *                                  safe while MPC runs)
 *   kern-surf dump SECS [CARD]     opens the three surface ports and prints every incoming message with a time
 *                                  stamp for SECS seconds. Sends nothing
 *   kern-surf run [CARD]           the M1 session: guided input phases (sends nothing), then the identity request,
 *                                  on Public and Private, then the output tests (pad colours single and batch, "clear", button LEDs,
 *                                  OLEDs, a 60 Hz repaint flood). About 9 minutes. Prompts go to stdout
 *   kern-surf resume [CARD]        `run` from the named buttons onwards (named buttons, other buttons, Q-Links,
 *                                  jog, crossfader, volume, identity request, output tests), for a second session
 *                                  after the pads and button rows are mapped
 *   kern-surf out [CARD]           only the output tests (about 1 minute)
 *   kern-surf load [CARD]          A47: does full OLED and pad traffic delay input? Six phases of 18 s while the
 *                                  owner drums: none, pads 60 Hz, plus 8 full-area OLED frames at 10, 30, 60 Hz,
 *                                  none; write blocking and input arrival per phase (about 2.3 minutes)
 *   kern-surf check11 [CARD]       the bit-stream OLED encoder: one shape in four bit-order variants, then test
 *                                  shapes; held 3 minutes for photos (full-area frames only)
 *   kern-surf check10 [CARD]       eight full-area OLED test patterns held 3 minutes for photos (raw packed bytes
 *                                  on Q-Links 1-7, the pixel encoder's border and diagonal on Q-Link 8)
 *   kern-surf check9 [CARD]        after a power cycle: full-area white OLEDs on Public after the early clear;
 *                                  then check 1's page-layout shapes, full area only; nothing partial
 *   kern-surf check8 [CARD]        replays `check` (which lit the OLEDs) without waiting for answers, then asks
 *                                  whether white OLEDs show, on Private, then on Public
 *   kern-surf check7 [CARD]        OLEDs white at 60 s, after a Q-Link touch, at 180 s and 240 s (about 4.5 min)
 *   kern-surf check6 [CARD]        does output stay lit when sent once, when refreshed every 500 ms, or with
 *                                  other traffic only?
 *   kern-surf check5 [CARD]        does a Q-Link touch or a button press wake the OLEDs?
 *   kern-surf check4 [CARD]        what the OLEDs need: all white at once, repainted at 10 Hz, after a wait,
 *                                  after the LED sweep, after a 64 message; a yes/no question after each
 *   kern-surf check3 [CARD]        the check2 OLED shapes again, on Public, with an all-white control screen
 *   kern-surf check2 [CARD]        OLED page layout and bit order, whether a Q-Link's absolute value can be set
 *                                  by sending its CC, and a 60 Hz full repaint with the multi-entry 65 message
 *   kern-surf check [CARD]         the follow-up: does output need the identity request, LED values, batch pad
 *                                  message candidates, seven button labels, Q-Links 2-8, OLED shapes. Yes/no
 *                                  questions are answered on the pads: top-left = yes, top-right = no
 *
 * CARD is an ALSA card id (default Force), resolved through /proc/asound/<id>. All ports must be free: while MPC
 * runs, opening fails with EBUSY. Nothing is written to any file; everything goes to stdout.
 *
 * Only messages MPC itself sends to the surface are sent ([V:S4] as summarized in 01 §5), plus the MIDI
 * Universal Identity Request. Nothing else is tried.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <sound/asound.h>

#define VERSION "kern-surf spike 16"
#define NPORT 3
static const char *port_name[NPORT] = { "Public", "Private", "MIDIPort" };
enum { P_PUB = 0, P_PRIV = 1 };

static int fd[NPORT] = { -1, -1, -1 };
static struct timespec t0;

static double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)(t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9;
}

static int card_index(const char *id)
{
	char path[96], target[64];
	snprintf(path, sizeof path, "/proc/asound/%s", id);
	ssize_t n = readlink(path, target, sizeof target - 1);
	if (n <= 0 || (target[n] = '\0', strncmp(target, "card", 4) != 0))
		return -1;
	return atoi(target + 4);
}

/* ---- what the current phase has seen, in first-seen order: this is what turns presses into a map ---- */

#define MAXSEEN 160
struct seen { unsigned key; int count, vmin, vmax; };
static struct seen seen[MAXSEEN];
static int nseen;
static long noff;                                     /* note-offs so far: a release ends a button slot */
static int last_pad = -1;                             /* last pad Note On (channel 10): answers in `check` */
static int last_ch1_note = -1;                        /* last Note On on channel 1: Q-Link touch, buttons */
static int last_cc = -1, last_cc_val = -1;            /* last CC on channel 1: Q-Link check in `check2` */
static const char *label = "-";

static void seen_reset(const char *l) { label = l; nseen = 0; }

static void seen_add(unsigned key, int value)
{
	for (int i = 0; i < nseen; i++)
		if (seen[i].key == key) {
			seen[i].count++;
			if (value < seen[i].vmin) seen[i].vmin = value;
			if (value > seen[i].vmax) seen[i].vmax = value;
			return;
		}
	if (nseen < MAXSEEN)
		seen[nseen++] = (struct seen){ key, 1, value, value };
}

/* key: port(8) | status high nibble(4) | channel(4) | number(8) */
static void seen_print(void)
{
	static const char *kind[16] = { [8] = "off", [9] = "note", [10] = "polyAT", [11] = "cc",
		[12] = "pc", [13] = "chanAT", [14] = "bend", [15] = "sys/rt" };
	printf("   summary %s:", label);
	if (!nseen)
		printf(" nothing");
	for (int i = 0; i < nseen; i++) {
		unsigned k = seen[i].key;
		printf("%s %s %s ch%u 0x%02X x%d", i ? "," : "", port_name[k >> 16], kind[(k >> 12) & 15],
		       ((k >> 8) & 15) + 1, k & 255, seen[i].count);
		if (seen[i].vmin != seen[i].vmax)
			printf(" v%d-%d", seen[i].vmin, seen[i].vmax);
		else
			printf(" v%d", seen[i].vmin);
	}
	printf("\n");
	fflush(stdout);
}

/* ---- input: a small MIDI parser per port (running status, sysex) ---- */

struct parser { unsigned char st, msg[3]; int n, need; unsigned char sx[1024]; int sxn, insx; };
static struct parser ps[NPORT];

static int data_len(unsigned char st)
{
	switch (st & 0xF0) {
	case 0xC0: case 0xD0: return 1;
	case 0xF0: return st == 0xF1 || st == 0xF3 ? 1 : st == 0xF2 ? 2 : 0;
	default: return 2;
	}
}

static void print_bytes(const unsigned char *b, int n)
{
	for (int i = 0; i < n; i++)
		printf(" %02X", b[i]);
}

static void on_sysex(int p, const unsigned char *b, int n)
{
	printf("%9.3f %-8s [%s] sysex %d bytes:", now_s(), port_name[p], label, n);
	/* An identity reply (F0 7E dd 06 02 ...) may carry a serial number after its 15 standard bytes. */
	int show = n;
	if (n > 15 && b[1] == 0x7E && b[3] == 0x06 && b[4] == 0x02)
		show = 14;
	else if (n > 48)
		show = 16;
	print_bytes(b, show);
	if (show < n)
		printf(" ... <%d bytes not printed>%s", n - show - 1, b[n - 1] == 0xF7 ? " F7" : "");
	printf("\n");
	seen_add((unsigned)p << 16 | 0xF000 | b[1], n);
}

static int quiet;                                     /* `load`: no line per message (printing would load the loop) */
static double rx_t;                                   /* when the read() that delivered the current message returned */
static void (*rx_hook)(int p, unsigned hi, unsigned ch, const unsigned char *m);   /* `load`: input statistics */

static void on_msg(int p, const unsigned char *m, int n)
{
	unsigned char hi = m[0] & 0xF0, ch = m[0] & 15;
	if (hi == 0x90 && m[2] == 0)
		hi = 0x80;
	if (!quiet) {
		printf("%9.3f %-8s [%s]", now_s(), port_name[p], label);
		print_bytes(m, n);
		switch (hi) {
		case 0x80: printf("  off   ch%d n=0x%02X\n", ch + 1, m[1]); break;
		case 0x90: printf("  note  ch%d n=0x%02X v=%d\n", ch + 1, m[1], m[2]); break;
		case 0xA0: printf("  polyAT ch%d n=0x%02X p=%d\n", ch + 1, m[1], m[2]); break;
		case 0xB0: printf("  cc    ch%d c=0x%02X (%d) v=%d\n", ch + 1, m[1], m[1], m[2]); break;
		case 0xD0: printf("  chanAT ch%d p=%d\n", ch + 1, m[1]); break;
		case 0xE0: printf("  bend  ch%d v=%d\n", ch + 1, (m[2] << 7 | m[1]) - 8192); break;
		default: printf("\n");
		}
	}
	if (rx_hook)
		rx_hook(p, hi, ch, m);
	if (hi == 0x80)
		noff++;
	if (hi == 0x90 && ch == 9)
		last_pad = m[1];
	if (hi == 0x90 && ch == 0 && m[2])
		last_ch1_note = m[1];
	if (hi == 0xB0 && ch == 0) {
		last_cc = m[1];
		last_cc_val = m[2];
	}
	if (hi != 0x80 && hi < 0xF0)
		seen_add((unsigned)p << 16 | (unsigned)hi << 8 | (unsigned)ch << 8 | m[1],
			 hi == 0xD0 ? m[1] : hi == 0xE0 ? m[2] : m[2]);
}

static void feed(int p, unsigned char c)
{
	struct parser *s = &ps[p];
	if (c >= 0xF8) {                                  /* real time: clock, active sensing, ... */
		printf("%9.3f %-8s [%s] %02X  realtime\n", now_s(), port_name[p], label, c);
		seen_add((unsigned)p << 16 | 0xF000 | c, 0);
		return;
	}
	if (c == 0xF0) { s->insx = 1; s->sxn = 0; }
	if (s->insx) {
		if (s->sxn < (int)sizeof s->sx) s->sx[s->sxn++] = c;
		if (c == 0xF7) { s->insx = 0; on_sysex(p, s->sx, s->sxn); }
		else if (c & 0x80 && c != 0xF0) { s->insx = 0; on_sysex(p, s->sx, s->sxn); }   /* unterminated */
		else return;
		if (c == 0xF7) return;
	}
	if (c & 0x80) {
		s->st = c; s->msg[0] = c; s->n = 1; s->need = data_len(c);
		if (!s->need) { on_msg(p, s->msg, 1); s->st = 0; }
		return;
	}
	if (!s->st) {
		printf("%9.3f %-8s [%s] %02X  stray data byte\n", now_s(), port_name[p], label, c);
		return;
	}
	if (s->n == 1 + s->need) { s->msg[0] = s->st; s->n = 1; }   /* running status */
	s->msg[s->n++] = c;
	if (s->n == 1 + s->need)
		on_msg(p, s->msg, s->n);
}

/* Read everything that arrives for ms milliseconds. */
static void pump(int ms)
{
	double end = now_s() + ms / 1000.0;
	for (;;) {
		int left = (int)((end - now_s()) * 1000.0);
		if (left <= 0)
			break;
		struct pollfd pf[NPORT];
		for (int p = 0; p < NPORT; p++)
			pf[p] = (struct pollfd){ fd[p], POLLIN, 0 };
		if (poll(pf, NPORT, left) <= 0)
			continue;
		for (int p = 0; p < NPORT; p++)
			if (pf[p].revents & POLLIN) {
				unsigned char buf[512];
				ssize_t n = read(fd[p], buf, sizeof buf);
				rx_t = now_s();
				for (ssize_t i = 0; i < n; i++)
					feed(p, buf[i]);
			}
		fflush(stdout);
	}
	fflush(stdout);
}

/* ---- output ---- */

static long eagain;
static int out_port = P_PRIV;                       /* where pad colours, LEDs and OLEDs go; both are tried */

/* Writes all bytes, keeps reading input meanwhile; returns the time it took in microseconds. */
static long send_bytes(int p, const unsigned char *b, int n)
{
	double t = now_s();
	while (n > 0) {
		ssize_t w = write(fd[p], b, n);
		if (w > 0) { b += w; n -= w; continue; }
		if (w < 0 && errno != EAGAIN) { printf("   write %s: %s\n", port_name[p], strerror(errno)); return -1; }
		eagain++;
		struct pollfd pf = { fd[p], POLLOUT, 0 };
		poll(&pf, 1, 10);
	}
	return (long)((now_s() - t) * 1e6);
}

static long drain(int p)
{
	double t = now_s();
	int stream = SNDRV_RAWMIDI_STREAM_OUTPUT;
	if (ioctl(fd[p], SNDRV_RAWMIDI_IOCTL_DRAIN, &stream) < 0)
		printf("   drain %s: %s\n", port_name[p], strerror(errno));
	return (long)((now_s() - t) * 1e6);
}

/* Akai SysEx: F0 47 00 40 <cmd> <lenH> <lenL> <data> F7, len = data bytes (S4). */
static int akai(unsigned char *out, unsigned char cmd, const unsigned char *data, int n)
{
	int i = 0;
	out[i++] = 0xF0; out[i++] = 0x47; out[i++] = 0x00; out[i++] = 0x40; out[i++] = cmd;
	out[i++] = (n >> 7) & 0x7F; out[i++] = n & 0x7F;
	memcpy(out + i, data, n); i += n;
	out[i++] = 0xF7;
	return i;
}

static void pad_one(int pad, int r, int g, int b)
{
	unsigned char d[4] = { (unsigned char)pad, r, g, b }, m[16];
	send_bytes(out_port, m, akai(m, 0x65, d, 4));
}

static long pads_all(const unsigned char rgb[192])
{
	unsigned char m[208];
	return send_bytes(out_port, m, akai(m, 0x64, rgb, 192));
}

static void leds_all(int value)
{
	for (int c = 0; c < 128; c++) {
		unsigned char m[3] = { 0xB0, (unsigned char)c, (unsigned char)value };
		send_bytes(out_port, m, 3);
	}
}

/* 128x32 1-bit = 512 bytes, packed into 7-bit bytes in groups of 7 with the high bits first (an assumption:
 * the all-on and all-off frames do not depend on it; the stripes show whether it is right). */
static void oled(int id, int pattern)
{
	unsigned char raw[512], d[5 + 600], m[620];
	memset(raw, pattern == 1 ? 0xFF : pattern == 2 ? 0x55 : 0x00, sizeof raw);
	int n = 0;
	d[n++] = (unsigned char)id; d[n++] = 0; d[n++] = 31; d[n++] = 0; d[n++] = 127;
	for (int i = 0; i < 512; i += 7) {
		int k = 512 - i < 7 ? 512 - i : 7;
		unsigned char hi = 0;
		for (int j = 0; j < k; j++)
			hi |= (raw[i + j] >> 7) << (6 - j);
		d[n++] = hi;
		for (int j = 0; j < k; j++)
			d[n++] = raw[i + j] & 0x7F;
	}
	send_bytes(out_port, m, akai(m, 0x0B, d, n));
}

/* ---- phases ---- */

static void say(const char *fmt, const char *a)
{
	printf("\n%9.3f >>> ", now_s());
	printf(fmt, a);
	printf("\n");
	fflush(stdout);
}

static void phase(const char *l, int secs, const char *what)
{
	seen_reset("lead-in");
	say("NEXT in 4 s: %s", what);
	pump(4000);
	if (nseen)
		seen_print();
	seen_reset(l);
	printf("%9.3f >>> GO: %s (%d s)\n", now_s(), l, secs);
	fflush(stdout);
	pump(secs * 1000);
	printf("%9.3f >>> STOP\n", now_s());
	seen_print();
}

/* Reads input until the first message other than a note-off arrives, or max_ms pass; returns 1 if one did. */
static int pump_until_input(int max_ms)
{
	double end = now_s() + max_ms / 1000.0;
	while (!nseen && now_s() < end)
		pump(50);
	return nseen > 0;
}

/* One name at a time: the slot waits for the owner's press (up to wait_s seconds, then "skipped"). With
 * after_ms > 0 it then records that long (a Q-Link gesture); with after_ms == 0 it moves on as soon as the button
 * is released (at most 2 s), plus 0.3 s for a late neighbour. */
static int replay;                                    /* `check8`: replay a session, no waiting for the owner */

static void slots(const char *what, const char *const *names, int wait_s, int after_ms)
{
	if (replay) {
		printf("%9.3f >>> (replay: skipped \"%s\")\n", now_s(), what);
		return;
	}
	seen_reset("lead-in");
	say("NEXT in 4 s: %s", what);
	pump(4000);
	for (int i = 0; names[i]; i++) {
		seen_reset(names[i]);
		printf("%9.3f >>> NOW: %s (waiting for it, skip after %d s)\n", now_s(), names[i], wait_s);
		fflush(stdout);
		if (!pump_until_input(wait_s * 1000)) {
			printf("%9.3f >>> %s: skipped\n", now_s(), names[i]);
			seen_print();
			continue;
		}
		if (after_ms > 0) {
			pump(after_ms);
		} else {
			long off0 = noff;
			double end = now_s() + 2.0;
			while (noff == off0 && now_s() < end)
				pump(20);
			pump(300);
		}
		seen_print();
	}
}

static const char *const buttons[] = {
	"NAVIGATE", "KNOBS", "MENU", "MATRIX", "NOTE", "MASTER", "CLIP", "MIXER", "STEP SEQ", "ARP", "XYFX",
	"UNDO", "DELETE", "COPY", "SELECT", "EDIT", "SHIFT", "TAP TEMPO", "METRONOME",
	"PLAY", "STOP", "REC", "OVERDUB", "STOP ALL",
	"MUTE", "SOLO", "REC ARM", "CLIP STOP",
	"cursor UP", "cursor DOWN", "cursor LEFT", "cursor RIGHT", "jog PUSH", NULL
};

static const char *const qlinks[] = {
	"Q-Link 1", "Q-Link 2", "Q-Link 3", "Q-Link 4", "Q-Link 5", "Q-Link 6", "Q-Link 7", "Q-Link 8", NULL
};

static void input_session(void)
{
	printf("\n=== INPUT: nothing is sent to the surface until the identity request ===\n");
	phase("idle", 10, "do not touch anything (unsolicited traffic, keep-alive)");
	phase("pads", 75, "press each of the 64 pads once, firmly, row by row from the TOP LEFT, left to right");
	phase("pressure", 10, "press ONE pad (top left) and hold it, pressing harder and softer");
	phase("launch", 15, "press the 8 buttons right of the pads, top to bottom");
	phase("row-1", 15, "press the 8 buttons of the row directly below the pads, left to right");
	phase("row-2", 15, "press the 8 buttons of the next row down, left to right");
}

/* From the named buttons onwards: the part of `run` that `resume` repeats. Without MPC the button labels are
 * unlit and hard to read, so this part first lights every button LED (CC 0-127 = 3 on Private, A12) and the pads
 * dim white (batch 64), and sends nothing else until the identity request. */
static void input_session_rest(void)
{
	unsigned char rgb[192];
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	printf("\n=== INPUT (continued): identity request and lights first, then nothing until the output tests ===\n");
	seen_reset("ident-first");
	say("%s", "Universal Identity Request on Public first (in case output needs it)");
	send_bytes(P_PUB, idreq, sizeof idreq);
	pump(2000);
	seen_print();
	memset(rgb, 20, sizeof rgb);
	for (int pass = 0; pass < 2; pass++) {
		out_port = pass ? P_PRIV : P_PUB;
		seen_reset(pass ? "light-priv" : "light-pub");
		say("%s", pass ? "button LEDs and dim white pads sent on PRIVATE too: lit now? (Public+Private)"
			       : "button LEDs (CC 0-127 value 3) and dim white pads sent on PUBLIC: lit now? (Public)");
		leds_all(3);
		pads_all(rgb);
		drain(out_port);
		pump(5000);
		seen_print();
	}
	slots("press each named button ONCE when its name appears; the next name comes when you let go", buttons, 20, 0);
	phase("other", 30, "press every labelled button not asked for yet, one per 2 s; note their names in order");
	slots("per Q-Link: touch it 1 s without turning, then 3 clicks right, then 3 clicks left; each waits for your "
	      "touch, then records 7 s", qlinks, 20, 7000);
	phase("jog", 10, "turn the jog wheel 5 clicks right, then 5 clicks left");
	phase("crossfader", 10, "move the crossfader fully left, fully right, then to the middle");
	phase("volume", 10, "turn the master and headphone volume knobs a little (expected: nothing arrives)");

	seen_reset("ident");
	say("%s", "sending the Universal Identity Request on Public and Private (not on the rear DIN port)");
	send_bytes(P_PUB, idreq, sizeof idreq);
	send_bytes(P_PRIV, idreq, sizeof idreq);
	pump(3000);
	seen_print();
	phase("pads-after-ident", 10, "press a few pads and buttons again (does input change after the request?)");
}

static void output_session(void)
{
	unsigned char rgb[192];
	printf("\n=== OUTPUT: all on the %s port; note what you SEE at each step ===\n", port_name[out_port]);

	seen_reset("out-single");
	say("%s", "pad colour, one message per pad (65): pads light red one by one, 64 x 120 ms. Note the order");
	for (int pad = 0; pad < 64; pad++) { pad_one(pad, 127, 0, 0); pump(120); }
	pump(1000);

	seen_reset("out-batch");
	say("%s", "all 64 pads in one message (64): all GREEN for 3 s");
	for (int i = 0; i < 64; i++) { rgb[3 * i] = 0; rgb[3 * i + 1] = 127; rgb[3 * i + 2] = 0; }
	printf("   write %ld us\n", pads_all(rgb));
	pump(3000);
	say("%s", "batch again: BLUE rising left to right, RED rising top to bottom, 3 s");
	for (int i = 0; i < 64; i++) {
		rgb[3 * i] = (unsigned char)((i / 8) * 18); rgb[3 * i + 1] = 0; rgb[3 * i + 2] = (unsigned char)((i % 8) * 18);
	}
	pads_all(rgb);
	pump(3000);

	seen_reset("out-clear");
	say("%s", "the 'clear' message (62 00 01 02), 3 s: do the pads go dark?");
	static const unsigned char clr[] = { 0xF0, 0x47, 0x00, 0x40, 0x62, 0x00, 0x01, 0x02, 0xF7 };
	send_bytes(out_port, clr, sizeof clr);
	pump(3000);
	memset(rgb, 0, sizeof rgb);
	pads_all(rgb);

	seen_reset("out-leds");
	const char *lv[4] = { "OFF", "value 1 (dim?)", "value 2 (flash?)", "value 3 (full?)" };
	for (int v = 1; v <= 3; v++) {
		say("button LEDs: CC 0-127 on channel 1 set to %s, 3 s", lv[v]);
		leds_all(v);
		pump(3000);
	}
	leds_all(0);
	say("%s", "button LEDs OFF");
	pump(1000);

	seen_reset("out-oled");
	say("%s", "OLEDs: all white, Q-Link 1 to 8, one every 0.5 s");
	for (int id = 0; id < 8; id++) { oled(id, 1); pump(500); }
	pump(1500);
	say("%s", "OLEDs: stripes (what pattern? note it), 3 s");
	for (int id = 0; id < 8; id++) oled(id, 2);
	pump(3000);
	for (int id = 0; id < 8; id++) oled(id, 0);
	say("%s", "OLEDs: blank");
	pump(1000);

	seen_reset("out-flood");
	say("%s", "flood: a moving bar repainted at 60 Hz for 10 s; TAP PADS meanwhile (does input still arrive?)");
	long wmax = 0, dmax = 0, wsum = 0, dsum = 0;
	int frames = 0;
	eagain = 0;
	double next = now_s();
	while (frames < 600) {
		memset(rgb, 0, sizeof rgb);
		for (int r = 0; r < 8; r++) {
			int i = r * 8 + (frames / 4) % 8;
			rgb[3 * i] = 127; rgb[3 * i + 1] = 127; rgb[3 * i + 2] = 127;
		}
		long w = pads_all(rgb), d = drain(out_port);
		wsum += w; dsum += d;
		if (w > wmax) wmax = w;
		if (d > dmax) dmax = d;
		frames++;
		next += 1.0 / 60;
		int ms = (int)((next - now_s()) * 1000);
		pump(ms > 0 ? ms : 0);
	}
	printf("   flood: %d frames of 200 bytes; write mean %ld us max %ld us; drain mean %ld us max %ld us; "
	       "EAGAIN %ld\n", frames, wsum / frames, wmax, dsum / frames, dmax, eagain);
	seen_print();
	memset(rgb, 0, sizeof rgb);
	pads_all(rgb);
	drain(out_port);
}

/* ---- check: the follow-up session ---- */

#define PAD_YES 0x36                                  /* top-left pad */
#define PAD_NO 0x3D                                   /* top-right pad */

/* Asks a yes/no question; the owner answers on the pads. Returns 1 yes, 0 no, -1 no answer in 20 s. */
static int ask(const char *q)
{
	if (replay) {
		printf("%9.3f >>> (replay: question skipped: %s)\n", now_s(), q);
		pump(500);
		return -1;
	}
	pump(300);
	last_pad = -1;
	printf("%9.3f >>> QUESTION: %s  [YES = press top-LEFT pad, NO = top-RIGHT pad]\n", now_s(), q);
	fflush(stdout);
	double end = now_s() + 20.0;
	while (last_pad != PAD_YES && last_pad != PAD_NO && now_s() < end) {
		last_pad = last_pad == PAD_YES || last_pad == PAD_NO ? last_pad : -1;
		pump(50);
	}
	int a = last_pad == PAD_YES ? 1 : last_pad == PAD_NO ? 0 : -1;
	printf("%9.3f >>> ANSWER: %s\n", now_s(), a == 1 ? "YES" : a == 0 ? "NO" : "none (timeout)");
	fflush(stdout);
	pump(500);
	return a;
}

static void sysex(int p, const unsigned char *b, int n)
{
	send_bytes(p, b, n);
	drain(p);
}

static void pads_black_single(void)
{
	for (int pad = 0; pad < 64; pad++)
		pad_one(pad, 0, 0, 0);
	drain(out_port);
}

/* A batch candidate: header bytes, then optional prefix bytes, then 64 entries of `entry` bytes, then F7. */
static void batch(int p, const unsigned char *hdr, int nh, const unsigned char *pre, int npre, int entry, int r, int g,
		  int b)
{
	unsigned char m[400];
	int n = 0, len = npre + 64 * entry;
	memcpy(m, hdr, nh); n = nh;
	m[n++] = (len >> 7) & 0x7F; m[n++] = len & 0x7F;
	memcpy(m + n, pre, npre); n += npre;
	for (int i = 0; i < 64; i++) {
		if (entry == 4) m[n++] = (unsigned char)i;
		m[n++] = (unsigned char)r; m[n++] = (unsigned char)g; m[n++] = (unsigned char)b;
	}
	m[n++] = 0xF7;
	printf("   sent %d bytes:", n);
	print_bytes(m, nh + 2 + npre + 4);
	printf(" ...\n");
	sysex(p, m, n);
}

static void oled_raw(int id, const unsigned char raw[512])
{
	unsigned char d[5 + 600], m[620];
	int n = 0;
	d[n++] = (unsigned char)id; d[n++] = 0; d[n++] = 31; d[n++] = 0; d[n++] = 127;
	n += 0;
	for (int i = 0; i < 512; i += 7) {
		int k = 512 - i < 7 ? 512 - i : 7;
		unsigned char hi = 0;
		for (int j = 0; j < k; j++)
			hi |= (raw[i + j] >> 7) << (6 - j);
		d[n++] = hi;
		for (int j = 0; j < k; j++)
			d[n++] = raw[i + j] & 0x7F;
	}
	send_bytes(out_port, m, akai(m, 0x0B, d, n));
}

static const char *const labels[] = {
	"LAUNCH", "LOAD", "SAVE", "ASSIGN A", "ASSIGN B", "MATRIX",
	"OTHER 1 (any labelled button not asked for today; tell Claude its name afterwards)",
	"OTHER 2 (another one, if there is one; else wait)", NULL
};

static const char *const qlinks_rest[] = {
	"Q-Link 2", "Q-Link 3", "Q-Link 4", "Q-Link 5", "Q-Link 6", "Q-Link 7", "Q-Link 8", NULL
};

static void check_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	unsigned char raw[512];
	printf("\n=== CHECK: answer each QUESTION on the pads: top-LEFT pad = YES, top-RIGHT pad = NO ===\n");

	/* 1. Does output need the identity request? Nothing has been sent yet. */
	seen_reset("noid-private");
	say("%s", "STEP 1, no identity request sent yet: button LEDs ON, sent on PRIVATE only. Look at the buttons");
	out_port = P_PRIV; leds_all(3); drain(P_PRIV);
	pump(3000);
	ask("STEP 1: are the button lights ON?");
	seen_reset("noid-public");
	say("%s", "STEP 2, still no identity request: button LEDs ON, sent on PUBLIC");
	out_port = P_PUB; leds_all(3); drain(P_PUB);
	pump(3000);
	ask("STEP 2: are the button lights ON now?");
	out_port = P_PUB; leds_all(0); out_port = P_PRIV; leds_all(0); drain(P_PRIV);
	seen_reset("id");
	say("%s", "STEP 3: lights off; identity request sent on Public and Private; then LEDs ON on PRIVATE only");
	send_bytes(P_PUB, idreq, sizeof idreq);
	send_bytes(P_PRIV, idreq, sizeof idreq);
	pump(1500);
	out_port = P_PRIV; leds_all(3); drain(P_PRIV);
	pump(3000);
	ask("STEP 3: are the button lights ON (again)?");

	/* 2. pad index order of the colour message */
	seen_reset("pad-order");
	say("%s", "STEP 4: pad colour index 0 GREEN and index 7 RED (single-pad messages, Private)");
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0); drain(P_PRIV);
	pump(2000);
	ask("STEP 4: is the GREEN pad the top-LEFT one? (if it is bottom-left, answer NO)");
	pads_black_single();

	/* 3. LED values */
	const char *lq[4] = { "", "STEP 5: value 1: are the buttons lit DIM and steady?",
			      "STEP 6: value 2: are the buttons FLASHING?", "STEP 7: value 3: are the buttons lit FULL and steady?" };
	for (int v = 1; v <= 3; v++) {
		seen_reset("led-value");
		out_port = P_PRIV; leds_all(v); drain(P_PRIV);
		say("button LEDs set to value %s", v == 1 ? "1" : v == 2 ? "2" : "3");
		pump(3000);
		ask(lq[v]);
	}
	leds_all(0); drain(P_PRIV);

	/* 4. batch candidates, all green, cleared between them */
	static const unsigned char h00[] = { 0xF0, 0x47, 0x00, 0x40, 0x64 }, h7f[] = { 0xF0, 0x47, 0x7F, 0x40, 0x64 },
				   h65[] = { 0xF0, 0x47, 0x00, 0x40, 0x65 };
	static const unsigned char pre0[] = { 0x00 }, pre040[] = { 0x00, 0x40 };
	struct { const char *name; const unsigned char *h; int nh; const unsigned char *pre; int npre; int entry; int port; } c[] = {
		{ "A: 64, device 00, RGB x64 (as before), Public", h00, 5, NULL, 0, 3, P_PUB },
		{ "B: 64, device 7F (S10's device byte), RGB x64, Private", h7f, 5, NULL, 0, 3, P_PRIV },
		{ "C: 64, start pad 00 then RGB x64, Private", h00, 5, pre0, 1, 3, P_PRIV },
		{ "D: 64, start 00 count 40 then RGB x64, Private", h00, 5, pre040, 2, 3, P_PRIV },
		{ "E: 64, (pad R G B) x64, Private", h00, 5, NULL, 0, 4, P_PRIV },
		{ "F: 65 (single-pad command) with (pad R G B) x64 in one message, Private", h65, 5, NULL, 0, 4, P_PRIV },
	};
	for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
		seen_reset("batch");
		say("STEP batch %s: all pads should turn GREEN", c[i].name);
		batch(c[i].port, c[i].h, c[i].nh, c[i].pre, c[i].npre, c[i].entry, 0, 127, 0);
		pump(2000);
		ask("are ALL pads GREEN? (some pads green: answer NO and tell Claude later)");
		out_port = P_PRIV; pads_black_single();
	}

	/* 5. the labels */
	slots("press each named button ONCE when its name appears; the next name comes when you let go", labels, 20, 0);

	/* 6. Q-Links 2-8 */
	slots("per Q-Link: touch it, then TURN it right a bit, then left; each waits for your touch, then records 5 s",
	      qlinks_rest, 20, 5000);

	/* 7. OLED shapes (assumed: row-major, 16 bytes per row, MSB = left pixel) */
	seen_reset("oled");
	out_port = P_PRIV;
	memset(raw, 0, sizeof raw);
	for (int y = 0; y < 32; y++) for (int x = 0; x < 8; x++) raw[y * 16 + x] = 0xFF;
	oled_raw(0, raw);
	memset(raw, 0, sizeof raw);
	for (int y = 0; y < 8; y++) for (int x = 0; x < 16; x++) raw[y * 16 + x] = 0xFF;
	oled_raw(1, raw);
	memset(raw, 0, sizeof raw);
	for (int y = 0; y < 32; y++) raw[y * 16] = 0x80;
	oled_raw(2, raw);
	drain(P_PRIV);
	say("%s", "STEP OLED: Q-Link 1's screen: LEFT half white; Q-Link 2's: TOP quarter white; Q-Link 3's: one thin line at the LEFT edge");
	pump(2000);
	ask("Q-Link 1's screen: is the LEFT half white, the right half dark?");
	ask("Q-Link 2's screen: is a band at the TOP white, the rest dark?");
	ask("Q-Link 3's screen: is there one thin vertical line at the LEFT edge?");
	memset(raw, 0, sizeof raw);
	for (int id = 0; id < 8; id++) oled_raw(id, raw);

	/* end: everything dark */
	pads_black_single();
	out_port = P_PUB; leds_all(0); out_port = P_PRIV; leds_all(0); drain(P_PRIV);
	say("%s", "check done; everything off. MPC restarts now");
}

/* ---- check2 ---- */

/* An OLED window: header <id y0 y1 x0 x1>, then n raw bytes, packed like oled_raw. */
static void oled_win(int id, int y0, int y1, int x0, int x1, const unsigned char *raw, int nraw)
{
	unsigned char d[5 + 600], m[620];
	int n = 0;
	d[n++] = (unsigned char)id; d[n++] = (unsigned char)y0; d[n++] = (unsigned char)y1;
	d[n++] = (unsigned char)x0; d[n++] = (unsigned char)x1;
	for (int i = 0; i < nraw; i += 7) {
		int k = nraw - i < 7 ? nraw - i : 7;
		unsigned char hi = 0;
		for (int j = 0; j < k; j++)
			hi |= (raw[i + j] >> 7) << (6 - j);
		d[n++] = hi;
		for (int j = 0; j < k; j++)
			d[n++] = raw[i + j] & 0x7F;
	}
	send_bytes(out_port, m, akai(m, 0x0B, d, n));
}

/* All 64 pads in one 65 message: (pad r g b) x 64, 264 bytes (found in `check`). The builder fills m (at least
 * PADS65_LEN bytes) and returns the length. */
#define PADS65_LEN 264
static int pads65_frame(const unsigned char rgb[192], unsigned char *m)
{
	unsigned char d[256];
	for (int i = 0; i < 64; i++) {
		d[4 * i] = (unsigned char)i; d[4 * i + 1] = rgb[3 * i]; d[4 * i + 2] = rgb[3 * i + 1]; d[4 * i + 3] = rgb[3 * i + 2];
	}
	return akai(m, 0x65, d, 256);
}

static long pads_all65(const unsigned char rgb[192])
{
	unsigned char m[270];
	return send_bytes(out_port, m, pads65_frame(rgb, m));
}

static void check2_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	unsigned char raw[512], rgb[192];
	printf("\n=== CHECK 2: answer each QUESTION on the pads: top-LEFT pad = YES, top-RIGHT pad = NO ===\n");
	seen_reset("id");
	send_bytes(P_PUB, idreq, sizeof idreq);
	send_bytes(P_PRIV, idreq, sizeof idreq);
	pump(1500);
	out_port = P_PRIV;

	/* 1. OLED page layout: raw[page * 128 + x], one byte = 8 pixels down column x */
	seen_reset("oled");
	memset(raw, 0, sizeof raw);
	for (int pg = 0; pg < 4; pg++) for (int x = 0; x < 64; x++) raw[pg * 128 + x] = 0xFF;
	oled_raw(0, raw);                                        /* Q-Link 1: left half */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) raw[x] = 0x01;
	oled_raw(1, raw);                                        /* Q-Link 2: bit 0 of page 0 */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) raw[x] = 0x80;
	oled_raw(2, raw);                                        /* Q-Link 3: bit 7 of page 0 */
	memset(raw, 0, sizeof raw);
	for (int pg = 0; pg < 4; pg++) raw[pg * 128] = 0xFF;
	oled_raw(3, raw);                                        /* Q-Link 4: column 0 */
	memset(raw, 0, sizeof raw);
	oled_raw(4, raw);
	memset(raw, 0xFF, 128);
	oled_win(4, 0, 31, 96, 127, raw, 128);                   /* Q-Link 5: window x 96-127, 32 columns x 4 pages */
	drain(P_PRIV);
	say("%s", "OLEDs: Q-Link 1 left half white; Q-Links 2 and 3 a thin line (one at the top edge, the other a bit lower); Q-Link 4 a line at the left edge; Q-Link 5 the right quarter white");
	pump(2000);
	ask("Q-Link 1's screen: is the LEFT half white, the right half dark?");
	ask("Q-Link 2's screen: is there a thin line at the very TOP edge?");
	ask("Q-Link 3's screen: is there a thin line at the very TOP edge?");
	ask("Q-Link 4's screen: is there a thin vertical line at the LEFT edge?");
	ask("Q-Link 5's screen: is the RIGHT quarter white, the rest dark?");
	memset(raw, 0, sizeof raw);
	for (int id = 0; id < 8; id++) oled_raw(id, raw);
	drain(P_PRIV);

	/* 2. Can the host set a Q-Link's absolute value? Send CC 0x10 = 100 on both ports, then one click right. */
	unsigned char cc[3] = { 0xB0, 0x10, 100 };
	send_bytes(P_PUB, cc, 3);
	send_bytes(P_PRIV, cc, 3);
	drain(P_PUB); drain(P_PRIV);
	seen_reset("qlink-set");
	say("%s", "Q-Link 1's value was set to 100 by the host. Turn Q-Link 1 ONE click to the RIGHT now");
	last_cc = -1;
	double end = now_s() + 20.0;
	while (last_cc != 0x10 && now_s() < end)
		pump(50);
	printf("%9.3f >>> first Q-Link 1 value after the set: %d (101 = the host can set it)\n", now_s(),
	       last_cc == 0x10 ? last_cc_val : -1);
	pump(1500);
	seen_print();

	/* 3. 60 Hz full repaint with the 65 message, input meanwhile */
	seen_reset("flood65");
	say("%s", "60 Hz: a white bar moves across the pads for 10 s. TAP a few pads meanwhile");
	pump(2000);
	long wmax = 0, dmax = 0, wsum = 0, dsum = 0;
	int frames = 0;
	eagain = 0;
	double next = now_s();
	while (frames < 600) {
		memset(rgb, 0, sizeof rgb);
		for (int r = 0; r < 8; r++) {
			int i = r * 8 + (frames / 4) % 8;
			rgb[3 * i] = 127; rgb[3 * i + 1] = 127; rgb[3 * i + 2] = 127;
		}
		long w = pads_all65(rgb), d = drain(out_port);
		wsum += w; dsum += d;
		if (w > wmax) wmax = w;
		if (d > dmax) dmax = d;
		frames++;
		next += 1.0 / 60;
		int ms = (int)((next - now_s()) * 1000);
		pump(ms > 0 ? ms : 0);
	}
	printf("   flood65: %d frames of 264 bytes; write mean %ld us max %ld us; drain mean %ld us max %ld us; "
	       "EAGAIN %ld\n", frames, wsum / frames, wmax, dsum / frames, dmax, eagain);
	seen_print();
	memset(rgb, 0, sizeof rgb);
	pads_all65(rgb);
	drain(out_port);
	ask("Did the white bar move smoothly across the pads (no stalls or jumps)?");
	ask("Did the pads still feel normal to tap while the bar moved?");
	leds_all(0); drain(P_PRIV);
	say("%s", "check 2 done; everything off. MPC restarts now");
}

static void check3_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	unsigned char raw[512];
	printf("\n=== CHECK 3: answer each QUESTION on the pads: top-LEFT pad = YES, top-RIGHT pad = NO ===\n");
	seen_reset("id");
	send_bytes(P_PUB, idreq, sizeof idreq);
	pump(1500);
	out_port = P_PUB;                                        /* everything on Public this time */
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0);            /* the answer pads: YES green, NO red */
	seen_reset("oled");
	memset(raw, 0, sizeof raw);
	for (int id = 0; id < 8; id++) oled_raw(id, raw);
	memset(raw, 0xFF, sizeof raw);
	oled_raw(7, raw);                                        /* Q-Link 8: all white (control) */
	memset(raw, 0, sizeof raw);
	for (int pg = 0; pg < 4; pg++) for (int x = 0; x < 64; x++) raw[pg * 128 + x] = 0xFF;
	oled_raw(0, raw);                                        /* Q-Link 1: left half */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) raw[x] = 0x01;
	oled_raw(1, raw);                                        /* Q-Link 2: bit 0 of page 0 */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) raw[x] = 0x80;
	oled_raw(2, raw);                                        /* Q-Link 3: bit 7 of page 0 */
	memset(raw, 0, sizeof raw);
	for (int pg = 0; pg < 4; pg++) raw[pg * 128] = 0xFF;
	oled_raw(3, raw);                                        /* Q-Link 4: column 0 */
	memset(raw, 0xFF, 128);
	oled_win(4, 0, 31, 96, 127, raw, 128);                   /* Q-Link 5: window x 96-127 */
	memset(raw, 0, sizeof raw);
	memset(raw, 0xFF, 128);
	oled_raw(5, raw);                                        /* Q-Link 6: first 128 bytes, the band `check` showed */
	drain(P_PUB);
	say("%s", "OLEDs on PUBLIC: Q-Link 8 all white; Q-Link 1 left half; Q-Links 2 and 3 a thin line; Q-Link 4 a line at the left edge; Q-Link 5 the right quarter; Q-Link 6 a band at the top");
	pump(2000);
	ask("Q-Link 8's screen (the right-most): is it ALL white?");
	ask("Q-Link 6's screen: is there a white band across the TOP (about a quarter of the height)?");
	ask("Q-Link 1's screen: is the LEFT half white, the right half dark?");
	ask("Q-Link 2's screen: is there a thin line at the very TOP edge?");
	ask("Q-Link 3's screen: is there a thin line at the very TOP edge?");
	ask("Q-Link 4's screen: is there a thin vertical line at the LEFT edge?");
	ask("Q-Link 5's screen: is the RIGHT quarter white, the rest dark?");
	memset(raw, 0, sizeof raw);
	for (int id = 0; id < 8; id++) oled_raw(id, raw);
	drain(P_PUB);
	pad_one(0, 0, 0, 0); pad_one(7, 0, 0, 0); drain(P_PUB);
	say("%s", "check 3 done; screens blank. MPC restarts now");
}

static void oled_white_all(int on)
{
	unsigned char raw[512];
	memset(raw, on ? 0xFF : 0x00, sizeof raw);
	for (int id = 0; id < 8; id++) oled_raw(id, raw);
	drain(out_port);
}

static void check4_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	unsigned char rgb[192];
	double t0 = now_s();
	printf("\n=== CHECK 4: answer each QUESTION on the pads: top-LEFT (green) = YES, top-RIGHT (red) = NO ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	pump(1500);
	out_port = P_PUB;
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0); drain(P_PUB);

	/* 1. one all-white frame, right after the start */
	seen_reset("white-at-start");
	oled_white_all(1);
	say("%s", "STEP 1: all eight screens sent WHITE once, right after the start. Look at them");
	pump(3000);
	ask("STEP 1: are the Q-Link screens WHITE now?");

	/* 2. repainted at 10 Hz: does a display that gets refreshed stay on? */
	seen_reset("white-10hz");
	say("%s", "STEP 2: screens repainted WHITE 10 times a second for 6 s. Watch them");
	for (int i = 0; i < 60; i++) { oled_white_all(1); pump(100); }
	ask("STEP 2: were the screens WHITE while they were being repainted (the last 6 s)?");

	/* 3. after a wait: do the displays come back by themselves? */
	seen_reset("white-after-wait");
	say("%s", "STEP 3: waiting until 45 s after the start; nothing to do");
	while (now_s() - t0 < 45.0) pump(200);
	oled_white_all(1);
	say("%s", "STEP 3: screens sent WHITE again");
	pump(3000);
	ask("STEP 3: are the Q-Link screens WHITE now?");

	/* 4. after the LED sweep over CC 0-127 (both working runs sent it before their OLEDs) */
	seen_reset("white-after-sweep");
	leds_all(3); drain(P_PUB);
	pump(500);
	leds_all(0); drain(P_PUB);
	oled_white_all(1);
	say("%s", "STEP 4: button LEDs on and off (CC 0-127), then screens WHITE again");
	pump(3000);
	ask("STEP 4: are the Q-Link screens WHITE now?");

	/* 5. after S4's 64 message (both working runs sent it too) */
	seen_reset("white-after-64");
	memset(rgb, 20, sizeof rgb);
	pads_all(rgb); drain(P_PUB);
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0);
	oled_white_all(1);
	say("%s", "STEP 5: the 64 pad message, then screens WHITE again");
	pump(3000);
	ask("STEP 5: are the Q-Link screens WHITE now?");

	oled_white_all(0);
	pad_one(0, 0, 0, 0); pad_one(7, 0, 0, 0); drain(P_PUB);
	say("%s", "check 4 done; screens blank. MPC restarts now");
}

/* Wait up to wait_s for a channel-1 Note On in [lo, hi]; returns it or -1. */
static int wait_ch1_note(int lo, int hi, double wait_s)
{
	last_ch1_note = -1;
	double end = now_s() + wait_s;
	while (now_s() < end) {
		pump(50);
		if (last_ch1_note >= lo && last_ch1_note <= hi)
			return last_ch1_note;
		if (last_ch1_note >= 0)
			last_ch1_note = -1;
	}
	return -1;
}

static void check5_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	printf("\n=== CHECK 5: answer each QUESTION on the pads: top-LEFT (green) = YES, top-RIGHT (red) = NO ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	pump(1500);
	out_port = P_PUB;
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0); drain(P_PUB);

	seen_reset("white");
	oled_white_all(1);
	say("%s", "STEP 1: all eight screens sent WHITE. Do not touch anything but the answer pads yet");
	pump(3000);
	ask("STEP 1: are the Q-Link screens WHITE now?");

	seen_reset("qlink-touch");
	say("%s", "STEP 2: TOUCH Q-Link 1 (just touch it, no need to turn), then let go");
	int n = wait_ch1_note(0x53, 0x5A, 30.0);
	printf("%9.3f >>> touch: note 0x%02X\n", now_s(), n < 0 ? 0 : n);
	pump(1500);
	ask("STEP 2: after the touch: is Q-Link 1's screen (or any screen) WHITE now? (if only some, answer YES and tell Claude which)");
	oled_white_all(1);
	pump(2000);
	ask("STEP 2b: screens sent WHITE once more: are they WHITE now?");

	seen_reset("button");
	say("%s", "STEP 3: press SHIFT once (or any button that is not a pad)");
	n = wait_ch1_note(0x00, 0x7F, 30.0);
	printf("%9.3f >>> button: note 0x%02X\n", now_s(), n < 0 ? 0 : n);
	pump(1000);
	oled_white_all(1);
	pump(2000);
	ask("STEP 3: after the button and another WHITE: are the screens WHITE now?");

	oled_white_all(0);
	pad_one(0, 0, 0, 0); pad_one(7, 0, 0, 0); drain(P_PUB);
	say("%s", "check 5 done; screens blank. MPC restarts now");
}

/* The answer pads (green YES top-left, red NO top-right) and a white second row, in one 65 message. */
static void draw_pads6(void)
{
	unsigned char rgb[192];
	memset(rgb, 0, sizeof rgb);
	rgb[1] = 127;                                            /* pad 0 green */
	rgb[3 * 7] = 127;                                        /* pad 7 red */
	for (int i = 8; i < 16; i++) { rgb[3 * i] = 127; rgb[3 * i + 1] = 127; rgb[3 * i + 2] = 127; }
	pads_all65(rgb);
	drain(P_PUB);
}

static void check6_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	printf("\n=== CHECK 6: answer on the pads: top-LEFT = YES, top-RIGHT = NO (they work even when dark) ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	pump(1500);
	out_port = P_PUB;

	/* A. once */
	seen_reset("once");
	draw_pads6(); oled_white_all(1);
	printf("%9.3f >>> A: pads (green, red, a white second row) and white screens sent ONCE\n", now_s());
	say("%s", "STEP A: pads and screens sent once; watch them for 15 s");
	pump(15000);
	ask("STEP A: after 15 s: is the WHITE PAD ROW still lit?");
	ask("STEP A: are the SCREENS white?");

	/* B. pads and screens refreshed every 500 ms */
	seen_reset("refresh-all");
	say("%s", "STEP B: pads AND screens re-sent every 0.5 s for 15 s; watch them");
	for (int i = 0; i < 30; i++) { draw_pads6(); oled_white_all(1); pump(500); }
	printf("%9.3f >>> B: refresh ended\n", now_s());
	ask("STEP B: during those 15 s: did the WHITE PAD ROW stay lit?");
	ask("STEP B: during those 15 s: were the SCREENS white?");

	/* C. only the pads refreshed */
	seen_reset("refresh-pads");
	oled_white_all(1);
	say("%s", "STEP C: screens sent once, then only the PADS re-sent every 0.5 s for 10 s; watch the screens");
	for (int i = 0; i < 20; i++) { draw_pads6(); pump(500); }
	printf("%9.3f >>> C: refresh ended\n", now_s());
	ask("STEP C: during those 10 s: were the SCREENS white?");

	/* D. one redraw, then only the identity request every 1 s */
	seen_reset("idreq-only");
	draw_pads6(); oled_white_all(1);
	say("%s", "STEP D: pads and screens sent once, then only an identity request every 1 s for 10 s; watch the pads");
	for (int i = 0; i < 10; i++) { send_bytes(P_PUB, idreq, sizeof idreq); pump(1000); }
	printf("%9.3f >>> D: ended\n", now_s());
	ask("STEP D: is the WHITE PAD ROW still lit now?");

	unsigned char off[192];
	memset(off, 0, sizeof off); pads_all65(off); oled_white_all(0); drain(P_PUB);
	say("%s", "check 6 done; pads and screens off. MPC restarts now");
}

/* Keep the answer pads lit (re-sent every 0.5 s) until t0 + at_s. */
static void hold_until(double t0, double at_s)
{
	while (now_s() - t0 < at_s) { draw_pads6(); pump(500); }
}

static void check7_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	double t0 = now_s();
	printf("\n=== CHECK 7: answer on the pads: top-LEFT (green) = YES, top-RIGHT (red) = NO ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	out_port = P_PUB;
	say("%s", "waiting until 60 s; the answer pads are kept lit; nothing to do");
	hold_until(t0, 60.0);

	seen_reset("white-60s");
	draw_pads6(); oled_white_all(1);
	say("%s", "STEP 1 (60 s): screens sent WHITE");
	pump(3000);
	ask("STEP 1: are the Q-Link screens WHITE now?");

	seen_reset("qlink-touch");
	say("%s", "STEP 2: TOUCH Q-Link 1 and TURN it a little, then let go");
	int n = wait_ch1_note(0x53, 0x5A, 30.0);
	printf("%9.3f >>> touch: %s 0x%02X\n", now_s(), n < 0 ? "none" : "note", n < 0 ? 0 : n);
	pump(3000);
	ask("STEP 2a: right after the touch (before any new image): is any screen lit? (which: tell Claude)");
	oled_white_all(1);
	pump(2000);
	ask("STEP 2b: screens sent WHITE again: are they WHITE now?");

	seen_reset("white-180s");
	say("%s", "waiting until 180 s; nothing to do");
	hold_until(t0, 180.0);
	draw_pads6(); oled_white_all(1);
	say("%s", "STEP 3 (180 s): screens sent WHITE");
	pump(3000);
	ask("STEP 3: are the Q-Link screens WHITE now?");

	seen_reset("white-240s");
	say("%s", "waiting until 240 s; nothing to do");
	hold_until(t0, 240.0);
	draw_pads6(); oled_white_all(1);
	say("%s", "STEP 4 (240 s): screens sent WHITE");
	pump(3000);
	ask("STEP 4: are the Q-Link screens WHITE now?");

	unsigned char off[192];
	memset(off, 0, sizeof off); pads_all65(off); oled_white_all(0); drain(P_PUB);
	say("%s", "check 7 done; pads and screens off. MPC restarts now");
}

static void check8_session(void)
{
	printf("\n=== CHECK 8: a replay of check 1 without questions (ignore its STEP lines), then real QUESTIONs ===\n");
	replay = 1;
	check_session();
	replay = 0;
	seen_reset("replay-white");
	out_port = P_PRIV;
	oled_white_all(1);
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0); drain(P_PRIV);
	say("%s", "REPLAY DONE: screens sent WHITE on Private (as check 1 sent its shapes)");
	pump(3000);
	ask("are the Q-Link screens WHITE now? (top-left green = YES, top-right red = NO)");
	out_port = P_PUB;
	oled_white_all(1);
	pad_one(0, 0, 127, 0); pad_one(7, 127, 0, 0); drain(P_PUB);
	say("%s", "screens sent WHITE on Public too");
	pump(3000);
	ask("are the Q-Link screens WHITE now?");
	oled_white_all(0);
	out_port = P_PRIV; oled_white_all(0);
	pad_one(0, 0, 0, 0); pad_one(7, 0, 0, 0); drain(P_PRIV);
	say("%s", "check 8 done. MPC restarts now");
}

static void check9_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	unsigned char raw[512];
	double t0 = now_s();
	printf("\n=== CHECK 9: answer on the pads: top-LEFT (green) = YES, top-RIGHT (red) = NO ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	out_port = P_PUB;
	say("%s", "waiting about 20 s (past the early clear); the answer pads are kept lit; nothing to do");
	hold_until(t0, 20.0);

	seen_reset("white-full");
	draw_pads6(); oled_white_all(1);
	say("%s", "STEP 1: all eight screens sent WHITE (full area)");
	pump(3000);
	ask("STEP 1: are the Q-Link screens WHITE now?");

	/* full-area page-layout shapes: raw[page * 128 + x], one byte = 8 pixels down column x */
	seen_reset("shapes-full");
	memset(raw, 0, sizeof raw);
	for (int id = 0; id < 8; id++) oled_raw(id, raw);
	for (int pg = 0; pg < 4; pg++) for (int x = 0; x < 64; x++) raw[pg * 128 + x] = 0xFF;
	oled_raw(0, raw);                                        /* Q-Link 1: left half */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) raw[x] = 0x01;
	oled_raw(1, raw);                                        /* Q-Link 2: bit 0 of page 0 */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) raw[x] = 0x80;
	oled_raw(2, raw);                                        /* Q-Link 3: bit 7 of page 0 */
	memset(raw, 0, sizeof raw);
	for (int pg = 0; pg < 4; pg++) raw[pg * 128] = 0xFF;
	oled_raw(3, raw);                                        /* Q-Link 4: column 0 */
	drain(P_PUB);
	say("%s", "STEP 2: Q-Link 1 left half white; Q-Links 2 and 3 a thin line each; Q-Link 4 a line at the left edge");
	pump(2000);
	ask("Q-Link 1's screen: is the LEFT half white, the right half dark?");
	ask("Q-Link 2's screen: is there a thin line at the very TOP edge?");
	ask("Q-Link 3's screen: is there a thin line at the very TOP edge?");
	ask("Q-Link 4's screen: is there a thin vertical line at the LEFT edge?");

	unsigned char off[192];
	memset(off, 0, sizeof off); pads_all65(off); oled_white_all(0); drain(P_PUB);
	say("%s", "check 9 done; pads and screens off. MPC restarts now");
}

/* A full-area OLED frame (id 0 31 0 127) whose 586 packed data bytes are given as they go on the wire. */
#define OLED_PACKED 586
#define OLED_MSG 599                                      /* 7 header bytes + id 0 31 0 127 + 586 + F7 */
static int oled_frame(int id, const unsigned char packed[OLED_PACKED], unsigned char *m)
{
	unsigned char d[5 + OLED_PACKED];
	d[0] = (unsigned char)id; d[1] = 0; d[2] = 31; d[3] = 0; d[4] = 127;
	memcpy(d + 5, packed, OLED_PACKED);
	return akai(m, 0x0B, d, 5 + OLED_PACKED);
}

static void oled_packed(int id, const unsigned char packed[OLED_PACKED])
{
	unsigned char m[620];
	send_bytes(out_port, m, oled_frame(id, packed, m));
}

static void check10_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	unsigned char pk[OLED_PACKED], raw[512];
	double t0 = now_s();
	printf("\n=== CHECK 10: eight OLED test patterns held for photos (full-area frames only) ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	out_port = P_PUB;
	say("%s", "waiting 20 s (past the early clear); nothing to do");
	while (now_s() - t0 < 20.0) pump(200);

	memset(pk, 0, sizeof pk); pk[0] = 0x01; oled_packed(0, pk);
	memset(pk, 0, sizeof pk); pk[0] = 0x7F; oled_packed(1, pk);
	memset(pk, 0, sizeof pk); memset(pk, 0x7F, 8); oled_packed(2, pk);
	memset(pk, 0x01, sizeof pk); oled_packed(3, pk);
	memset(pk, 0x40, sizeof pk); oled_packed(4, pk);
	memset(pk, 0, sizeof pk); memset(pk, 0x7F, OLED_PACKED / 8); oled_packed(5, pk);
	for (int i = 0; i < OLED_PACKED; i++) pk[i] = (unsigned char)(i & 0x7F);
	oled_packed(6, pk);
	/* Q-Link 8 through the pixel encoder, assuming bit 0 = top pixel of a page byte */
	memset(raw, 0, sizeof raw);
	for (int x = 0; x < 128; x++) { raw[x] |= 0x01; raw[3 * 128 + x] |= 0x80; }
	for (int pg = 0; pg < 4; pg++) { raw[pg * 128] = 0xFF; raw[pg * 128 + 127] = 0xFF; }
	for (int y = 0; y < 32; y++) raw[(y / 8) * 128 + y] |= (unsigned char)(1 << (y % 8));
	oled_raw(7, raw);
	drain(P_PUB);
	printf("%9.3f >>> PATTERNS (wire bytes after the header id 0 31 0 127, 586 packed bytes each):\n", now_s());
	printf("   Q-Link 1: byte 0 = 0x01, the rest 0x00 (one bit)\n");
	printf("   Q-Link 2: byte 0 = 0x7F, the rest 0x00\n");
	printf("   Q-Link 3: bytes 0-7 = 0x7F, the rest 0x00\n");
	printf("   Q-Link 4: every byte 0x01\n");
	printf("   Q-Link 5: every byte 0x40\n");
	printf("   Q-Link 6: the first 73 bytes (1/8) 0x7F, the rest 0x00\n");
	printf("   Q-Link 7: byte i = i & 0x7F (a ramp)\n");
	printf("   Q-Link 8: through the pixel encoder: a 1-pixel border and a diagonal from the top-left corner\n");
	say("%s", "HOLD: take photos of all eight screens now; nothing more is sent for 3 minutes (Claude can end it sooner)");
	while (now_s() - t0 < 200.0) pump(500);
	oled_white_all(0);
	say("%s", "check 10 done; screens blank. MPC restarts now");
}

/* The OLED encoding, from the owner's photos of checks 10 and 11: the 512 page bytes of a 128x32 OLED as on
 * SSD1306 displays (page p = rows 8p..8p+7, 128 columns per page, bit 0 = top row; page 0 first) are concatenated
 * most significant bit first into one bit stream, which is cut into 7-bit MIDI data bytes, most significant bit
 * first: 4096 bits in 586 bytes, the last one padded with zeros. So stream bit k is pixel
 * x = (k / 8) % 128, y = (k / 1024) * 8 + 7 - k % 8, and goes to MIDI byte k / 7, bit 6 - k % 7.
 * pix[y][x] is 0 or 1. The reference for KERN; `load` sends with it. */
static void oled_encode(const unsigned char pix[32][128], unsigned char out[OLED_PACKED])
{
	memset(out, 0, OLED_PACKED);
	for (int k = 0; k < 4096; k++)
		if (pix[(k / 1024) * 8 + 7 - k % 8][(k / 8) % 128])
			out[k / 7] |= (unsigned char)(1 << (6 - k % 7));
}

/* Check 11 only: the four candidate bit orders it drew. rows_top_first: row in the page k % 8, else 7 - k % 8;
 * lsb_first: stream bits fill a MIDI byte from bit 0 up, else from bit 6 down. The photos showed (0, 0) sharp,
 * which is oled_encode. */
static void oled_stream_encode(const unsigned char pix[32][128], int rows_top_first, int lsb_first,
			       unsigned char out[OLED_PACKED])
{
	memset(out, 0, OLED_PACKED);
	for (int k = 0; k < 4096; k++) {
		int x = (k / 8) % 128, r = rows_top_first ? k % 8 : 7 - k % 8, y = (k / 1024) * 8 + r;
		if (pix[y][x])
			out[k / 7] |= (unsigned char)(1 << (lsb_first ? k % 7 : 6 - k % 7));
	}
}

#ifdef SURF_TEST
static void oled_stream_decode(const unsigned char in[OLED_PACKED], int rows_top_first, int lsb_first,
			       unsigned char pix[32][128])
{
	for (int k = 0; k < 4096; k++) {
		int x = (k / 8) % 128, r = rows_top_first ? k % 8 : 7 - k % 8, y = (k / 1024) * 8 + r;
		pix[y][x] = (in[k / 7] >> (lsb_first ? k % 7 : 6 - k % 7)) & 1;
	}
}
#endif

static unsigned char pix_buf[32][128];

/* The orientation shape: a 1-pixel border, a diagonal from the top-left, a filled 5x5 block in the top-left corner
 * and a 3-pixel tick near the bottom-right: crisp only in the right variant. */
static void shape_orient(void)
{
	memset(pix_buf, 0, sizeof pix_buf);
	for (int x = 0; x < 128; x++) { pix_buf[0][x] = 1; pix_buf[31][x] = 1; }
	for (int y = 0; y < 32; y++) { pix_buf[y][0] = 1; pix_buf[y][127] = 1; pix_buf[y][y] = 1; }
	for (int y = 2; y < 7; y++) for (int x = 2; x < 7; x++) pix_buf[y][x] = 1;
	for (int x = 118; x < 121; x++) pix_buf[27][x] = 1;
}

static void send_pix(int id, int top, int lsb)
{
	unsigned char pk[OLED_PACKED];
	oled_stream_encode(pix_buf, top, lsb, pk);
	oled_packed(id, pk);
}

static void check11_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	double t0 = now_s();
	printf("\n=== CHECK 11: bit-stream OLED encoder, held for photos (full-area frames only) ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	out_port = P_PUB;
	say("%s", "waiting 20 s (past the early clear); nothing to do");
	while (now_s() - t0 < 20.0) pump(200);

	shape_orient();
	send_pix(0, 1, 1);                                       /* A: rows top-first, MIDI bits LSB-first */
	send_pix(1, 1, 0);                                       /* B: rows top-first, MSB-first */
	send_pix(2, 0, 1);                                       /* C: rows bottom-first, LSB-first */
	send_pix(3, 0, 0);                                       /* D: rows bottom-first, MSB-first */
	memset(pix_buf, 0, sizeof pix_buf);
	for (int x = 0; x < 128; x++) pix_buf[0][x] = 1;
	send_pix(4, 1, 1);                                       /* row 0 (variant A) */
	memset(pix_buf, 0, sizeof pix_buf);
	for (int x = 0; x < 128; x++) pix_buf[31][x] = 1;
	send_pix(5, 1, 1);                                       /* row 31 (variant A) */
	memset(pix_buf, 0, sizeof pix_buf);
	for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) pix_buf[y][x] = (x + y) & 1;
	send_pix(6, 1, 1);                                       /* 1-pixel checkerboard (variant A) */
	memset(pix_buf, 0, sizeof pix_buf);
	for (int y = 0; y < 32; y++) for (int x = 0; x < 64; x++) pix_buf[y][x] = 1;
	send_pix(7, 1, 1);                                       /* left half (variant A) */
	drain(P_PUB);
	printf("%9.3f >>> SCREENS:\n", now_s());
	printf("   Q-Links 1-4: the same shape (border, diagonal from the top-left, filled square top-left, short tick\n"
	       "   near the bottom-right) in four encodings A B C D; the crisp one is right\n");
	printf("   Q-Link 5: line along the TOP edge; 6: line along the BOTTOM edge; 7: 1-pixel checkerboard; 8: left half\n");
	say("%s", "HOLD: take photos of all eight screens now; nothing more is sent for 3 minutes (Claude can end it sooner)");
	while (now_s() - t0 < 200.0) pump(500);
	oled_white_all(0);
	say("%s", "check 11 done; screens blank. MPC restarts now");
}

/* ---- load: does full OLED and pad traffic delay input? (A47) ----
 *
 * Six phases of LPH_SECS while the owner drums: no output; the 264-byte 65 pad repaint at 60 Hz; plus all eight
 * OLEDs as full-area frames (599 bytes, oled_encode) at 10, 30 and 60 Hz; no output again (drift check). The OLED
 * frames are staggered over the period (one OLED every 1 / (8 Hz) s), every frame differs from the previous one.
 * Output goes through a queue that is written without blocking, inside the same poll loop that reads input, so
 * a full kernel buffer never stops input from being read and time-stamped; send_bytes's poll on EAGAIN would. A
 * frame that would push the queue past LQ_CAP is skipped (coalesced) and counted. Blocking is the time the
 * kernel buffer stays full with bytes waiting. A phase stops early if one such stall reaches 200 ms or stalls of
 * 20 ms or more add up to 200 ms (a USB frame is 1 ms; the 60 Hz pad flood drained 264 bytes in about 1.1 ms
 * [V:S18]). The queue only ever holds whole messages and is always written out in full, so no message is cut. */

#define NLPH 7                                            /* phases at most */
static double lph_secs = 18.0;                            /* per phase */
static int nlph = 6;                                      /* phases in this run */
#define LQ_SIZE 16384
#define LQ_CAP 6000                                       /* bytes; about 25 ms at the measured 240 bytes per ms */
#define MAXIV 30000
#define MAXGP 4000

struct lstat {
	const char *name; int pad_hz; double oled_tot;        /* OLED frames per second, all 8 together */
	double dur; const char *stopped;
	long offered, bytes, writes, eagain, fulls, stalls20, oled_fr, oled_skip, pad_fr, pad_skip;
	double wsum, wmax, full_s, stall_max, stall20_s, busy_max, tail_s;
	long notes, at, qlink, reads, msgs;
	int niv, ngp;
};
static struct lstat lst[NLPH] = {
	{ .name = "0 baseline", .pad_hz = 0, .oled_tot = 0 },
	{ .name = "1 pads 60", .pad_hz = 60, .oled_tot = 0 },
	{ .name = "2 +OLED 10", .pad_hz = 60, .oled_tot = 80 },
	{ .name = "3 +OLED 30", .pad_hz = 60, .oled_tot = 240 },
	{ .name = "4 +OLED 60", .pad_hz = 60, .oled_tot = 480 },
	{ .name = "5 baseline", .pad_hz = 0, .oled_tot = 0 },
};
/* budget (A47 follow-up): total OLED frame rates below the link's limit, about 53 KB/s [V:S18] */
static const struct lstat lst_budget[NLPH] = {
	{ .name = "0 baseline", .pad_hz = 0, .oled_tot = 0 },
	{ .name = "1 pads 60", .pad_hz = 60, .oled_tot = 0 },
	{ .name = "2 +OLED 1/s", .pad_hz = 60, .oled_tot = 1 },
	{ .name = "3 +OLED 4/s", .pad_hz = 60, .oled_tot = 4 },
	{ .name = "4 +OLED 8/s", .pad_hz = 60, .oled_tot = 8 },
	{ .name = "5 +OLED 16/s", .pad_hz = 60, .oled_tot = 16 },
	{ .name = "6 baseline", .pad_hz = 0, .oled_tot = 0 },
};
static float liv[NLPH][MAXIV];                            /* ms between pressure messages of one held pad */
static float lgp[NLPH][MAXGP];                            /* ms from a pad's note-on to its first pressure message */
static int lcur = -1;                                     /* the phase being measured, -1 between phases */
static struct { int held, got; double t_on, t_at; } lpad[128];

static long load_rate(const struct lstat *s) { return s->pad_hz * PADS65_LEN + (long)(s->oled_tot * OLED_MSG); }

/* Input statistics, with the time stamp of the read() that delivered the message. Pad state is tracked between
 * phases too; only counts and times inside a phase are kept. */
static void load_rx(int p, unsigned hi, unsigned ch, const unsigned char *m)
{
	struct lstat *s = lcur >= 0 ? &lst[lcur] : NULL;
	if (s) s->msgs++;
	if (p != P_PUB)
		return;
	if (ch == 9 && hi == 0x90) {
		if (s) s->notes++;
		lpad[m[1]].held = 1; lpad[m[1]].got = 0; lpad[m[1]].t_on = rx_t; lpad[m[1]].t_at = -1;
	} else if (ch == 9 && hi == 0x80) {
		lpad[m[1]].held = 0;
	} else if (ch == 9 && hi == 0xA0) {
		if (s) s->at++;
		if (!lpad[m[1]].held || !m[2]) {                    /* the 0 before the note-off ends the stream */
			lpad[m[1]].t_at = -1;
			return;
		}
		if (s && !lpad[m[1]].got && s->ngp < MAXGP)
			lgp[lcur][s->ngp++] = (float)((rx_t - lpad[m[1]].t_on) * 1000);
		else if (s && lpad[m[1]].t_at >= 0 && s->niv < MAXIV)
			liv[lcur][s->niv++] = (float)((rx_t - lpad[m[1]].t_at) * 1000);
		lpad[m[1]].got = 1;
		lpad[m[1]].t_at = rx_t;
	} else if (ch == 0 && hi == 0xB0 && m[1] >= 0x10 && m[1] <= 0x17) {
		if (s) s->qlink++;
	}
}

/* The output queue: whole messages only. */
static unsigned char lq[LQ_SIZE];
static int lq_off, lq_len;
static double lq_full_since = -1;                         /* the kernel buffer has been full since then */

static int lq_push(const unsigned char *m, int n)
{
	if (lq_len + n > LQ_CAP)
		return 0;
	if (lq_off + lq_len + n > LQ_SIZE) { memmove(lq, lq + lq_off, lq_len); lq_off = 0; }
	memcpy(lq + lq_off + lq_len, m, n);
	lq_len += n;
	return 1;
}

/* Hands queued bytes to the kernel without blocking; s == NULL between phases. Returns -1 on a write error. */
static int lq_write(struct lstat *s)
{
	if (!lq_len)
		return 0;
	double t = now_s();
	ssize_t w = write(fd[P_PUB], lq + lq_off, lq_len);
	double t1 = now_s();
	if (w < 0 && errno != EAGAIN) { printf("   write Public: %s\n", strerror(errno)); return -1; }
	if (s) { s->writes++; s->wsum += t1 - t; if (t1 - t > s->wmax) s->wmax = t1 - t; }
	if (w < 0) {
		eagain++;
		if (s) s->eagain++;
	} else {
		lq_off += w; lq_len -= w;
		if (s) s->bytes += w;
		if (w > 0 && lq_full_since >= 0) {
			double d = t1 - lq_full_since;
			if (s) {
				s->full_s += d;
				if (d > s->stall_max) s->stall_max = d;
				if (d >= 0.020) { s->stalls20++; s->stall20_s += d; }
			}
			lq_full_since = -1;
		}
	}
	if (lq_len && lq_full_since < 0) {                      /* partial write or EAGAIN: the kernel buffer is full */
		lq_full_since = t1;
		if (s) s->fulls++;
	}
	if (!lq_len)
		lq_off = 0;
	return 0;
}

/* Reads every input port that poll reported ready; -1 if a port reports an error. */
static int load_read(const struct pollfd *pf, struct lstat *s)
{
	for (int p = 0; p < NPORT; p++) {
		if (pf[p].revents & (POLLERR | POLLHUP | POLLNVAL)) { printf("   %s: poll error\n", port_name[p]); return -1; }
		if (!(pf[p].revents & POLLIN))
			continue;
		unsigned char buf[512];
		ssize_t n = read(fd[p], buf, sizeof buf);
		rx_t = now_s();
		if (s && n > 0) s->reads++;
		for (ssize_t i = 0; i < n; i++)
			feed(p, buf[i]);
	}
	return 0;
}

static unsigned char lpix[32][128];

/* The n-th frame of OLED id: a 4-pixel bar that moves 2 pixels per frame, so no two frames in a row are equal. */
static void load_oled(int id, long n, unsigned char pk[OLED_PACKED])
{
	memset(lpix, 0, sizeof lpix);
	int x0 = (int)((n * 2 + 16 * id) % 128);
	for (int y = 0; y < 32; y++)
		for (int x = x0; x < x0 + 4; x++)
			lpix[y][x % 128] = 1;
	oled_encode(lpix, pk);
}

/* The f-th pad frame: a white column that moves every 4 frames; its red changes every frame. */
static void load_pads(long f, unsigned char rgb[192])
{
	memset(rgb, 0, 192);
	for (int r = 0; r < 8; r++) {
		int i = r * 8 + (int)(f / 4) % 8;
		rgb[3 * i] = (unsigned char)(127 - f % 16); rgb[3 * i + 1] = 127; rgb[3 * i + 2] = 127;
	}
}

/* Writes the rest of the queue (at most 2 s, input still read), then drains; returns -1 if output is stuck. */
static int load_flush(struct lstat *s)
{
	double t = now_s(), end = t + 2.0;
	while (lq_len && now_s() < end) {
		struct pollfd pf[NPORT];
		for (int p = 0; p < NPORT; p++)
			pf[p] = (struct pollfd){ fd[p], POLLIN | (p == P_PUB ? POLLOUT : 0), 0 };
		if (poll(pf, NPORT, 10) > 0 && load_read(pf, NULL) < 0)
			return -1;
		if (lq_write(NULL) < 0)
			return -1;
	}
	if (lq_len) {
		printf("   OUTPUT STUCK: %d bytes still queued 2 s after the phase\n", lq_len);
		return -1;
	}
	drain(P_PUB);
	s->tail_s = now_s() - t;
	return 0;
}

static int load_phase(int i)
{
	struct lstat *s = &lst[i];
	unsigned char m[620], rgb[192], pk[OLED_PACKED];
	long pf_n = 0, on[8] = { 0 };
	int oi = 0;
	for (int k = 0; k < 128; k++) { lpad[k].t_at = -1; lpad[k].got = 1; }   /* pads held at the start: no gap */
	double t = now_s(), start = t, end = t + lph_secs, next_pad = t, next_oled = t, awake = t;
	printf("%9.3f >>> PHASE %s: pads %d Hz, OLED frames %.0f/s in all, %ld bytes/s offered, %.0f s. KEEP DRUMMING\n", t, s->name,
	       s->pad_hz, s->oled_tot, load_rate(s), lph_secs);
	fflush(stdout);
	lcur = i;
	while ((t = now_s()) < end) {
		if (s->pad_hz && t >= next_pad) {
			load_pads(pf_n++, rgb);
			int n = pads65_frame(rgb, m);
			s->offered += n;
			if (lq_push(m, n)) s->pad_fr++; else s->pad_skip++;
			next_pad += 1.0 / s->pad_hz;
			if (next_pad < t - 0.1) next_pad = t;
		}
		if (s->oled_tot > 0 && t >= next_oled) {
			load_oled(oi, on[oi]++, pk);
			int n = oled_frame(oi, pk, m);
			s->offered += n;
			if (lq_push(m, n)) s->oled_fr++; else s->oled_skip++;
			oi = (oi + 1) % 8;
			next_oled += 1.0 / s->oled_tot;
			if (next_oled < t - 0.1) next_oled = t;
		}
		if (lq_write(s) < 0) goto fail;
		double wake = end;
		if (s->pad_hz && next_pad < wake) wake = next_pad;
		if (s->oled_tot > 0 && next_oled < wake) wake = next_oled;
		struct pollfd pf[NPORT];
		for (int p = 0; p < NPORT; p++)
			pf[p] = (struct pollfd){ fd[p], POLLIN | (p == P_PUB && lq_len ? POLLOUT : 0), 0 };
		double t2 = now_s(), dt = wake - t2;
		if (t2 - awake > s->busy_max) s->busy_max = t2 - awake;   /* time outside poll: input waits that long */
		if (dt < 0) dt = 0;
		struct timespec ts = { (time_t)dt, (long)((dt - (double)(time_t)dt) * 1e9) };
		int r = ppoll(pf, NPORT, &ts, NULL);
		awake = now_s();
		if (r > 0 && load_read(pf, s) < 0) goto fail;
		if (r > 0 && (pf[P_PUB].revents & POLLOUT) && lq_write(s) < 0) goto fail;
		if (lq_full_since >= 0 && now_s() - lq_full_since >= 0.2) { s->stopped = "one stall reached 200 ms"; break; }
		if (s->stall20_s >= 0.2) { s->stopped = "stalls of 20 ms or more add up to 200 ms"; break; }
	}
	lcur = -1;
	s->dur = now_s() - start;
	if (s->stopped)
		printf("%9.3f >>> PHASE %s STOPPED EARLY after %.1f s: %s\n", now_s(), s->name, s->dur, s->stopped);
	if (load_flush(s) < 0)
		return -1;
	printf("   %s: %ld bytes/s sent, %ld OLED frames (%ld skipped), %ld pad frames (%ld skipped), kernel buffer full "
	       "%.1f %% of the time; %ld note-ons, %ld pressure messages\n", s->name, (long)(s->bytes / s->dur),
	       s->oled_fr, s->oled_skip, s->pad_fr, s->pad_skip, 100 * s->full_s / s->dur, s->notes, s->at);
	fflush(stdout);
	return 0;
fail:
	lcur = -1;
	s->dur = now_s() - start;
	s->stopped = "output error";
	return -1;
}

static int cmp_float(const void *a, const void *b)
{
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

/* q-quantile of a sorted array, -1 if empty */
static double pct(const float *a, int n, double q) { return n ? a[(int)(q * (n - 1) + 0.5)] : -1; }

/* phase i minus phase 0 at quantile q; nan if either has no data */
static double dpct(const float *a, int na, const float *b, int nb, double q)
{
	return na && nb ? pct(a, na, q) - pct(b, nb, q) : NAN;
}

static void load_summary(int done)
{
	printf("\n=== LOAD SUMMARY: relative to the baselines (phases 0 and 5); the drumming is not repeatable ===\n");
	printf("OUTPUT  phase        secs  offered B/s  sent B/s  OLED fr/skip  pad fr/skip  write us mean/max  EAGAIN"
	       "  full %%  stall max ms  stalls>=20ms n/ms  drained ms  loop busy max ms\n");
	for (int i = 0; i < done; i++) {
		struct lstat *s = &lst[i];
		printf("OUTPUT  %-11s %5.1f  %11ld  %8ld  %6ld/%-5ld  %5ld/%-5ld  %8.0f/%-8.0f  %6ld  %6.1f  %12.2f  %8ld/%-7.0f  %10.1f  %16.2f%s\n",
		       s->name, s->dur, load_rate(s), (long)(s->bytes / s->dur), s->oled_fr, s->oled_skip, s->pad_fr,
		       s->pad_skip, s->writes ? 1e6 * s->wsum / s->writes : 0.0, 1e6 * s->wmax, s->eagain,
		       100 * s->full_s / s->dur, 1000 * s->stall_max, s->stalls20, 1000 * s->stall20_s, 1000 * s->tail_s,
		       1000 * s->busy_max, s->stopped ? "  STOPPED EARLY" : "");
	}
	printf("INPUT   phase        notes  pressure/s  Q-Link CCs  msgs/read  pressure gap ms p50/p90/p99/max (n)  "
	       "gap<5ms %%  note->pressure ms p50/p90/max (n)\n");
	for (int i = 0; i < done; i++) {
		struct lstat *s = &lst[i];
		qsort(liv[i], s->niv, sizeof(float), cmp_float);
		qsort(lgp[i], s->ngp, sizeof(float), cmp_float);
		int fast = 0;
		for (int k = 0; k < s->niv; k++) if (liv[i][k] < 5) fast++;
		printf("INPUT   %-11s %6ld  %10.1f  %10ld  %9.2f  %6.1f/%6.1f/%6.1f/%7.1f (%5d)  %9.1f  %6.1f/%6.1f/%7.1f (%4d)\n",
		       s->name, s->notes, s->at / s->dur, s->qlink, s->reads ? (double)s->msgs / s->reads : 0.0,
		       pct(liv[i], s->niv, .5), pct(liv[i], s->niv, .9), pct(liv[i], s->niv, .99), pct(liv[i], s->niv, 1),
		       s->niv, s->niv ? 100.0 * fast / s->niv : -1.0, pct(lgp[i], s->ngp, .5), pct(lgp[i], s->ngp, .9),
		       pct(lgp[i], s->ngp, 1), s->ngp);
	}
	printf("DELTA   phase        vs phase 0: pressure gap p50/p90/p99 ms   note->pressure p50/p90 ms   pressure/s ratio\n");
	struct lstat *b = &lst[0];
	for (int i = 1; i < done; i++) {
		struct lstat *s = &lst[i];
		printf("DELTA   %-11s %+10.1f/%+6.1f/%+6.1f %22.1f/%+6.1f %22.2f\n", s->name,
		       dpct(liv[i], s->niv, liv[0], b->niv, .5), dpct(liv[i], s->niv, liv[0], b->niv, .9),
		       dpct(liv[i], s->niv, liv[0], b->niv, .99), dpct(lgp[i], s->ngp, lgp[0], b->ngp, .5),
		       dpct(lgp[i], s->ngp, lgp[0], b->ngp, .9), b->at ? (s->at / s->dur) / (b->at / b->dur) : NAN);
	}
	printf("   pressure gap: between two pressure messages of one held pad (the MCU sends on change, at most every 10 ms\n"
	       "   [V:S18]); gaps under 5 ms mean messages arrived bunched. -1 or nan: no data. Host-side time stamps\n"
	       "   taken after read(); no absolute latency.\n");
}

static void load_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	double t0 = now_s();
	int done = 0, ok = 1;
	printf("\n=== LOAD: does full OLED and pad traffic delay input? (A47; full-area OLED frames only) ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	out_port = P_PUB;
	say("%s", "waiting 20 s (past the early clear). Get ready: from GO until LOAD DONE (about 2-2.5 minutes) drum on the "
		  "pads WITHOUT A BREAK, the same way throughout: hits with both hands, and every few seconds HOLD one pad "
		  "about 1 s pressing harder and softer; turn a Q-Link now and then. Pads and screens will flicker");
	while (now_s() - t0 < 20.0) pump(200);
	say("%s", "GO: start drumming now and keep going until LOAD DONE");
	quiet = 1;
	pump(3000);
	rx_hook = load_rx;
	for (int i = 0; i < nlph && ok; i++) {
		if (load_phase(i) < 0) ok = 0;
		done = i + 1;
	}
	rx_hook = NULL;
	quiet = 0;
	say("%s", "LOAD DONE: stop drumming");
	load_summary(done);
	if (!ok) {
		say("%s", "output failed or stuck: nothing more is sent (no blanking). MPC restarts now; if the OLEDs or pads "
			  "stay dark in MPC, power-cycle the Force (R22)");
		return;
	}
	unsigned char off[192];
	memset(off, 0, sizeof off); pads_all65(off); oled_white_all(0); drain(P_PUB);
	say("%s", "load done; pads and screens off. MPC restarts now");
}

#ifdef SURF_TEST
/* PC test of the encoder: oled_encode equals the page-byte description and check 11's variant D; every variant
 * decodes back to the same pixels; check 10's patterns decode as photographed. */
int surf_test(void)
{
	unsigned char pk[OLED_PACKED], pk2[OLED_PACKED], back[32][128], page[512];
	int bad = 0;
	shape_orient();
	oled_encode(pix_buf, pk);
	oled_stream_encode(pix_buf, 0, 0, pk2);
	if (memcmp(pk, pk2, OLED_PACKED)) { printf("oled_encode differs from variant D\n"); bad++; }
	memset(page, 0, sizeof page);
	for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (pix_buf[y][x]) page[(y / 8) * 128 + x] |= (unsigned char)(1 << (y % 8));
	memset(pk2, 0, sizeof pk2);
	for (int k = 0; k < 4096; k++) if ((page[k / 8] >> (7 - k % 8)) & 1) pk2[k / 7] |= (unsigned char)(1 << (6 - k % 7));
	if (memcmp(pk, pk2, OLED_PACKED)) { printf("oled_encode differs from SSD1306 pages, MSB-first stream\n"); bad++; }
	for (int v = 0; v < 4; v++) {
		oled_stream_encode(pix_buf, v & 1, v >> 1, pk);
		oled_stream_decode(pk, v & 1, v >> 1, back);
		if (memcmp(back, pix_buf, sizeof back)) { printf("variant %d: round trip FAILED\n", v); bad++; }
		for (int i = 0; i < OLED_PACKED; i++) if (pk[i] & 0x80) { printf("variant %d: byte > 0x7F\n", v); bad++; break; }
	}
	memset(pk, 0, sizeof pk); memset(pk, 0x7F, OLED_PACKED / 8);
	oled_stream_decode(pk, 0, 0, back);
	int lit = 0, maxx = -1, maxy = -1;
	for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (back[y][x]) { lit++; if (x > maxx) maxx = x; if (y > maxy) maxy = y; }
	printf("check 10 Q-Link 6 decodes to %d pixels, x 0-%d, y 0-%d (photo: top bar, left half)\n", lit, maxx, maxy);
	memset(pk, 0, sizeof pk); memset(pk, 0x7F, 8);
	oled_stream_decode(pk, 0, 0, back);
	lit = 0; maxx = maxy = -1;
	for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) if (back[y][x]) { lit++; if (x > maxx) maxx = x; if (y > maxy) maxy = y; }
	printf("check 10 Q-Link 3 decodes to %d pixels, x 0-%d, y 0-%d (photo: small square top-left)\n", lit, maxx, maxy);

	/* load's frame builders: full-area OLED messages of 599 bytes, the 65 repaint of 264, frames that change */
	static const unsigned char ohdr[] = { 0xF0, 0x47, 0x00, 0x40, 0x0B, 0x04, 0x4F, 0x00, 0x00, 0x1F, 0x00, 0x7F };
	unsigned char m[620], m2[620], rgb[192];
	for (int id = 0; id < 8; id++) {
		load_oled(id, 5, pk);
		int n = oled_frame(id, pk, m);
		if (n != OLED_MSG || m[n - 1] != 0xF7 || m[7] != id || memcmp(m, ohdr, 7) || memcmp(m + 8, ohdr + 8, 4)) {
			printf("OLED %d: frame %d bytes or header wrong\n", id, n); bad++;
		}
		for (int i = 1; i < n - 1; i++) if (m[i] & 0x80) { printf("OLED %d: data byte > 0x7F\n", id); bad++; break; }
		load_oled(id, 6, pk2);
		if (!memcmp(pk, pk2, OLED_PACKED)) { printf("OLED %d: frames 5 and 6 equal\n", id); bad++; }
		oled_stream_decode(pk, 0, 0, back);
		lit = 0;
		for (int y = 0; y < 32; y++) for (int x = 0; x < 128; x++) lit += back[y][x];
		if (lit != 4 * 32) { printf("OLED %d: bar decodes to %d pixels, not 128\n", id, lit); bad++; }
	}
	load_pads(0, rgb);
	int n = pads65_frame(rgb, m);
	load_pads(1, rgb);
	int n2 = pads65_frame(rgb, m2);
	if (n != PADS65_LEN || n2 != PADS65_LEN || m[4] != 0x65 || m[n - 1] != 0xF7 || !memcmp(m, m2, n)) {
		printf("pad frame: %d bytes, or frames 0 and 1 equal\n", n); bad++;
	}
	printf("load frames: OLED %d bytes, pads %d bytes; offered bytes/s per phase:", OLED_MSG, PADS65_LEN);
	for (int i = 0; i < nlph; i++) printf(" %s %ld%s", lst[i].name, load_rate(&lst[i]), i < nlph - 1 ? "," : "\n");
	printf("%s\n", bad ? "FAIL" : "ok");
	return bad;
}
#endif

/* ---- open, info ---- */

static int open_ports(int card)
{
	char path[64];
	snprintf(path, sizeof path, "/dev/snd/controlC%d", card);
	int ctl = open(path, O_RDWR);
	if (ctl < 0) { perror(path); return -1; }
	snprintf(path, sizeof path, "/dev/snd/midiC%dD0", card);
	for (int p = 0; p < NPORT; p++) {
		int sub = p;
		ioctl(ctl, SNDRV_CTL_IOCTL_RAWMIDI_PREFER_SUBDEVICE, &sub);
		fd[p] = open(path, O_RDWR | O_NONBLOCK);
		if (fd[p] < 0) { printf("open %s subdevice %d: %s\n", path, p, strerror(errno)); close(ctl); return -1; }
		struct snd_rawmidi_info in = { 0 };
		in.stream = SNDRV_RAWMIDI_STREAM_INPUT;
		ioctl(fd[p], SNDRV_RAWMIDI_IOCTL_INFO, &in);
		printf("port %d (%s): subdevice %u '%s'\n", p, port_name[p], in.subdevice, (char *)in.subname);
		if ((int)in.subdevice != p) { printf("wrong subdevice; stopping\n"); close(ctl); return -1; }
	}
	close(ctl);
	return 0;
}

static int info(int card)
{
	char path[64];
	snprintf(path, sizeof path, "/dev/snd/controlC%d", card);
	int ctl = open(path, O_RDONLY);
	if (ctl < 0) { perror(path); return 1; }
	int dev = -1;
	while (ioctl(ctl, SNDRV_CTL_IOCTL_RAWMIDI_NEXT_DEVICE, &dev) == 0 && dev >= 0)
		for (int stream = 0; stream < 2; stream++)
			for (unsigned sub = 0;; sub++) {
				struct snd_rawmidi_info in = { 0 };
				in.device = dev; in.subdevice = sub; in.stream = stream;
				if (ioctl(ctl, SNDRV_CTL_IOCTL_RAWMIDI_INFO, &in) < 0)
					break;
				printf("device %d %s sub %u: '%s' / '%s', %u of %u free\n", dev, stream ? "in " : "out",
				       sub, (char *)in.name, (char *)in.subname, in.subdevices_avail, in.subdevices_count);
				if (sub + 1 >= in.subdevices_count)
					break;
			}
	close(ctl);
	return 0;
}


/* check 12 (2026-12-13): how the two button rows under the pads take colour. Plain LED CCs (0 / 1 / 3) left
 * them dark in M1 (the owner: "they need colour like the pads"). Each step sends one candidate and asks; the
 * owner answers on the top-left (yes) / top-right (no) pad. Candidates, from S4 / S10 naming the rows
 * COLUMN_PAD 0x60-0x67 and MUTE_PAD 0x29-0x30: (1) CC = the button's note with values above 3, as a colour
 * index; (2) the pads' 65 message with pad numbers 64-79; (3) the 65 message with the button's note as pad
 * number (0x60-0x67, 0x29-0x30: the second also names grid pads 41-48, which may light). Only the 65 message
 * and LED CCs, which MPC sends itself, go out; Public only, after the early clear. */
static void rows_cc(int value)
{
	for (int i = 0; i < 8; i++) {
		unsigned char a[3] = { 0xB0, (unsigned char)(0x60 + i), (unsigned char)value };
		unsigned char b[3] = { 0xB0, (unsigned char)(0x29 + i), (unsigned char)value };
		send_bytes(P_PUB, a, 3); send_bytes(P_PUB, b, 3);
	}
	drain(P_PUB);
}

static void rows_65(int base_sel, int base_assign, int on)
{
	/* select row red (lighter towards the right), assign row blue; on = 0 sends black */
	for (int i = 0; i < 8; i++) {
		pad_one(base_sel + i, on ? 0x7F : 0, on ? 8 * i : 0, 0);
		pad_one(base_assign + i, 0, on ? 8 * i : 0, on ? 0x7F : 0);
	}
	drain(P_PUB);
}

static void check12_session(void)
{
	static const unsigned char idreq[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	static const int vals[] = { 5, 9, 13, 21, 45, 64, 127 };
	double t0 = now_s();
	int r[16], n = 0;
	printf("\n=== CHECK 12: colour on the two button rows under the pads ===\n");
	send_bytes(P_PUB, idreq, sizeof idreq);
	out_port = P_PUB;
	say("%s", "waiting 20 s (past the early clear); nothing to do. Then watch the two rows under the pads");
	while (now_s() - t0 < 20.0) pump(200);

	for (unsigned k = 0; k < sizeof vals / sizeof vals[0]; k++) {
		char q[160];
		rows_cc(vals[k]);
		snprintf(q, sizeof q, "CC value %d on both rows: does EITHER row light (any colour)?", vals[k]);
		printf("%9.3f >>> step 1.%u: CC = button note, value %d\n", now_s(), k + 1, vals[k]);
		r[n++] = ask(q);
	}
	rows_cc(0);
	rows_65(64, 72, 1);
	printf("%9.3f >>> step 2: 65 message, pads 64-71 red, 72-79 blue\n", now_s());
	r[n++] = ask("65 pads 64-79: does the row under the pads light RED?");
	r[n++] = ask("65 pads 64-79: does the bottom row light BLUE?");
	r[n++] = ask("65 pads 64-79: did any GRID pad change colour?");
	rows_65(64, 72, 0);
	rows_65(0x60, 0x29, 1);
	printf("%9.3f >>> step 3: 65 message with the notes as pad numbers (0x60-0x67 red, 0x29-0x30 blue)\n", now_s());
	r[n++] = ask("65 with notes: does the row under the pads light RED?");
	r[n++] = ask("65 with notes: does the bottom row light BLUE?");
	r[n++] = ask("65 with notes: did any GRID pad light (blue, middle rows)?");
	rows_65(0x60, 0x29, 0);
	pads_black_single();
	printf("%9.3f >>> ANSWERS (1 yes, 0 no, -1 none):", now_s());
	for (int i = 0; i < n; i++) printf(" %d", r[i]);
	printf("\n");
	say("%s", "check 12 done; rows and pads sent black. MPC restarts now");
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	const char *cmd = argc > 1 ? argv[1] : "";
	int secs = 0, ai = 2;
	if (!strcmp(cmd, "dump")) {
		if (argc < 3) goto usage;
		secs = atoi(argv[2]);
		ai = 3;
	}
	const char *id = argc > ai ? argv[ai] : "Force";
	int card = card_index(id);
	if (card < 0) { fprintf(stderr, "no ALSA card with id '%s'\n", id); return 1; }
	printf("%s, card %s = %d\n", VERSION, id, card);

	if (!strcmp(cmd, "info"))
		return info(card);
	if (strcmp(cmd, "dump") && strcmp(cmd, "run") && strcmp(cmd, "resume") && strcmp(cmd, "out") && strcmp(cmd, "check") && strcmp(cmd, "check2") && strcmp(cmd, "check3") && strcmp(cmd, "check4") && strcmp(cmd, "check5") && strcmp(cmd, "check6") && strcmp(cmd, "check7") && strcmp(cmd, "check8") && strcmp(cmd, "check9") && strcmp(cmd, "check10") && strcmp(cmd, "check11") && strcmp(cmd, "check12") && strcmp(cmd, "load") && strcmp(cmd, "budget"))
		goto usage;
	if (open_ports(card) < 0)
		return 1;
	if (!strcmp(cmd, "dump")) { seen_reset("dump"); pump(secs * 1000); seen_print(); }
	if (!strcmp(cmd, "run")) input_session();
	if (!strcmp(cmd, "run") || !strcmp(cmd, "resume")) input_session_rest();
	if (!strcmp(cmd, "check")) check_session();
	else if (!strcmp(cmd, "check2")) check2_session();
	else if (!strcmp(cmd, "check3")) check3_session();
	else if (!strcmp(cmd, "check4")) check4_session();
	else if (!strcmp(cmd, "check5")) check5_session();
	else if (!strcmp(cmd, "check6")) check6_session();
	else if (!strcmp(cmd, "check7")) check7_session();
	else if (!strcmp(cmd, "check8")) check8_session();
	else if (!strcmp(cmd, "check9")) check9_session();
	else if (!strcmp(cmd, "check10")) check10_session();
	else if (!strcmp(cmd, "check11")) check11_session();
	else if (!strcmp(cmd, "check12")) check12_session();
	else if (!strcmp(cmd, "load")) load_session();
	else if (!strcmp(cmd, "budget")) {
		memcpy(lst, lst_budget, sizeof lst);
		nlph = 7; lph_secs = 20.0;
		printf("\n=== BUDGET: the load test at total OLED frame rates of 1, 4, 8 and 16 per second (A47) ===\n");
		load_session();
	}
	else if (strcmp(cmd, "dump")) {                 /* the output tests on Public, then on Private */
		out_port = P_PUB;
		output_session();
		out_port = P_PRIV;
		output_session();
	}
	printf("\n%9.3f done\n", now_s());
	return 0;
usage:
	fprintf(stderr, "usage: kern-surf info|run|resume|out|check|check2|check3|check4|check5|check6|check7|check8|check9|check10|check11|check12|load|budget [CARD] | kern-surf dump SECS [CARD]\n");
	return 2;
}
