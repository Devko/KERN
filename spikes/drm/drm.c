/*
 * SPIKE (M1): kern-drm. Can a KERN process with MPC stopped become DRM master on card0, set the mode on
 * DSI-1, and draw through GBM/EGL/GLES with the Force's own Mesa, loaded at run time from the root
 * filesystem? At what vsync interval and frame time? What ranges does the touchscreen report (A31)?
 *
 *   kern-drm info               read-only: DRM nodes, connectors, modes, CRTCs, encoders, planes,
 *                               properties, caps; whether this process is master; touch ranges. No
 *                               master request, no mode set, no Mesa. Safe with MPC running.
 *   kern-drm gl [node] [frames] Mesa on the panfrost render node (default /dev/dri/renderD128): EGL/GL
 *                               strings, a shader, GPU frame times with glFinish. No card0, no display,
 *                               no master. MPC keeps running; this is the first use of the GPU on the
 *                               device, so it needs the owner's go-ahead.
 *   kern-drm draw [frames] [hold_s] [touch_s]
 *   kern-drm touch [timeout_s]   guided touch: 5 targets by CPU, 5 by GPU, then 2 and 5 fingers; mapping derived
 *                               INVASIVE, needs acvs stopped (drm.sh does that): master on card0, mode
 *                               set with a CPU dumb buffer, rotated test patterns, dumb-buffer flip timing;
 *                               then GBM/EGL/GLES on card0 (Mesa's kmsro: rockchip display + panfrost),
 *                               clear frames, the same patterns drawn by the GPU, frame and vsync timing;
 *                               then touch capture while corner targets show.
 *
 * Links only libc and libdl: libgbm, libEGL and libGLESv2 are dlopen'ed from the device, DRM goes through
 * the kernel's ioctls (libdrm's copy of the UAPI headers, no libdrm). Every line carries CLOCK_MONOTONIC
 * seconds, which on the Force matches /proc/uptime as drm.sh logs it.
 *
 * Environment: KERN_DRM_CARD (default /dev/dri/card0), KERN_DRM_LIBDIR (searched before /usr/lib).
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <link.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <linux/input.h>

#include <drm.h>
#include <drm_fourcc.h>
#include <drm_mode.h>

#define EGL_NO_X11
#define MESA_EGL_NO_X11_HEADERS
#include <gbm.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define U64P(p) ((uint64_t)(uintptr_t)(p))

/* ------------------------------------------------------------------------------------------- log */

static double mono(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void lg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void lg(const char *fmt, ...)
{
	va_list ap;
	printf("[%.6f] ", mono());
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
}

static void on_signal(int sig)
{
	char msg[96];
	int n = snprintf(msg, sizeof msg, "[%.6f] signal %d (%s): exit; the kernel drops master and buffers\n",
			 mono(), sig, sig == SIGALRM ? "time limit" : "stop");
	if (n > 0) {
		ssize_t w = write(1, msg, (size_t)n);
		(void)w;
	}
	_exit(3);
}

static void sleep_s(double s)
{
	struct timespec ts = {(time_t)s, (long)((s - (double)(time_t)s) * 1e9)};
	while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
	}
}

static int xioctl(int fd, unsigned long req, void *arg)
{
	int r;
	do
		r = ioctl(fd, req, arg);
	while (r == -1 && (errno == EINTR || errno == EAGAIN));
	return r;
}

/* ----------------------------------------------------------------------------------------- stats */

struct series {
	const char *name;
	double *v;
	int n, cap;
};

static void series_init(struct series *s, const char *name, int cap)
{
	s->name = name;
	s->v = calloc((size_t)cap, sizeof(double));
	s->n = 0;
	s->cap = s->v ? cap : 0;
}

static void series_add(struct series *s, double x)
{
	if (s->n < s->cap)
		s->v[s->n++] = x;
}

static int cmp_d(const void *a, const void *b)
{
	const double x = *(const double *)a, y = *(const double *)b;
	return x < y ? -1 : x > y;
}

/* Prints n, mean, min, p50, p99, max in milliseconds (values are seconds). */
static void series_report(const char *tag, struct series *s)
{
	if (s->n == 0) {
		lg("%s %s: no samples", tag, s->name);
		return;
	}
	double *c = malloc((size_t)s->n * sizeof(double));
	if (!c)
		return;
	memcpy(c, s->v, (size_t)s->n * sizeof(double));
	qsort(c, (size_t)s->n, sizeof(double), cmp_d);
	double sum = 0;
	for (int i = 0; i < s->n; i++)
		sum += c[i];
	const int i99 = (int)(0.99 * (s->n - 1) + 0.5);
	lg("%s %s: n %d mean %.3f ms min %.3f p50 %.3f p99 %.3f max %.3f", tag, s->name, s->n,
	   1e3 * sum / s->n, 1e3 * c[0], 1e3 * c[s->n / 2], 1e3 * c[i99], 1e3 * c[s->n - 1]);
	free(c);
}

static void series_free(struct series *s)
{
	free(s->v);
	s->v = NULL;
	s->n = s->cap = 0;
}

/* ------------------------------------------------------------------------------------ DRM: names */

static const char *conn_type_name(uint32_t t)
{
	static const char *const n[] = {"Unknown", "VGA",	"DVI-I", "DVI-D",	"DVI-A", "Composite",
					"SVIDEO",  "LVDS",	"Component", "DIN",	"DP",	 "HDMI-A",
					"HDMI-B",  "TV",	"eDP",	 "Virtual", "DSI",	 "DPI",
					"WRITEBACK", "SPI",	"USB"};
	return t < ARRAY_LEN(n) ? n[t] : "?";
}

static const char *enc_type_name(uint32_t t)
{
	static const char *const n[] = {"NONE", "DAC", "TMDS", "LVDS", "TVDAC", "VIRTUAL", "DSI", "DPMST", "DPI"};
	return t < ARRAY_LEN(n) ? n[t] : "?";
}

static void fourcc_str(uint32_t f, char out[5])
{
	for (int i = 0; i < 4; i++) {
		const char c = (char)((f >> (8 * i)) & 0xff);
		out[i] = (c >= 32 && c < 127) ? c : '?';
	}
	out[4] = 0;
}

static void log_mode(const char *tag, const struct drm_mode_modeinfo *m)
{
	const double hz = (m->htotal && m->vtotal) ? 1e3 * m->clock / ((double)m->htotal * m->vtotal) : 0;
	lg("%s mode \"%.32s\" %ux%u vrefresh %u (%.3f Hz exact) clock %u kHz h %u %u %u %u v %u %u %u %u "
	   "flags 0x%x type 0x%x%s",
	   tag, m->name, m->hdisplay, m->vdisplay, m->vrefresh, hz, m->clock, m->hdisplay, m->hsync_start,
	   m->hsync_end, m->htotal, m->vdisplay, m->vsync_start, m->vsync_end, m->vtotal, m->flags, m->type,
	   (m->type & DRM_MODE_TYPE_PREFERRED) ? " (preferred)" : "");
}

/* ------------------------------------------------------------------------------ DRM: properties */

static void log_props(int fd, uint32_t obj_id, uint32_t obj_type, const char *tag)
{
	struct drm_mode_obj_get_properties op = {.obj_id = obj_id, .obj_type = obj_type};
	if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &op) == -1) {
		lg("%s properties: %s", tag, strerror(errno));
		return;
	}
	const uint32_t n = op.count_props;
	uint32_t *ids = calloc(n + 1, sizeof *ids);
	uint64_t *vals = calloc(n + 1, sizeof *vals);
	if (!ids || !vals)
		goto out;
	op.props_ptr = U64P(ids);
	op.prop_values_ptr = U64P(vals);
	op.count_props = n;
	if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &op) == -1)
		goto out;
	for (uint32_t i = 0; i < n && i < op.count_props; i++) {
		struct drm_mode_get_property p = {.prop_id = ids[i]};
		if (xioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) == -1)
			continue;
		const int is_enum = (p.flags & (DRM_MODE_PROP_ENUM | DRM_MODE_PROP_BITMASK)) != 0;
		struct drm_mode_property_enum *en = NULL;
		uint64_t *pv = NULL;
		if (is_enum && p.count_enum_blobs)
			en = calloc(p.count_enum_blobs, sizeof *en);
		if (p.count_values)
			pv = calloc(p.count_values, sizeof *pv);
		struct drm_mode_get_property q = {.prop_id = ids[i],
						  .count_values = pv ? p.count_values : 0,
						  .count_enum_blobs = en ? p.count_enum_blobs : 0,
						  .values_ptr = U64P(pv),
						  .enum_blob_ptr = U64P(en)};
		char desc[512];
		int off = 0;
		desc[0] = 0;
		if (xioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &q) == 0) {
			if ((p.flags & DRM_MODE_PROP_ENUM) && en) {
				for (uint32_t k = 0; k < q.count_enum_blobs && off < (int)sizeof desc - 40; k++)
					if (en[k].value == vals[i])
						off += snprintf(desc + off, sizeof desc - (size_t)off, " (%.32s)", en[k].name);
				off += snprintf(desc + off, sizeof desc - (size_t)off, " of {");
				for (uint32_t k = 0; k < q.count_enum_blobs && off < (int)sizeof desc - 40; k++)
					off += snprintf(desc + off, sizeof desc - (size_t)off, "%s%.32s", k ? "," : "",
							en[k].name);
				off += snprintf(desc + off, sizeof desc - (size_t)off, "}");
			} else if ((p.flags & DRM_MODE_PROP_BITMASK) && en) {
				off += snprintf(desc + off, sizeof desc - (size_t)off, " set {");
				int first = 1;
				for (uint32_t k = 0; k < q.count_enum_blobs && off < (int)sizeof desc - 40; k++)
					if (en[k].value < 64 && (vals[i] >> en[k].value) & 1) {
						off += snprintf(desc + off, sizeof desc - (size_t)off, "%s%.32s",
								first ? "" : ",", en[k].name);
						first = 0;
					}
				off += snprintf(desc + off, sizeof desc - (size_t)off, "} of {");
				for (uint32_t k = 0; k < q.count_enum_blobs && off < (int)sizeof desc - 40; k++)
					off += snprintf(desc + off, sizeof desc - (size_t)off, "%s%.32s", k ? "," : "",
							en[k].name);
				off += snprintf(desc + off, sizeof desc - (size_t)off, "}");
			} else if ((p.flags & DRM_MODE_PROP_RANGE) && pv && q.count_values >= 2) {
				off += snprintf(desc + off, sizeof desc - (size_t)off, " range %llu..%llu",
						(unsigned long long)pv[0], (unsigned long long)pv[1]);
			} else if (p.flags & DRM_MODE_PROP_BLOB) {
				off += snprintf(desc + off, sizeof desc - (size_t)off, " (blob id)");
			}
		}
		lg("%s prop %u \"%.32s\" = %llu%s%s", tag, ids[i], p.name, (unsigned long long)vals[i],
		   (p.flags & DRM_MODE_PROP_IMMUTABLE) ? " immutable" : "", desc);
		free(en);
		free(pv);
	}
out:
	free(ids);
	free(vals);
}

/* Value of a named property on an object, or -1. */
static long long prop_value(int fd, uint32_t obj_id, uint32_t obj_type, const char *name)
{
	struct drm_mode_obj_get_properties op = {.obj_id = obj_id, .obj_type = obj_type};
	if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &op) == -1 || op.count_props == 0)
		return -1;
	const uint32_t n = op.count_props;
	uint32_t *ids = calloc(n, sizeof *ids);
	uint64_t *vals = calloc(n, sizeof *vals);
	long long res = -1;
	if (ids && vals) {
		op.props_ptr = U64P(ids);
		op.prop_values_ptr = U64P(vals);
		if (xioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &op) == 0)
			for (uint32_t i = 0; i < n && i < op.count_props; i++) {
				struct drm_mode_get_property p = {.prop_id = ids[i]};
				if (xioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) == 0 && !strcmp(p.name, name)) {
					res = (long long)vals[i];
					break;
				}
			}
	}
	free(ids);
	free(vals);
	return res;
}

/* --------------------------------------------------------------------------- DRM: node, caps */

static void log_version(int fd, const char *path)
{
	char name[64] = "", date[64] = "", desc[128] = "";
	struct drm_version v = {.name_len = sizeof name - 1,
				.name = name,
				.date_len = sizeof date - 1,
				.date = date,
				.desc_len = sizeof desc - 1,
				.desc = desc};
	if (xioctl(fd, DRM_IOCTL_VERSION, &v) == -1) {
		lg("%s: DRM_IOCTL_VERSION: %s", path, strerror(errno));
		return;
	}
	lg("%s: driver \"%s\" %d.%d.%d (%s) \"%s\"", path, name, v.version_major, v.version_minor,
	   v.version_patchlevel, date, desc);
}

static void log_caps(int fd, const char *path)
{
	static const struct {
		uint64_t cap;
		const char *name;
	} caps[] = {{DRM_CAP_DUMB_BUFFER, "DUMB_BUFFER"},
		    {DRM_CAP_VBLANK_HIGH_CRTC, "VBLANK_HIGH_CRTC"},
		    {DRM_CAP_DUMB_PREFERRED_DEPTH, "DUMB_PREFERRED_DEPTH"},
		    {DRM_CAP_DUMB_PREFER_SHADOW, "DUMB_PREFER_SHADOW"},
		    {DRM_CAP_PRIME, "PRIME"},
		    {DRM_CAP_TIMESTAMP_MONOTONIC, "TIMESTAMP_MONOTONIC"},
		    {DRM_CAP_ASYNC_PAGE_FLIP, "ASYNC_PAGE_FLIP"},
		    {DRM_CAP_CURSOR_WIDTH, "CURSOR_WIDTH"},
		    {DRM_CAP_CURSOR_HEIGHT, "CURSOR_HEIGHT"},
		    {DRM_CAP_ADDFB2_MODIFIERS, "ADDFB2_MODIFIERS"},
		    {DRM_CAP_PAGE_FLIP_TARGET, "PAGE_FLIP_TARGET"},
		    {DRM_CAP_CRTC_IN_VBLANK_EVENT, "CRTC_IN_VBLANK_EVENT"},
		    {DRM_CAP_SYNCOBJ, "SYNCOBJ"}};
	char line[600];
	int off = 0;
	for (size_t i = 0; i < ARRAY_LEN(caps); i++) {
		struct drm_get_cap c = {.capability = caps[i].cap};
		if (xioctl(fd, DRM_IOCTL_GET_CAP, &c) == 0)
			off += snprintf(line + off, sizeof line - (size_t)off, " %s=%llu", caps[i].name,
					(unsigned long long)c.value);
		else
			off += snprintf(line + off, sizeof line - (size_t)off, " %s=n/a", caps[i].name);
		if (off >= (int)sizeof line)
			break;
	}
	lg("%s: caps%s", path, line);
}

/* libdrm's drmIsMaster: AUTH_MAGIC with magic 0 fails with EACCES only for a non-master. */
static int is_master(int fd)
{
	struct drm_auth a = {.magic = 0};
	return !(xioctl(fd, DRM_IOCTL_AUTH_MAGIC, &a) == -1 && errno == EACCES);
}

/* ---------------------------------------------------------------------------- DRM: resources */

struct res {
	uint32_t crtcs[8], conns[8], encs[8];
	uint32_t n_crtcs, n_conns, n_encs;
	uint32_t min_w, max_w, min_h, max_h;
};

static int get_res(int fd, struct res *r)
{
	struct drm_mode_card_res cr;
	memset(&cr, 0, sizeof cr);
	if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &cr) == -1)
		return -1;
	memset(r, 0, sizeof *r);
	cr.count_fbs = 0;
	cr.fb_id_ptr = 0;
	if (cr.count_crtcs > 8)
		cr.count_crtcs = 8;
	if (cr.count_connectors > 8)
		cr.count_connectors = 8;
	if (cr.count_encoders > 8)
		cr.count_encoders = 8;
	cr.crtc_id_ptr = U64P(r->crtcs);
	cr.connector_id_ptr = U64P(r->conns);
	cr.encoder_id_ptr = U64P(r->encs);
	if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &cr) == -1)
		return -1;
	r->n_crtcs = cr.count_crtcs > 8 ? 8 : cr.count_crtcs;
	r->n_conns = cr.count_connectors > 8 ? 8 : cr.count_connectors;
	r->n_encs = cr.count_encoders > 8 ? 8 : cr.count_encoders;
	r->min_w = cr.min_width;
	r->max_w = cr.max_width;
	r->min_h = cr.min_height;
	r->max_h = cr.max_height;
	return 0;
}

struct conn {
	struct drm_mode_get_connector c;
	struct drm_mode_modeinfo modes[16];
	uint32_t n_modes;
	uint32_t encs[8];
};

/* Reads the connector without forcing a probe (libdrm's drmModeGetConnectorCurrent: a non-zero
 * count_modes on the first call keeps the kernel from re-probing the outputs). */
static int get_conn(int fd, uint32_t id, struct conn *k)
{
	struct drm_mode_modeinfo dummy;
	memset(k, 0, sizeof *k);
	k->c.connector_id = id;
	k->c.count_modes = 1;
	k->c.modes_ptr = U64P(&dummy);
	if (xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &k->c) == -1)
		return -1;
	uint32_t nm = k->c.count_modes > 16 ? 16 : k->c.count_modes;
	uint32_t ne = k->c.count_encoders > 8 ? 8 : k->c.count_encoders;
	if (nm == 0) {
		nm = 1; /* keep it non-zero: no probe */
		k->c.modes_ptr = U64P(&dummy);
	} else {
		k->c.modes_ptr = U64P(k->modes);
	}
	k->c.count_modes = nm;
	k->c.count_encoders = ne;
	k->c.encoders_ptr = U64P(k->encs);
	k->c.count_props = 0;
	k->c.props_ptr = 0;
	k->c.prop_values_ptr = 0;
	if (xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &k->c) == -1)
		return -1;
	/* The kernel copies only when the array holds them all; it returns the real counts. */
	k->n_modes = (k->c.modes_ptr == U64P(k->modes) && k->c.count_modes <= nm) ? k->c.count_modes : 0;
	if (k->c.count_encoders > ne)
		k->c.count_encoders = 0;
	return 0;
}

static void log_kms(int fd, const char *path)
{
	struct res r;
	if (get_res(fd, &r) == -1) {
		lg("%s: no KMS resources (%s): render-only node", path, strerror(errno));
		return;
	}
	lg("%s: KMS %u crtcs, %u connectors, %u encoders; fb size %ux%u..%ux%u", path, r.n_crtcs, r.n_conns,
	   r.n_encs, r.min_w, r.min_h, r.max_w, r.max_h);
	for (uint32_t i = 0; i < r.n_conns; i++) {
		struct conn k;
		if (get_conn(fd, r.conns[i], &k) == -1) {
			lg("  connector %u: %s", r.conns[i], strerror(errno));
			continue;
		}
		static const char *const st[] = {"?", "connected", "disconnected", "unknown"};
		lg("  connector %u %s-%u: %s, %u x %u mm, encoder %u, %u modes, subpixel %u", k.c.connector_id,
		   conn_type_name(k.c.connector_type), k.c.connector_type_id, k.c.connection < 4 ? st[k.c.connection] : "?",
		   k.c.mm_width, k.c.mm_height, k.c.encoder_id, k.n_modes, k.c.subpixel);
		for (uint32_t m = 0; m < k.n_modes; m++)
			log_mode("    ", &k.modes[m]);
		char tag[48];
		snprintf(tag, sizeof tag, "    connector %u", k.c.connector_id);
		log_props(fd, k.c.connector_id, DRM_MODE_OBJECT_CONNECTOR, tag);
	}
	for (uint32_t i = 0; i < r.n_encs; i++) {
		struct drm_mode_get_encoder e = {.encoder_id = r.encs[i]};
		if (xioctl(fd, DRM_IOCTL_MODE_GETENCODER, &e) == -1)
			continue;
		lg("  encoder %u %s: crtc %u possible_crtcs 0x%x possible_clones 0x%x", e.encoder_id,
		   enc_type_name(e.encoder_type), e.crtc_id, e.possible_crtcs, e.possible_clones);
	}
	for (uint32_t i = 0; i < r.n_crtcs; i++) {
		struct drm_mode_crtc c = {.crtc_id = r.crtcs[i]};
		if (xioctl(fd, DRM_IOCTL_MODE_GETCRTC, &c) == -1)
			continue;
		lg("  crtc %u (index %u): fb %u at %u,%u, gamma %u, mode %s", c.crtc_id, i, c.fb_id, c.x, c.y,
		   c.gamma_size, c.mode_valid ? "valid" : "none");
		if (c.mode_valid)
			log_mode("    ", &c.mode);
		char tag[48];
		snprintf(tag, sizeof tag, "    crtc %u", c.crtc_id);
		log_props(fd, c.crtc_id, DRM_MODE_OBJECT_CRTC, tag);
	}
	struct drm_mode_get_plane_res pr;
	memset(&pr, 0, sizeof pr);
	if (xioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) == -1) {
		lg("  planes: %s", strerror(errno));
		return;
	}
	uint32_t planes[16];
	uint32_t np = pr.count_planes > 16 ? 16 : pr.count_planes;
	pr.count_planes = np;
	pr.plane_id_ptr = U64P(planes);
	if (xioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) == -1)
		return;
	lg("  %u planes (universal planes on)", np);
	static const char *const ptype[] = {"overlay", "primary", "cursor"};
	for (uint32_t i = 0; i < np; i++) {
		uint32_t fmts[128];
		struct drm_mode_get_plane p = {.plane_id = planes[i]};
		if (xioctl(fd, DRM_IOCTL_MODE_GETPLANE, &p) == -1)
			continue;
		uint32_t nf = p.count_format_types > 128 ? 128 : p.count_format_types;
		p.count_format_types = nf;
		p.format_type_ptr = U64P(fmts);
		if (xioctl(fd, DRM_IOCTL_MODE_GETPLANE, &p) == -1)
			continue;
		if (p.count_format_types > nf) /* not copied: more than 128 formats */
			nf = 0;
		char fl[128 * 5 + 1];
		int off = 0;
		for (uint32_t f = 0; f < nf; f++) {
			char s[5];
			fourcc_str(fmts[f], s);
			off += snprintf(fl + off, sizeof fl - (size_t)off, "%s%s", f ? "," : "", s);
		}
		const long long ty = prop_value(fd, p.plane_id, DRM_MODE_OBJECT_PLANE, "type");
		lg("  plane %u: type %s, crtc %u, fb %u, possible_crtcs 0x%x, %u formats: %s", p.plane_id,
		   (ty >= 0 && ty < 3) ? ptype[ty] : "?", p.crtc_id, p.fb_id, p.possible_crtcs, nf, nf ? fl : "-");
		char tag[48];
		snprintf(tag, sizeof tag, "    plane %u", p.plane_id);
		log_props(fd, p.plane_id, DRM_MODE_OBJECT_PLANE, tag);
	}
}

/* -------------------------------------------------------------------------------------- touch */

static int test_bit(const unsigned long *bits, int n)
{
	const int w = (int)(8 * sizeof(unsigned long));
	return (bits[n / w] >> (n % w)) & 1;
}

/* Finds the touchscreen: a name with ILI21 first, else the first device with ABS_MT_POSITION_X or
 * ABS_X. Opened read-only, non-blocking, never grabbed. Returns the fd or -1. */
static int touch_open(char *path, size_t path_len, char *name, size_t name_len)
{
	int best = -1, best_score = 0;
	for (int i = 0; i < 32; i++) {
		char p[64];
		snprintf(p, sizeof p, "/dev/input/event%d", i);
		const int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd == -1)
			continue;
		char nm[128] = "";
		unsigned long abs[ABS_CNT / (8 * sizeof(unsigned long)) + 1];
		memset(abs, 0, sizeof abs);
		ioctl(fd, EVIOCGNAME(sizeof nm - 1), nm);
		ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
		const int has_abs = test_bit(abs, ABS_MT_POSITION_X) || test_bit(abs, ABS_X);
		const int score = strstr(nm, "ILI21") ? 2 : has_abs ? 1 : 0;
		lg("input %s: \"%s\"%s", p, nm, has_abs ? " (absolute axes)" : "");
		if (score > best_score) {
			if (best != -1)
				close(best);
			best = fd;
			best_score = score;
			snprintf(path, path_len, "%s", p);
			snprintf(name, name_len, "%s", nm);
		} else {
			close(fd);
		}
	}
	return best;
}

static void touch_info(int fd, const char *path, const char *name)
{
	struct input_id id;
	if (ioctl(fd, EVIOCGID, &id) == 0)
		lg("touch %s \"%s\": bus 0x%04x vendor 0x%04x product 0x%04x version 0x%04x", path, name, id.bustype,
		   id.vendor, id.product, id.version);
	unsigned long props[INPUT_PROP_CNT / (8 * sizeof(unsigned long)) + 1];
	unsigned long abs[ABS_CNT / (8 * sizeof(unsigned long)) + 1];
	unsigned long key[KEY_CNT / (8 * sizeof(unsigned long)) + 1];
	memset(props, 0, sizeof props);
	memset(abs, 0, sizeof abs);
	memset(key, 0, sizeof key);
	ioctl(fd, EVIOCGPROP(sizeof props), props);
	ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
	ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key);
	lg("touch props: DIRECT %d POINTER %d; BTN_TOUCH %d BTN_TOOL_FINGER %d", test_bit(props, INPUT_PROP_DIRECT),
	   test_bit(props, INPUT_PROP_POINTER), test_bit(key, BTN_TOUCH), test_bit(key, BTN_TOOL_FINGER));
	static const struct {
		int code;
		const char *name;
	} axes[] = {{ABS_X, "ABS_X"},
		    {ABS_Y, "ABS_Y"},
		    {ABS_PRESSURE, "ABS_PRESSURE"},
		    {ABS_MT_SLOT, "ABS_MT_SLOT"},
		    {ABS_MT_TOUCH_MAJOR, "ABS_MT_TOUCH_MAJOR"},
		    {ABS_MT_WIDTH_MAJOR, "ABS_MT_WIDTH_MAJOR"},
		    {ABS_MT_POSITION_X, "ABS_MT_POSITION_X"},
		    {ABS_MT_POSITION_Y, "ABS_MT_POSITION_Y"},
		    {ABS_MT_TRACKING_ID, "ABS_MT_TRACKING_ID"},
		    {ABS_MT_PRESSURE, "ABS_MT_PRESSURE"}};
	for (size_t i = 0; i < ARRAY_LEN(axes); i++) {
		if (!test_bit(abs, axes[i].code))
			continue;
		struct input_absinfo a;
		if (ioctl(fd, EVIOCGABS(axes[i].code), &a) == 0)
			lg("touch %s: min %d max %d fuzz %d flat %d resolution %d value %d", axes[i].name, a.minimum,
			   a.maximum, a.fuzz, a.flat, a.resolution, a.value);
	}
	for (int c = 0; c < ABS_CNT; c++) {
		int known = 0;
		for (size_t i = 0; i < ARRAY_LEN(axes); i++)
			known |= axes[i].code == c;
		if (!known && test_bit(abs, c))
			lg("touch other axis 0x%02x present", c);
	}
}

/* Prints every contact's down and up with raw positions for secs seconds, plus the report rate. */
static void touch_capture(int fd, double secs)
{
	struct slot {
		int active, x, y, x0, y0, moves, changed;
	} s[16];
	memset(s, 0, sizeof s);
	int cur = 0, max_active = 0, reports = 0, touching_reports = 0;
	int st_x = -1, st_y = -1;
	double last_report = 0, gap_sum = 0;
	int gaps = 0;
	const double end = mono() + secs;
	struct input_event evs[64];
	while (mono() < end) {
		struct pollfd p = {fd, POLLIN, 0};
		if (poll(&p, 1, 100) <= 0)
			continue;
		const ssize_t n = read(fd, evs, sizeof evs);
		if (n <= 0)
			continue;
		for (int i = 0; i < (int)(n / (ssize_t)sizeof evs[0]); i++) {
			const struct input_event *e = &evs[i];
			if (e->type == EV_ABS) {
				if (e->code == ABS_MT_SLOT)
					cur = (e->value >= 0 && e->value < 16) ? e->value : 0;
				else if (e->code == ABS_MT_TRACKING_ID) {
					if (e->value == -1) {
						if (s[cur].active)
							lg("touch up   slot %d raw %d,%d (down at %d,%d, %d moves)", cur, s[cur].x,
							   s[cur].y, s[cur].x0, s[cur].y0, s[cur].moves);
						s[cur].active = 0;
					} else {
						s[cur].active = 2; /* 2: down, position pending until SYN_REPORT */
						s[cur].moves = 0;
					}
				} else if (e->code == ABS_MT_POSITION_X) {
					s[cur].x = e->value;
					s[cur].changed = 1;
				} else if (e->code == ABS_MT_POSITION_Y) {
					s[cur].y = e->value;
					s[cur].changed = 1;
				} else if (e->code == ABS_X)
					st_x = e->value;
				else if (e->code == ABS_Y)
					st_y = e->value;
			} else if (e->type == EV_KEY && e->code == BTN_TOUCH) {
				lg("touch BTN_TOUCH %d (single-touch ABS_X/Y %d,%d)", e->value, st_x, st_y);
			} else if (e->type == EV_SYN && e->code == SYN_DROPPED) {
				lg("touch SYN_DROPPED");
			} else if (e->type == EV_SYN && e->code == SYN_REPORT) {
				const double t = mono();
				int active = 0;
				for (int k = 0; k < 16; k++) {
					if (s[k].active == 2) {
						s[k].active = 1;
						s[k].x0 = s[k].x;
						s[k].y0 = s[k].y;
						lg("touch down slot %d raw %d,%d", k, s[k].x, s[k].y);
					} else if (s[k].active && s[k].changed)
						s[k].moves++;
					s[k].changed = 0;
					active += s[k].active != 0;
				}
				if (active > max_active)
					max_active = active;
				reports++;
				if (active) {
					if (touching_reports++ > 0 && t - last_report < 0.1) {
						gap_sum += t - last_report;
						gaps++;
					}
					last_report = t;
				}
			}
		}
	}
	lg("touch capture: %d reports, %d while touching, max %d contacts at once, report interval %.2f ms (%d gaps)",
	   reports, touching_reports, max_active, gaps ? 1e3 * gap_sum / gaps : 0.0, gaps);
}

/* -------------------------------------------------------------------------- the test pattern */

/* Rectangles in framebuffer pixels, top-left origin. */
typedef void (*rect_fn)(void *ctx, int x, int y, int w, int h, uint32_t rgb);

/* A logical (landscape when rot is 90 or 270) rectangle onto the framebuffer. The convention is
 * kern-ui's panel_transform (kern/ui/kit/xform.hpp): rotate 270 puts logical top-left at the
 * framebuffer's bottom-left (the image turned 90 degrees counter-clockwise), 90 at its top-right. */
static void lrect(rect_fn f, void *ctx, int rot, int fbw, int fbh, int lx, int ly, int lw, int lh, uint32_t rgb)
{
	const int LW = (rot == 90 || rot == 270) ? fbh : fbw;
	const int LH = (rot == 90 || rot == 270) ? fbw : fbh;
	switch (rot) {
	case 90:
		f(ctx, LH - ly - lh, lx, lh, lw, rgb);
		break;
	case 180:
		f(ctx, LW - lx - lw, LH - ly - lh, lw, lh, rgb);
		break;
	case 270:
		f(ctx, ly, LW - lx - lw, lh, lw, rgb);
		break;
	default:
		f(ctx, lx, ly, lw, lh, rgb);
		break;
	}
}

/* Logical: dark ground, magenta 4 px border, corners red (top-left), green (top-right), blue
 * (bottom-left), white (bottom-right), a yellow arrow pointing up, ndots cyan dots in a row below it. */
static void draw_pattern(rect_fn f, void *ctx, int rot, int fbw, int fbh, int ndots)
{
	const int LW = (rot == 90 || rot == 270) ? fbh : fbw;
	const int LH = (rot == 90 || rot == 270) ? fbw : fbh;
	f(ctx, 0, 0, fbw, fbh, 0x202020);
	lrect(f, ctx, rot, fbw, fbh, 0, 0, LW, 4, 0xff00ff);
	lrect(f, ctx, rot, fbw, fbh, 0, LH - 4, LW, 4, 0xff00ff);
	lrect(f, ctx, rot, fbw, fbh, 0, 0, 4, LH, 0xff00ff);
	lrect(f, ctx, rot, fbw, fbh, LW - 4, 0, 4, LH, 0xff00ff);
	const int c = 160, in = 24;
	lrect(f, ctx, rot, fbw, fbh, in, in, c, c, 0xff0000);
	lrect(f, ctx, rot, fbw, fbh, LW - in - c, in, c, c, 0x00ff00);
	lrect(f, ctx, rot, fbw, fbh, in, LH - in - c, c, c, 0x0000ff);
	lrect(f, ctx, rot, fbw, fbh, LW - in - c, LH - in - c, c, c, 0xffffff);
	const int cx = LW / 2, top = LH / 2 - 260;
	for (int i = 0; i < 10; i++) {
		const int w = 24 + i * 28;
		lrect(f, ctx, rot, fbw, fbh, cx - w / 2, top + i * 16, w, 16, 0xffff00);
	}
	lrect(f, ctx, rot, fbw, fbh, cx - 30, top + 160, 60, 240, 0xffff00);
	const int dot = 36, gap = 64;
	for (int i = 0; i < ndots; i++)
		lrect(f, ctx, rot, fbw, fbh, cx - (ndots * gap) / 2 + i * gap + (gap - dot) / 2, LH - 140, dot, dot,
		      0x00ffff);
}

/* --------------------------------------------------------------------------- KMS: dumb, flip */

struct kms {
	int fd;
	uint32_t conn_id, crtc_id;
	struct drm_mode_modeinfo mode;
	int w, h;
	int active; /* the CRTC scans out one of our framebuffers */
	uint64_t flip_seq;
	/* flip results */
	double ev_time;	    /* event timestamp, seconds */
	unsigned ev_seq;    /* vblank sequence */
	double flip_wait;   /* ioctl to event, seconds */
};

struct dumb {
	uint32_t handle, pitch, fb;
	uint64_t size;
	uint8_t *map;
};

static int dumb_create(struct kms *k, struct dumb *d)
{
	memset(d, 0, sizeof *d);
	struct drm_mode_create_dumb c = {.width = (uint32_t)k->w, .height = (uint32_t)k->h, .bpp = 32};
	if (xioctl(k->fd, DRM_IOCTL_MODE_CREATE_DUMB, &c) == -1) {
		lg("dumb: CREATE_DUMB: %s", strerror(errno));
		return -1;
	}
	d->handle = c.handle;
	d->pitch = c.pitch;
	d->size = c.size;
	struct drm_mode_fb_cmd2 f = {.width = (uint32_t)k->w,
				     .height = (uint32_t)k->h,
				     .pixel_format = DRM_FORMAT_XRGB8888,
				     .handles = {c.handle},
				     .pitches = {c.pitch}};
	if (xioctl(k->fd, DRM_IOCTL_MODE_ADDFB2, &f) == -1) {
		lg("dumb: ADDFB2: %s", strerror(errno));
		return -1;
	}
	d->fb = f.fb_id;
	struct drm_mode_map_dumb m = {.handle = c.handle};
	if (xioctl(k->fd, DRM_IOCTL_MODE_MAP_DUMB, &m) == -1) {
		lg("dumb: MAP_DUMB: %s", strerror(errno));
		return -1;
	}
	void *p = mmap(NULL, (size_t)c.size, PROT_READ | PROT_WRITE, MAP_SHARED, k->fd, (off_t)m.offset);
	if (p == MAP_FAILED) {
		lg("dumb: mmap: %s", strerror(errno));
		return -1;
	}
	d->map = p;
	lg("dumb: handle %u fb %u pitch %u size %llu", d->handle, d->fb, d->pitch, (unsigned long long)d->size);
	return 0;
}

static void dumb_destroy(struct kms *k, struct dumb *d)
{
	if (d->map)
		munmap(d->map, (size_t)d->size);
	if (d->fb)
		xioctl(k->fd, DRM_IOCTL_MODE_RMFB, &d->fb);
	if (d->handle) {
		struct drm_mode_destroy_dumb x = {.handle = d->handle};
		xioctl(k->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &x);
	}
	memset(d, 0, sizeof *d);
}

struct cpu_target {
	uint8_t *map;
	uint32_t pitch;
	int w, h;
};

static void cpu_rect(void *ctx, int x, int y, int w, int h, uint32_t rgb)
{
	struct cpu_target *t = ctx;
	if (x < 0) {
		w += x;
		x = 0;
	}
	if (y < 0) {
		h += y;
		y = 0;
	}
	if (x + w > t->w)
		w = t->w - x;
	if (y + h > t->h)
		h = t->h - y;
	for (int j = 0; j < h; j++) {
		uint32_t *row = (uint32_t *)(void *)(t->map + (size_t)(y + j) * t->pitch) + x;
		for (int i = 0; i < w; i++)
			row[i] = rgb;
	}
}

static int kms_setcrtc(struct kms *k, uint32_t fb)
{
	struct drm_mode_crtc c = {.crtc_id = k->crtc_id,
				  .fb_id = fb,
				  .set_connectors_ptr = U64P(&k->conn_id),
				  .count_connectors = 1,
				  .mode = k->mode,
				  .mode_valid = 1};
	const double t = mono();
	if (xioctl(k->fd, DRM_IOCTL_MODE_SETCRTC, &c) == -1) {
		lg("SETCRTC fb %u: %s", fb, strerror(errno));
		return -1;
	}
	lg("SETCRTC fb %u: ok in %.2f ms", fb, 1e3 * (mono() - t));
	k->active = 1;
	return 0;
}

/* Page flip with an event; waits for the event. 1 ok, 0 timeout, -1 error. */
static int kms_flip(struct kms *k, uint32_t fb)
{
	struct drm_mode_crtc_page_flip f = {
	    .crtc_id = k->crtc_id, .fb_id = fb, .flags = DRM_MODE_PAGE_FLIP_EVENT, .user_data = ++k->flip_seq};
	const double t = mono();
	if (xioctl(k->fd, DRM_IOCTL_MODE_PAGE_FLIP, &f) == -1) {
		lg("PAGE_FLIP fb %u: %s", fb, strerror(errno));
		return -1;
	}
	for (;;) {
		struct pollfd p = {k->fd, POLLIN, 0};
		const int r = poll(&p, 1, 1000);
		if (r == -1 && errno == EINTR)
			continue;
		if (r <= 0) {
			lg("PAGE_FLIP fb %u: no event within 1 s", fb);
			return 0;
		}
		char buf[1024];
		const ssize_t n = read(k->fd, buf, sizeof buf);
		if (n <= 0)
			return -1;
		int got = 0;
		for (ssize_t off = 0; off + (ssize_t)sizeof(struct drm_event) <= n;) {
			struct drm_event e;
			memcpy(&e, buf + off, sizeof e);
			if (e.length < sizeof e)
				break;
			if (e.type == DRM_EVENT_FLIP_COMPLETE && e.length >= 28 && off + 28 <= n) {
				struct drm_event_vblank v;
				memset(&v, 0, sizeof v);
				memcpy(&v, buf + off, e.length < sizeof v ? e.length : sizeof v);
				if (v.user_data == k->flip_seq) {
					k->ev_time = (double)v.tv_sec + 1e-6 * v.tv_usec;
					k->ev_seq = v.sequence;
					got = 1;
				}
			}
			off += e.length;
		}
		if (got) {
			k->flip_wait = mono() - t;
			return 1;
		}
	}
}

/* Shows fb: a mode set the first time, a page flip after that. */
static int kms_show(struct kms *k, uint32_t fb)
{
	if (!k->active)
		return kms_setcrtc(k, fb) == 0 ? 1 : -1;
	return kms_flip(k, fb);
}

/* Chooses the first connected connector with modes, its preferred mode and a CRTC. */
static int kms_pick(struct kms *k)
{
	struct res r;
	if (get_res(k->fd, &r) == -1) {
		lg("GETRESOURCES: %s", strerror(errno));
		return -1;
	}
	for (uint32_t i = 0; i < r.n_conns; i++) {
		struct conn c;
		if (get_conn(k->fd, r.conns[i], &c) == -1 || c.c.connection != 1 || c.n_modes == 0)
			continue;
		uint32_t mi = 0;
		for (uint32_t m = 0; m < c.n_modes; m++)
			if (c.modes[m].type & DRM_MODE_TYPE_PREFERRED) {
				mi = m;
				break;
			}
		k->conn_id = c.c.connector_id;
		k->mode = c.modes[mi];
		k->w = c.modes[mi].hdisplay;
		k->h = c.modes[mi].vdisplay;
		uint32_t crtc = 0;
		if (c.c.encoder_id) {
			struct drm_mode_get_encoder e = {.encoder_id = c.c.encoder_id};
			if (xioctl(k->fd, DRM_IOCTL_MODE_GETENCODER, &e) == 0)
				crtc = e.crtc_id;
		}
		if (!crtc)
			for (uint32_t ei = 0; ei < c.c.count_encoders && ei < 8 && !crtc; ei++) {
				struct drm_mode_get_encoder e = {.encoder_id = c.encs[ei]};
				if (xioctl(k->fd, DRM_IOCTL_MODE_GETENCODER, &e) == -1)
					continue;
				for (uint32_t ci = 0; ci < r.n_crtcs; ci++)
					if (e.possible_crtcs & (1u << ci)) {
						crtc = r.crtcs[ci];
						break;
					}
			}
		if (!crtc) {
			lg("connector %u: no CRTC", k->conn_id);
			continue;
		}
		k->crtc_id = crtc;
		lg("picked connector %u %s-%u, crtc %u, %dx%d", k->conn_id, conn_type_name(c.c.connector_type),
		   c.c.connector_type_id, k->crtc_id, k->w, k->h);
		log_mode("picked", &k->mode);
		return 0;
	}
	lg("no connected connector with modes");
	return -1;
}

/* ----------------------------------------------------------------------- Mesa, loaded at run time */

static struct {
	void *h;
	struct gbm_device *(*create_device)(int);
	void (*device_destroy)(struct gbm_device *);
	const char *(*device_get_backend_name)(struct gbm_device *);
	int (*device_is_format_supported)(struct gbm_device *, uint32_t, uint32_t);
	struct gbm_surface *(*surface_create)(struct gbm_device *, uint32_t, uint32_t, uint32_t, uint32_t);
	void (*surface_destroy)(struct gbm_surface *);
	struct gbm_bo *(*surface_lock_front_buffer)(struct gbm_surface *);
	void (*surface_release_buffer)(struct gbm_surface *, struct gbm_bo *);
	union gbm_bo_handle (*bo_get_handle)(struct gbm_bo *);
	uint32_t (*bo_get_stride)(struct gbm_bo *);
	uint32_t (*bo_get_width)(struct gbm_bo *);
	uint32_t (*bo_get_height)(struct gbm_bo *);
	uint32_t (*bo_get_format)(struct gbm_bo *);
	uint64_t (*bo_get_modifier)(struct gbm_bo *); /* optional */
} gbm;

static struct {
	void *h;
	__eglMustCastToProperFunctionPointerType (*GetProcAddress)(const char *);
	EGLDisplay (*GetDisplay)(EGLNativeDisplayType);
	EGLDisplay (*GetPlatformDisplay)(EGLenum, void *, const EGLAttrib *); /* optional (EGL 1.5) */
	EGLBoolean (*Initialize)(EGLDisplay, EGLint *, EGLint *);
	EGLBoolean (*Terminate)(EGLDisplay);
	const char *(*QueryString)(EGLDisplay, EGLint);
	EGLBoolean (*ChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
	EGLBoolean (*GetConfigAttrib)(EGLDisplay, EGLConfig, EGLint, EGLint *);
	EGLBoolean (*BindAPI)(EGLenum);
	EGLContext (*CreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
	EGLBoolean (*DestroyContext)(EGLDisplay, EGLContext);
	EGLSurface (*CreateWindowSurface)(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint *);
	EGLBoolean (*DestroySurface)(EGLDisplay, EGLSurface);
	EGLBoolean (*MakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
	EGLBoolean (*SwapBuffers)(EGLDisplay, EGLSurface);
	EGLint (*GetError)(void);
	EGLBoolean (*ReleaseThread)(void);
} egl;

static struct {
	void *h;
	const GLubyte *(*GetString)(GLenum);
	void (*GetIntegerv)(GLenum, GLint *);
	GLenum (*GetError)(void);
	void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
	void (*Clear)(GLbitfield);
	void (*Scissor)(GLint, GLint, GLsizei, GLsizei);
	void (*Enable)(GLenum);
	void (*Disable)(GLenum);
	void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
	void (*Finish)(void);
	void (*BlendFunc)(GLenum, GLenum);
	void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
	GLuint (*CreateShader)(GLenum);
	void (*ShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
	void (*CompileShader)(GLuint);
	void (*GetShaderiv)(GLuint, GLenum, GLint *);
	void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
	GLuint (*CreateProgram)(void);
	void (*AttachShader)(GLuint, GLuint);
	void (*BindAttribLocation)(GLuint, GLuint, const GLchar *);
	void (*LinkProgram)(GLuint);
	void (*GetProgramiv)(GLuint, GLenum, GLint *);
	void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
	void (*UseProgram)(GLuint);
	GLint (*GetUniformLocation)(GLuint, const GLchar *);
	void (*Uniform1f)(GLint, GLfloat);
	void (*Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
	void (*VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
	void (*EnableVertexAttribArray)(GLuint);
	void (*DrawArrays)(GLenum, GLint, GLsizei);
} gl;

/* dlopen from the device: KERN_DRM_LIBDIR, /usr/lib (where S12 found Mesa), the multiarch dir, /lib,
 * then the loader's own search. Logs every attempt and the file that loaded. */
static void *load_lib(const char *what, const char *const *names)
{
	const char *dirs[] = {getenv("KERN_DRM_LIBDIR"), "/usr/lib", "/usr/lib/arm-linux-gnueabihf", "/lib", ""};
	for (size_t d = 0; d < ARRAY_LEN(dirs); d++) {
		if (!dirs[d])
			continue;
		for (const char *const *n = names; *n; n++) {
			char path[PATH_MAX];
			if (dirs[d][0])
				snprintf(path, sizeof path, "%s/%s", dirs[d], *n);
			else
				snprintf(path, sizeof path, "%s", *n);
			void *h = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
			if (!h) {
				lg("dlopen %s %s: %s", what, path, dlerror());
				continue;
			}
			struct link_map *lm = NULL;
			char real[PATH_MAX] = "?";
			dlinfo(h, RTLD_DI_LINKMAP, &lm);
			if (lm && lm->l_name && lm->l_name[0] && !realpath(lm->l_name, real))
				snprintf(real, sizeof real, "%s", lm->l_name);
			lg("dlopen %s %s: loaded (%s)", what, path, real);
			return h;
		}
	}
	lg("dlopen %s: not found", what);
	return NULL;
}

#define SYM(lib, field, name, required)                                                                  \
	do {                                                                                             \
		lib.field = (__typeof__(lib.field))dlsym(lib.h, name);                                      \
		if (!lib.field && egl.GetProcAddress && (void *)&lib == (void *)&gl)                        \
			lib.field = (__typeof__(lib.field))egl.GetProcAddress(name);                            \
		if (!lib.field && (required)) {                                                          \
			lg("symbol %s missing", name);                                                   \
			ok = 0;                                                                          \
		}                                                                                        \
	} while (0)

static int load_mesa(void)
{
	static const char *const n_gbm[] = {"libgbm.so.1", "libgbm.so", NULL};
	static const char *const n_egl[] = {"libEGL.so.1", "libEGL.so", NULL};
	static const char *const n_gl[] = {"libGLESv2.so.2", "libGLESv2.so", NULL};
	/* Nothing on the root filesystem may be written: Mesa's shader cache would try /root/.cache (S12: the
	 * root filesystem is read-only; kern-ui logged the failed attempt). */
	setenv("MESA_SHADER_CACHE_DISABLE", "true", 0);
	setenv("MESA_GLSL_CACHE_DISABLE", "true", 0);
	if (!gbm.h)
		gbm.h = load_lib("gbm", n_gbm);
	if (!egl.h)
		egl.h = load_lib("EGL", n_egl);
	if (!gl.h)
		gl.h = load_lib("GLESv2", n_gl);
	if (!gbm.h || !egl.h)
		return 0;
	int ok = 1;
	SYM(gbm, create_device, "gbm_create_device", 1);
	SYM(gbm, device_destroy, "gbm_device_destroy", 1);
	SYM(gbm, device_get_backend_name, "gbm_device_get_backend_name", 0);
	SYM(gbm, device_is_format_supported, "gbm_device_is_format_supported", 0);
	SYM(gbm, surface_create, "gbm_surface_create", 1);
	SYM(gbm, surface_destroy, "gbm_surface_destroy", 1);
	SYM(gbm, surface_lock_front_buffer, "gbm_surface_lock_front_buffer", 1);
	SYM(gbm, surface_release_buffer, "gbm_surface_release_buffer", 1);
	SYM(gbm, bo_get_handle, "gbm_bo_get_handle", 1);
	SYM(gbm, bo_get_stride, "gbm_bo_get_stride", 1);
	SYM(gbm, bo_get_width, "gbm_bo_get_width", 1);
	SYM(gbm, bo_get_height, "gbm_bo_get_height", 1);
	SYM(gbm, bo_get_format, "gbm_bo_get_format", 1);
	SYM(gbm, bo_get_modifier, "gbm_bo_get_modifier", 0);
	SYM(egl, GetProcAddress, "eglGetProcAddress", 1);
	SYM(egl, GetDisplay, "eglGetDisplay", 1);
	SYM(egl, GetPlatformDisplay, "eglGetPlatformDisplay", 0);
	SYM(egl, Initialize, "eglInitialize", 1);
	SYM(egl, Terminate, "eglTerminate", 1);
	SYM(egl, QueryString, "eglQueryString", 1);
	SYM(egl, ChooseConfig, "eglChooseConfig", 1);
	SYM(egl, GetConfigAttrib, "eglGetConfigAttrib", 1);
	SYM(egl, BindAPI, "eglBindAPI", 1);
	SYM(egl, CreateContext, "eglCreateContext", 1);
	SYM(egl, DestroyContext, "eglDestroyContext", 1);
	SYM(egl, CreateWindowSurface, "eglCreateWindowSurface", 1);
	SYM(egl, DestroySurface, "eglDestroySurface", 1);
	SYM(egl, MakeCurrent, "eglMakeCurrent", 1);
	SYM(egl, SwapBuffers, "eglSwapBuffers", 1);
	SYM(egl, GetError, "eglGetError", 1);
	SYM(egl, ReleaseThread, "eglReleaseThread", 0);
	if (!ok)
		return 0;
	if (!gl.h) {
		lg("GLESv2 library not loaded: GL entry points through eglGetProcAddress only");
		gl.h = RTLD_DEFAULT;
	}
	SYM(gl, GetString, "glGetString", 1);
	SYM(gl, GetIntegerv, "glGetIntegerv", 1);
	SYM(gl, GetError, "glGetError", 1);
	SYM(gl, ClearColor, "glClearColor", 1);
	SYM(gl, Clear, "glClear", 1);
	SYM(gl, Scissor, "glScissor", 1);
	SYM(gl, Enable, "glEnable", 1);
	SYM(gl, Disable, "glDisable", 1);
	SYM(gl, Viewport, "glViewport", 1);
	SYM(gl, Finish, "glFinish", 1);
	SYM(gl, BlendFunc, "glBlendFunc", 1);
	SYM(gl, ReadPixels, "glReadPixels", 1);
	SYM(gl, CreateShader, "glCreateShader", 1);
	SYM(gl, ShaderSource, "glShaderSource", 1);
	SYM(gl, CompileShader, "glCompileShader", 1);
	SYM(gl, GetShaderiv, "glGetShaderiv", 1);
	SYM(gl, GetShaderInfoLog, "glGetShaderInfoLog", 1);
	SYM(gl, CreateProgram, "glCreateProgram", 1);
	SYM(gl, AttachShader, "glAttachShader", 1);
	SYM(gl, BindAttribLocation, "glBindAttribLocation", 1);
	SYM(gl, LinkProgram, "glLinkProgram", 1);
	SYM(gl, GetProgramiv, "glGetProgramiv", 1);
	SYM(gl, GetProgramInfoLog, "glGetProgramInfoLog", 1);
	SYM(gl, UseProgram, "glUseProgram", 1);
	SYM(gl, GetUniformLocation, "glGetUniformLocation", 1);
	SYM(gl, Uniform1f, "glUniform1f", 1);
	SYM(gl, Uniform4f, "glUniform4f", 1);
	SYM(gl, VertexAttribPointer, "glVertexAttribPointer", 1);
	SYM(gl, EnableVertexAttribArray, "glEnableVertexAttribArray", 1);
	SYM(gl, DrawArrays, "glDrawArrays", 1);
	return ok;
}

static int log_dso(struct dl_phdr_info *info, size_t size, void *data)
{
	(void)size;
	(void)data;
	if (info->dlpi_name && info->dlpi_name[0])
		lg("  loaded: %s", info->dlpi_name);
	return 0;
}

/* Long extension strings: the length, the count, and which of the interesting ones are present. */
static void log_ext(const char *tag, const char *ext, const char *const *want)
{
	if (!ext) {
		lg("%s extensions: (null)", tag);
		return;
	}
	int count = 0;
	for (const char *p = ext; *p;) {
		while (*p == ' ')
			p++;
		if (!*p)
			break;
		count++;
		while (*p && *p != ' ')
			p++;
	}
	lg("%s extensions: %zu bytes, %d names", tag, strlen(ext), count);
	for (const char *const *w = want; *w; w++) {
		const size_t L = strlen(*w);
		int found = 0;
		for (const char *p = ext; (p = strstr(p, *w)) != NULL; p += L)
			if ((p == ext || p[-1] == ' ') && (p[L] == ' ' || p[L] == 0)) {
				found = 1;
				break;
			}
		lg("%s   %s %s", tag, *w, found ? "yes" : "no");
	}
}

/* -------------------------------------------------------------------------- GBM / EGL / GLES */

struct glctx {
	struct gbm_device *dev;
	struct gbm_surface *surf;
	EGLDisplay dpy;
	EGLConfig cfg;
	EGLContext ctx;
	EGLSurface esurf;
	int w, h, es_major;
	struct gbm_bo *cur_bo;
	struct {
		struct gbm_bo *bo;
		uint32_t fb;
	} fbs[8];
	int n_fbs;
	char renderer[128], version[128];
};

static const char *egl_err(void)
{
	static char s[16];
	snprintf(s, sizeof s, "0x%04x", egl.GetError ? egl.GetError() : 0);
	return s;
}

static int gl_init(struct glctx *g, int fd, int w, int h, uint32_t usage)
{
	memset(g, 0, sizeof *g);
	g->w = w;
	g->h = h;
	g->dpy = EGL_NO_DISPLAY;
	g->ctx = EGL_NO_CONTEXT;
	g->esurf = EGL_NO_SURFACE;
	if (!load_mesa()) {
		lg("Mesa: could not load libgbm/libEGL/libGLESv2 symbols");
		return -1;
	}
	double t = mono();
	g->dev = gbm.create_device(fd);
	if (!g->dev) {
		lg("gbm_create_device: failed (%s)", strerror(errno));
		return -1;
	}
	lg("gbm_create_device: ok in %.1f ms, backend %s", 1e3 * (mono() - t),
	   gbm.device_get_backend_name ? gbm.device_get_backend_name(g->dev) : "?");
	if (gbm.device_is_format_supported)
		lg("gbm XRGB8888 scanout+rendering supported: %d",
		   gbm.device_is_format_supported(g->dev, GBM_FORMAT_XRGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING));
	g->surf = gbm.surface_create(g->dev, (uint32_t)w, (uint32_t)h, GBM_FORMAT_XRGB8888, usage);
	if (!g->surf) {
		lg("gbm_surface_create %dx%d XRGB8888 usage 0x%x: failed (%s)", w, h, usage, strerror(errno));
		return -1;
	}
	lg("gbm_surface_create %dx%d XRGB8888 usage 0x%x: ok", w, h, usage);

	lg("EGL client extensions: %s", egl.QueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS) ?: "(none)");
	t = mono();
	if (egl.GetPlatformDisplay) {
		g->dpy = egl.GetPlatformDisplay(EGL_PLATFORM_GBM_KHR, g->dev, NULL);
		lg("eglGetPlatformDisplay(GBM): %s", g->dpy != EGL_NO_DISPLAY ? "ok" : egl_err());
	}
	if (g->dpy == EGL_NO_DISPLAY) {
		PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
		    (PFNEGLGETPLATFORMDISPLAYEXTPROC)egl.GetProcAddress("eglGetPlatformDisplayEXT");
		if (gpd) {
			g->dpy = gpd(EGL_PLATFORM_GBM_MESA, g->dev, NULL);
			lg("eglGetPlatformDisplayEXT(GBM): %s", g->dpy != EGL_NO_DISPLAY ? "ok" : egl_err());
		}
	}
	if (g->dpy == EGL_NO_DISPLAY) {
		g->dpy = egl.GetDisplay((EGLNativeDisplayType)g->dev);
		lg("eglGetDisplay(gbm): %s", g->dpy != EGL_NO_DISPLAY ? "ok" : egl_err());
	}
	if (g->dpy == EGL_NO_DISPLAY)
		return -1;
	EGLint maj = 0, min = 0;
	if (!egl.Initialize(g->dpy, &maj, &min)) {
		lg("eglInitialize: failed %s", egl_err());
		g->dpy = EGL_NO_DISPLAY;
		return -1;
	}
	lg("eglInitialize: EGL %d.%d in %.1f ms", maj, min, 1e3 * (mono() - t));
	lg("EGL_VENDOR: %s", egl.QueryString(g->dpy, EGL_VENDOR) ?: "?");
	lg("EGL_VERSION: %s", egl.QueryString(g->dpy, EGL_VERSION) ?: "?");
	lg("EGL_CLIENT_APIS: %s", egl.QueryString(g->dpy, EGL_CLIENT_APIS) ?: "?");
	const char *(*driver_name)(EGLDisplay) =
	    (const char *(*)(EGLDisplay))egl.GetProcAddress("eglGetDisplayDriverName");
	lg("EGL driver (EGL_MESA_query_driver): %s", driver_name ? (driver_name(g->dpy) ?: "?") : "n/a");
	static const char *const egl_want[] = {"EGL_KHR_platform_gbm",
					       "EGL_MESA_platform_gbm",
					       "EGL_KHR_surfaceless_context",
					       "EGL_KHR_fence_sync",
					       "EGL_KHR_wait_sync",
					       "EGL_ANDROID_native_fence_sync",
					       "EGL_KHR_image_base",
					       "EGL_EXT_image_dma_buf_import",
					       "EGL_EXT_image_dma_buf_import_modifiers",
					       "EGL_KHR_create_context",
					       "EGL_KHR_no_config_context",
					       "EGL_EXT_buffer_age",
					       "EGL_KHR_swap_buffers_with_damage",
					       "EGL_MESA_query_driver",
					       NULL};
	log_ext("EGL", egl.QueryString(g->dpy, EGL_EXTENSIONS), egl_want);

	if (!egl.BindAPI(EGL_OPENGL_ES_API)) {
		lg("eglBindAPI(GLES): failed %s", egl_err());
		return -1;
	}
	/* A config whose native visual is the GBM format; stencil 8 first (NanoVG uses it), then none. */
	for (int stencil = 8; stencil >= 0 && !g->cfg; stencil -= 8) {
		const EGLint attr[] = {EGL_SURFACE_TYPE,
				       EGL_WINDOW_BIT,
				       EGL_RED_SIZE,
				       8,
				       EGL_GREEN_SIZE,
				       8,
				       EGL_BLUE_SIZE,
				       8,
				       EGL_ALPHA_SIZE,
				       0,
				       EGL_STENCIL_SIZE,
				       stencil,
				       EGL_RENDERABLE_TYPE,
				       EGL_OPENGL_ES2_BIT,
				       EGL_NONE};
		EGLConfig cfgs[64];
		EGLint n = 0;
		if (!egl.ChooseConfig(g->dpy, attr, cfgs, 64, &n)) {
			lg("eglChooseConfig(stencil %d): failed %s", stencil, egl_err());
			continue;
		}
		lg("eglChooseConfig(stencil %d): %d configs", stencil, n);
		for (EGLint i = 0; i < n; i++) {
			EGLint vid = 0, r = 0, gg = 0, b = 0, a = 0, d = 0, s = 0, rt = 0, ms = 0;
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_NATIVE_VISUAL_ID, &vid);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_RED_SIZE, &r);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_GREEN_SIZE, &gg);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_BLUE_SIZE, &b);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_ALPHA_SIZE, &a);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_DEPTH_SIZE, &d);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_STENCIL_SIZE, &s);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_RENDERABLE_TYPE, &rt);
			egl.GetConfigAttrib(g->dpy, cfgs[i], EGL_SAMPLES, &ms);
			char fc[5];
			fourcc_str((uint32_t)vid, fc);
			const int pick = !g->cfg && (uint32_t)vid == GBM_FORMAT_XRGB8888;
			if (i < 12 || pick)
				lg("  config %d: visual %s rgba %d%d%d%d depth %d stencil %d samples %d renderable 0x%x%s", i, fc,
				   r, gg, b, a, d, s, ms, rt, pick ? "  <- picked" : "");
			if (pick)
				g->cfg = cfgs[i];
		}
	}
	if (!g->cfg) {
		lg("no EGL config with native visual XR24");
		return -1;
	}
	for (int v = 3; v >= 2 && g->ctx == EGL_NO_CONTEXT; v--) {
		const EGLint cattr[] = {EGL_CONTEXT_CLIENT_VERSION, v, EGL_NONE};
		g->ctx = egl.CreateContext(g->dpy, g->cfg, EGL_NO_CONTEXT, cattr);
		lg("eglCreateContext(GLES %d): %s", v, g->ctx != EGL_NO_CONTEXT ? "ok" : egl_err());
		if (g->ctx != EGL_NO_CONTEXT)
			g->es_major = v;
	}
	if (g->ctx == EGL_NO_CONTEXT)
		return -1;
	g->esurf = egl.CreateWindowSurface(g->dpy, g->cfg, (EGLNativeWindowType)(uintptr_t)g->surf, NULL);
	if (g->esurf == EGL_NO_SURFACE) {
		lg("eglCreateWindowSurface: failed %s", egl_err());
		return -1;
	}
	if (!egl.MakeCurrent(g->dpy, g->esurf, g->esurf, g->ctx)) {
		lg("eglMakeCurrent: failed %s", egl_err());
		return -1;
	}
	const char *s;
	lg("GL_VENDOR: %s", (s = (const char *)gl.GetString(GL_VENDOR)) ? s : "?");
	s = (const char *)gl.GetString(GL_RENDERER);
	snprintf(g->renderer, sizeof g->renderer, "%s", s ? s : "?");
	lg("GL_RENDERER: %s", g->renderer);
	s = (const char *)gl.GetString(GL_VERSION);
	snprintf(g->version, sizeof g->version, "%s", s ? s : "?");
	lg("GL_VERSION: %s", g->version);
	lg("GL_SHADING_LANGUAGE_VERSION: %s", (s = (const char *)gl.GetString(GL_SHADING_LANGUAGE_VERSION)) ? s : "?");
	if (strstr(g->renderer, "llvmpipe") || strstr(g->renderer, "softpipe") || strstr(g->renderer, "swrast"))
		lg("NOTE: GL_RENDERER is a software rasterizer, not the Mali-T760");
	static const char *const gl_want[] = {"GL_OES_EGL_image",
					      "GL_OES_EGL_image_external",
					      "GL_OES_texture_npot",
					      "GL_OES_rgb8_rgba8",
					      "GL_OES_packed_depth_stencil",
					      "GL_OES_depth24",
					      "GL_OES_vertex_array_object",
					      "GL_OES_mapbuffer",
					      "GL_EXT_texture_format_BGRA8888",
					      "GL_EXT_discard_framebuffer",
					      "GL_EXT_multisampled_render_to_texture",
					      "GL_KHR_debug",
					      "GL_EXT_texture_rg",
					      "GL_OES_standard_derivatives",
					      NULL};
	log_ext("GL", (const char *)gl.GetString(GL_EXTENSIONS), gl_want);
	GLint mt = 0, mr = 0, mv[2] = {0, 0}, sb = 0, va = 0, tu = 0;
	gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &mt);
	gl.GetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &mr);
	gl.GetIntegerv(GL_MAX_VIEWPORT_DIMS, mv);
	gl.GetIntegerv(GL_STENCIL_BITS, &sb);
	gl.GetIntegerv(GL_MAX_VERTEX_ATTRIBS, &va);
	gl.GetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &tu);
	lg("GL limits: max texture %d, max renderbuffer %d, max viewport %dx%d, stencil bits %d, vertex attribs %d, "
	   "texture units %d; error 0x%x",
	   mt, mr, mv[0], mv[1], sb, va, tu, gl.GetError());
	lg("shared objects loaded now:");
	dl_iterate_phdr(log_dso, NULL);
	gl.Viewport(0, 0, w, h);
	return 0;
}

static uint32_t gl_fb_for_bo(struct glctx *g, int fd, struct gbm_bo *bo)
{
	for (int i = 0; i < g->n_fbs; i++)
		if (g->fbs[i].bo == bo)
			return g->fbs[i].fb;
	const uint32_t handle = gbm.bo_get_handle(bo).u32, stride = gbm.bo_get_stride(bo);
	struct drm_mode_fb_cmd2 f = {.width = gbm.bo_get_width(bo),
				     .height = gbm.bo_get_height(bo),
				     .pixel_format = gbm.bo_get_format(bo),
				     .handles = {handle},
				     .pitches = {stride}};
	if (xioctl(fd, DRM_IOCTL_MODE_ADDFB2, &f) == -1) {
		lg("ADDFB2 for gbm bo: %s", strerror(errno));
		return 0;
	}
	char fc[5];
	fourcc_str(f.pixel_format, fc);
	lg("gbm bo %d: %ux%u %s stride %u handle %u modifier 0x%llx -> fb %u", g->n_fbs, f.width, f.height, fc, stride,
	   handle, gbm.bo_get_modifier ? (unsigned long long)gbm.bo_get_modifier(bo) : 0ULL, f.fb_id);
	if (g->n_fbs < (int)ARRAY_LEN(g->fbs)) {
		g->fbs[g->n_fbs].bo = bo;
		g->fbs[g->n_fbs].fb = f.fb_id;
		g->n_fbs++;
	}
	return f.fb_id;
}

/* Swap, and if k is set show the new front buffer on the CRTC (waits for the flip). Returns 1 on a
 * shown frame, 0 on a timeout, -1 on an error. t_swap gets the time eglSwapBuffers took. */
static int gl_present(struct glctx *g, struct kms *k, double *t_swap)
{
	const double t = mono();
	if (!egl.SwapBuffers(g->dpy, g->esurf)) {
		lg("eglSwapBuffers: failed %s", egl_err());
		return -1;
	}
	if (t_swap)
		*t_swap = mono() - t;
	struct gbm_bo *bo = gbm.surface_lock_front_buffer(g->surf);
	if (!bo) {
		lg("gbm_surface_lock_front_buffer: failed");
		return -1;
	}
	int r = 1;
	if (k) {
		const uint32_t fb = gl_fb_for_bo(g, k->fd, bo);
		r = fb ? kms_show(k, fb) : -1;
	}
	if (g->cur_bo)
		gbm.surface_release_buffer(g->surf, g->cur_bo);
	g->cur_bo = bo;
	return r;
}

static void gl_teardown(struct glctx *g, int fd)
{
	for (int i = 0; i < g->n_fbs; i++)
		xioctl(fd, DRM_IOCTL_MODE_RMFB, &g->fbs[i].fb);
	g->n_fbs = 0;
	if (g->dpy != EGL_NO_DISPLAY) {
		egl.MakeCurrent(g->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (g->esurf != EGL_NO_SURFACE)
			egl.DestroySurface(g->dpy, g->esurf);
		if (g->ctx != EGL_NO_CONTEXT)
			egl.DestroyContext(g->dpy, g->ctx);
	}
	if (g->cur_bo && g->surf)
		gbm.surface_release_buffer(g->surf, g->cur_bo);
	g->cur_bo = NULL;
	if (g->dpy != EGL_NO_DISPLAY)
		egl.Terminate(g->dpy);
	if (egl.ReleaseThread)
		egl.ReleaseThread();
	if (g->surf)
		gbm.surface_destroy(g->surf);
	if (g->dev)
		gbm.device_destroy(g->dev);
	memset(g, 0, sizeof *g);
	lg("GL torn down");
}

struct gl_target {
	int fbh;
};

/* Scissored clear: GL's origin is bottom-left; window surfaces on GBM show GL's bottom row at the
 * bottom of the scanout, so the same pattern should look the same as the CPU one. */
static void gl_rect(void *ctx, int x, int y, int w, int h, uint32_t rgb)
{
	const struct gl_target *t = ctx;
	gl.Enable(GL_SCISSOR_TEST);
	gl.Scissor(x, t->fbh - y - h, w, h);
	gl.ClearColor((float)((rgb >> 16) & 255) / 255.f, (float)((rgb >> 8) & 255) / 255.f, (float)(rgb & 255) / 255.f,
		      1.f);
	gl.Clear(GL_COLOR_BUFFER_BIT);
	gl.Disable(GL_SCISSOR_TEST);
}

static GLuint gl_program(void)
{
	static const char *vs = "attribute vec2 p;\n"
				"varying vec2 v;\n"
				"void main() { v = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }\n";
	static const char *fs = "precision mediump float;\n"
				"varying vec2 v;\n"
				"uniform float t;\n"
				"uniform vec4 c;\n"
				"void main() {\n"
				"  float s = 0.5 + 0.5 * sin(t + v.x * 6.0 + v.y * 4.0);\n"
				"  gl_FragColor = vec4(c.rgb * s, c.a);\n"
				"}\n";
	const char *src[2] = {vs, fs};
	const GLenum type[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
	GLuint sh[2];
	const double t0 = mono();
	for (int i = 0; i < 2; i++) {
		sh[i] = gl.CreateShader(type[i]);
		gl.ShaderSource(sh[i], 1, &src[i], NULL);
		gl.CompileShader(sh[i]);
		GLint ok = 0;
		gl.GetShaderiv(sh[i], GL_COMPILE_STATUS, &ok);
		if (!ok) {
			char log[512] = "";
			gl.GetShaderInfoLog(sh[i], sizeof log, NULL, log);
			lg("shader %d compile failed: %s", i, log);
			return 0;
		}
	}
	const GLuint p = gl.CreateProgram();
	gl.AttachShader(p, sh[0]);
	gl.AttachShader(p, sh[1]);
	gl.BindAttribLocation(p, 0, "p");
	gl.LinkProgram(p);
	GLint ok = 0;
	gl.GetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512] = "";
		gl.GetProgramInfoLog(p, sizeof log, NULL, log);
		lg("program link failed: %s", log);
		return 0;
	}
	lg("shader program: compiled and linked in %.1f ms", 1e3 * (mono() - t0));
	return p;
}

/* One frame of load: clear, `layers` full-screen blended quads with a sine shader, a moving bar. */
static void gl_frame(struct glctx *g, GLuint prog, int frame, int layers)
{
	static const GLfloat quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
	gl.ClearColor(0.05f, 0.05f, 0.08f, 1.f);
	gl.Clear(GL_COLOR_BUFFER_BIT);
	if (prog) {
		gl.UseProgram(prog);
		const GLint ut = gl.GetUniformLocation(prog, "t"), uc = gl.GetUniformLocation(prog, "c");
		gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
		gl.EnableVertexAttribArray(0);
		gl.Enable(GL_BLEND);
		gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		for (int l = 0; l < layers; l++) {
			gl.Uniform1f(ut, 0.05f * (float)frame + (float)l);
			gl.Uniform4f(uc, l & 1 ? 1.f : 0.3f, l & 2 ? 1.f : 0.4f, 0.8f, 0.3f);
			gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}
		gl.Disable(GL_BLEND);
		gl.UseProgram(0);
	}
	struct gl_target t = {g->h};
	const int LW = g->h > g->w ? g->h : g->w;
	lrect(gl_rect, &t, g->h > g->w ? 270 : 0, g->w, g->h, (frame * 8) % (LW - 40), 300, 40, 200, 0xffffff);
}

/* ------------------------------------------------------------------------------------- modes */

static int mode_info(void)
{
	lg("mode info: read-only; no master request, no mode set, no Mesa");
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; i < 8; i++) {
			char path[32];
			snprintf(path, sizeof path, pass ? "/dev/dri/renderD%d" : "/dev/dri/card%d", pass ? 128 + i : i);
			const int fd = open(path, O_RDWR | O_CLOEXEC);
			if (fd == -1) {
				if (errno != ENOENT)
					lg("%s: open: %s", path, strerror(errno));
				continue;
			}
			log_version(fd, path);
			if (!pass) {
				lg("%s: this process is master: %s", path, is_master(fd) ? "yes" : "no");
				log_caps(fd, path);
				struct drm_set_client_cap cc = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
				if (xioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cc) == -1)
					lg("%s: universal planes: %s", path, strerror(errno));
				log_kms(fd, path);
			}
			close(fd);
		}
	char tp[64], tn[128];
	const int tfd = touch_open(tp, sizeof tp, tn, sizeof tn);
	if (tfd == -1)
		lg("touch: no device with absolute axes");
	else {
		touch_info(tfd, tp, tn);
		close(tfd);
	}
	lg("RESULT info done");
	return 0;
}

static int mode_gl(const char *node, int frames)
{
	lg("mode gl: Mesa on %s, no display, no master; %d frames", node, frames);
	const int fd = open(node, O_RDWR | O_CLOEXEC);
	if (fd == -1) {
		lg("%s: open: %s", node, strerror(errno));
		return 1;
	}
	log_version(fd, node);
	struct glctx g;
	const int w = 800, h = 1280;
	if (gl_init(&g, fd, w, h, GBM_BO_USE_RENDERING) != 0) {
		lg("RESULT gl failed at setup (see above)");
		gl_teardown(&g, fd);
		close(fd);
		return 1;
	}
	gl.ClearColor(1.f, 0.f, 0.f, 1.f);
	gl.Clear(GL_COLOR_BUFFER_BIT);
	unsigned char px[4] = {0, 0, 0, 0};
	gl.ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	lg("readback after a red clear: %u %u %u %u (expect 255 0 0 255), GL error 0x%x", px[0], px[1], px[2], px[3],
	   gl.GetError());
	const GLuint prog = gl_program();
	struct series s_gpu, s_swap;
	series_init(&s_gpu, "draw+glFinish (4 layers)", frames);
	series_init(&s_swap, "eglSwapBuffers", frames);
	for (int f = 0; f < frames; f++) {
		const double t = mono();
		gl_frame(&g, prog, f, 4);
		gl.Finish();
		series_add(&s_gpu, mono() - t);
		double ts = 0;
		if (gl_present(&g, NULL, &ts) < 0)
			break;
		series_add(&s_swap, ts);
	}
	lg("GL error after the loop: 0x%x", gl.GetError());
	series_report("gl", &s_gpu);
	series_report("gl", &s_swap);
	lg("RESULT gl renderer \"%s\" version \"%s\" context ES %d", g.renderer, g.version, g.es_major);
	series_free(&s_gpu);
	series_free(&s_swap);
	gl_teardown(&g, fd);
	close(fd);
	return 0;
}

static int mode_draw(int frames, double hold, double touch_s)
{
	const char *card = getenv("KERN_DRM_CARD") ? getenv("KERN_DRM_CARD") : "/dev/dri/card0";
	lg("mode draw: %s, %d frames, hold %.1f s, touch %.1f s", card, frames, hold, touch_s);
	struct kms k;
	memset(&k, 0, sizeof k);
	k.fd = open(card, O_RDWR | O_CLOEXEC);
	if (k.fd == -1) {
		lg("%s: open: %s", card, strerror(errno));
		return 1;
	}
	log_version(k.fd, card);
	lg("%s: master right after open: %s", card, is_master(k.fd) ? "yes" : "no");
	const int sm = xioctl(k.fd, DRM_IOCTL_SET_MASTER, NULL);
	lg("%s: SET_MASTER: %s", card, sm == 0 ? "ok" : strerror(errno));
	const int master = is_master(k.fd);
	lg("%s: master now: %s", card, master ? "yes" : "no");
	log_caps(k.fd, card);
	struct drm_set_client_cap cc = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
	xioctl(k.fd, DRM_IOCTL_SET_CLIENT_CAP, &cc);
	log_kms(k.fd, card);
	if (!master) {
		lg("RESULT draw: not master (is MPC still running?); nothing drawn");
		close(k.fd);
		return 1;
	}
	if (kms_pick(&k) != 0) {
		close(k.fd);
		return 1;
	}

	/* 1. CPU dumb buffers: mode set, two patterns, flip timing. Independent of Mesa. */
	struct dumb d[2];
	memset(d, 0, sizeof d);
	int dumb_ok = dumb_create(&k, &d[0]) == 0 && dumb_create(&k, &d[1]) == 0;
	int modeset_ok = 0;
	struct series s_dvbl, s_dfill, s_dwait;
	series_init(&s_dvbl, "dumb vblank interval (event timestamps)", 120);
	series_init(&s_dfill, "dumb CPU full-frame write", 120);
	series_init(&s_dwait, "dumb flip ioctl to event", 120);
	if (dumb_ok) {
		struct cpu_target t0 = {d[0].map, d[0].pitch, k.w, k.h}, t1 = {d[1].map, d[1].pitch, k.w, k.h};
		draw_pattern(cpu_rect, &t0, 270, k.w, k.h, 1);
		lg("SHOW pattern 1 dot: CPU, rotate 270 (kern-ui's default)");
		modeset_ok = kms_show(&k, d[0].fb) == 1;
		sleep_s(hold);
		draw_pattern(cpu_rect, &t1, 90, k.w, k.h, 2);
		lg("SHOW pattern 2 dots: CPU, rotate 90");
		if (kms_show(&k, d[1].fb) == 1)
			lg("flip: ok, wait %.2f ms", 1e3 * k.flip_wait);
		sleep_s(hold);
		lg("dumb flip timing: 120 frames, a full-frame CPU write each");
		double last_ev = 0;
		unsigned last_seq = 0;
		int missed = 0;
		for (int f = 0; f < 120; f++) {
			struct dumb *b = &d[f & 1];
			const double t = mono();
			for (int y = 0; y < k.h; y++) {
				uint32_t *row = (uint32_t *)(void *)(b->map + (size_t)y * b->pitch);
				const uint32_t c = ((uint32_t)(y + f * 8) & 255) * 0x010101u;
				for (int x = 0; x < k.w; x++)
					row[x] = c;
			}
			series_add(&s_dfill, mono() - t);
			if (kms_flip(&k, b->fb) != 1)
				break;
			series_add(&s_dwait, k.flip_wait);
			if (f > 0) {
				series_add(&s_dvbl, k.ev_time - last_ev);
				if (k.ev_seq - last_seq > 1)
					missed += (int)(k.ev_seq - last_seq - 1);
			}
			last_ev = k.ev_time;
			last_seq = k.ev_seq;
		}
		series_report("dumb", &s_dvbl);
		series_report("dumb", &s_dfill);
		series_report("dumb", &s_dwait);
		lg("dumb: %d vblanks missed (sequence gaps)", missed);
	} else {
		lg("dumb buffers unavailable; the GL path does the first mode set");
	}

	/* 2. GBM / EGL / GLES on card0 (Mesa's kmsro: rockchip display + panfrost render node). */
	struct glctx g;
	int gl_ok = gl_init(&g, k.fd, k.w, k.h, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING) == 0;
	struct series s_vbl, s_draw, s_swap, s_wait, s_period, s_gpu;
	series_init(&s_vbl, "vblank interval (event timestamps)", frames);
	series_init(&s_draw, "frame CPU (draw calls + eglSwapBuffers)", frames);
	series_init(&s_swap, "eglSwapBuffers", frames);
	series_init(&s_wait, "flip ioctl to event", frames);
	series_init(&s_period, "loop period", frames);
	series_init(&s_gpu, "draw+glFinish", 30);
	int gl_missed = 0, gl_frames = 0;
	if (gl_ok) {
		struct gl_target gt = {k.h};
		static const struct {
			float r, g, b;
			const char *name;
		} cl[] = {{1, 0, 0, "red"}, {0, 1, 0, "green"}, {0, 0, 1, "blue"}};
		for (size_t i = 0; i < ARRAY_LEN(cl); i++) {
			gl.ClearColor(cl[i].r, cl[i].g, cl[i].b, 1.f);
			gl.Clear(GL_COLOR_BUFFER_BIT);
			const int r = gl_present(&g, &k, NULL);
			lg("SHOW GL clear %s: %s", cl[i].name, r == 1 ? "shown" : "FAILED");
			if (r == 1 && !modeset_ok)
				modeset_ok = 1;
			sleep_s(0.7);
		}
		unsigned char px[4] = {0, 0, 0, 0};
		gl.ClearColor(1.f, 0.f, 0.f, 1.f);
		gl.Clear(GL_COLOR_BUFFER_BIT);
		gl.ReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
		lg("readback after a red clear: %u %u %u %u (expect 255 0 0 255), GL error 0x%x", px[0], px[1], px[2],
		   px[3], gl.GetError());
		draw_pattern(gl_rect, &gt, 270, k.w, k.h, 3);
		lg("SHOW pattern 3 dots: GL, rotate 270: %s", gl_present(&g, &k, NULL) == 1 ? "shown" : "FAILED");
		sleep_s(hold);
		draw_pattern(gl_rect, &gt, 90, k.w, k.h, 4);
		lg("SHOW pattern 4 dots: GL, rotate 90: %s", gl_present(&g, &k, NULL) == 1 ? "shown" : "FAILED");
		sleep_s(hold);
		const GLuint prog = gl_program();
		lg("GL timing with glFinish: 30 frames, 4 blended full-screen layers");
		for (int f = 0; f < 30; f++) {
			const double t = mono();
			gl_frame(&g, prog, f, 4);
			gl.Finish();
			series_add(&s_gpu, mono() - t);
			if (gl_present(&g, &k, NULL) != 1)
				break;
		}
		lg("SHOW GL timing: %d frames, pipelined (no glFinish), moving white bar", frames);
		double last_ev = 0, last_loop = 0;
		unsigned last_seq = 0;
		for (int f = 0; f < frames; f++) {
			const double t = mono();
			gl_frame(&g, prog, f, 4);
			double ts = 0;
			const int r = gl_present(&g, &k, &ts);
			if (r != 1)
				break;
			gl_frames++;
			series_add(&s_draw, mono() - t - k.flip_wait);
			series_add(&s_swap, ts);
			series_add(&s_wait, k.flip_wait);
			if (f > 0) {
				series_add(&s_vbl, k.ev_time - last_ev);
				series_add(&s_period, t - last_loop);
				if (k.ev_seq - last_seq > 1)
					gl_missed += (int)(k.ev_seq - last_seq - 1);
			}
			last_ev = k.ev_time;
			last_seq = k.ev_seq;
			last_loop = t;
		}
		lg("GL error after the loop: 0x%x", gl.GetError());
		series_report("gl", &s_gpu);
		series_report("gl", &s_vbl);
		series_report("gl", &s_period);
		series_report("gl", &s_draw);
		series_report("gl", &s_swap);
		series_report("gl", &s_wait);
		lg("gl: %d of %d frames shown, %d vblanks missed (sequence gaps)", gl_frames, frames, gl_missed);
	} else {
		lg("EGL/GLES failed: only the CPU dumb-buffer path was measured");
	}

	/* 3. Touch: corner targets on the CPU buffer (GBM buffers leave the CRTC first), then capture. */
	if (dumb_ok) {
		struct cpu_target t0 = {d[0].map, d[0].pitch, k.w, k.h};
		draw_pattern(cpu_rect, &t0, 270, k.w, k.h, 5);
		lg("SHOW pattern 5 dots: CPU, rotate 270, touch targets: %s",
		   kms_setcrtc(&k, d[0].fb) == 0 ? "shown" : "FAILED");
	}
	char renderer[128], version[128];
	const int es_major = g.es_major;
	snprintf(renderer, sizeof renderer, "%s", gl_ok ? g.renderer : "-");
	snprintf(version, sizeof version, "%s", gl_ok ? g.version : "-");
	if (gl_ok || g.dev)
		gl_teardown(&g, k.fd);
	char tp[64], tn[128];
	const int tfd = touch_open(tp, sizeof tp, tn, sizeof tn);
	if (tfd == -1)
		lg("touch: no device with absolute axes");
	else {
		touch_info(tfd, tp, tn);
		lg("TOUCH NOW for %.0f s: the red corner, then green, then blue, then white, about 1 s each; then a "
		   "two-finger and a five-finger touch anywhere",
		   touch_s);
		touch_capture(tfd, touch_s);
		close(tfd);
	}

	lg("RESULT draw master %s modeset %s dumb %s egl/gles %s renderer \"%s\" version \"%s\" ES %d",
	   master ? "yes" : "no", modeset_ok ? "yes" : "no", dumb_ok ? "yes" : "no", gl_ok ? "yes" : "no", renderer,
	   version, gl_ok ? es_major : 0);
	series_free(&s_dvbl);
	series_free(&s_dfill);
	series_free(&s_dwait);
	series_free(&s_vbl);
	series_free(&s_draw);
	series_free(&s_swap);
	series_free(&s_wait);
	series_free(&s_period);
	series_free(&s_gpu);
	dumb_destroy(&k, &d[0]);
	dumb_destroy(&k, &d[1]);
	lg("%s: DROP_MASTER: %s", card, xioctl(k.fd, DRM_IOCTL_DROP_MASTER, NULL) == 0 ? "ok" : strerror(errno));
	close(k.fd);
	lg("card closed; MPC sets its own mode when acvs restarts");
	return 0;
}

/* ------------------------------------------------------------------------- touch mode: guided */

/* Contact state from the multi-touch protocol (type B). */
struct tstate {
	struct {
		int active, x, y;
	} s[16];
	int cur, active, downs, dx, dy; /* downs: touch-downs since the caller last cleared it; dx, dy: the last one */
	int max_active;                 /* most contacts at once since the caller last cleared it */
	int px[16], py[16], pn;         /* positions at max_active */
	int reports;
};

/* Reads touch events for up to ms milliseconds; logs every down and up with raw positions. */
static void touch_pump(int fd, struct tstate *t, int ms)
{
	struct pollfd p = {fd, POLLIN, 0};
	if (poll(&p, 1, ms) <= 0)
		return;
	struct input_event evs[64];
	const ssize_t n = read(fd, evs, sizeof evs);
	for (int i = 0; n > 0 && i < (int)(n / (ssize_t)sizeof evs[0]); i++) {
		const struct input_event *e = &evs[i];
		if (e->type == EV_ABS && e->code == ABS_MT_SLOT)
			t->cur = (e->value >= 0 && e->value < 16) ? e->value : 0;
		else if (e->type == EV_ABS && e->code == ABS_MT_TRACKING_ID) {
			if (e->value == -1) {
				if (t->s[t->cur].active)
					lg("touch up   slot %d raw %d,%d", t->cur, t->s[t->cur].x, t->s[t->cur].y);
				t->s[t->cur].active = 0;
			} else
				t->s[t->cur].active = 2;
		} else if (e->type == EV_ABS && e->code == ABS_MT_POSITION_X)
			t->s[t->cur].x = e->value;
		else if (e->type == EV_ABS && e->code == ABS_MT_POSITION_Y)
			t->s[t->cur].y = e->value;
		else if (e->type == EV_SYN && e->code == SYN_DROPPED)
			lg("touch SYN_DROPPED");
		else if (e->type == EV_SYN && e->code == SYN_REPORT) {
			t->reports++;
			int a = 0;
			for (int k = 0; k < 16; k++) {
				if (t->s[k].active == 2) {
					t->s[k].active = 1;
					t->downs++;
					t->dx = t->s[k].x;
					t->dy = t->s[k].y;
					lg("touch down slot %d raw %d,%d", k, t->s[k].x, t->s[k].y);
				}
				a += t->s[k].active != 0;
			}
			t->active = a;
			if (a > t->max_active) {
				t->max_active = a;
				t->pn = 0;
				for (int k = 0; k < 16; k++)
					if (t->s[k].active) {
						t->px[t->pn] = t->s[k].x;
						t->py[t->pn] = t->s[k].y;
						t->pn++;
					}
			}
		}
	}
}

/* Target centres in framebuffer pixels: the four corners, then an off-centre point that breaks the symmetry. */
#define TGT 280
static void target_centre(int c, int w, int h, int *x, int *y)
{
	switch (c) {
	case 1: *x = TGT / 2; *y = TGT / 2; break;
	case 2: *x = w - TGT / 2; *y = TGT / 2; break;
	case 3: *x = w - TGT / 2; *y = h - TGT / 2; break;
	case 4: *x = TGT / 2; *y = h - TGT / 2; break;
	default: *x = w * 3 / 10; *y = h * 7 / 10; break;
	}
}

/* One step's screen in framebuffer coordinates (no rotation assumed): a flashing yellow target with a red
 * centre, or n full-height bars for the multi-finger steps. */
static void touch_screen(rect_fn f, void *ctx, int w, int h, int target, int bars, int bright, uint32_t bar_rgb)
{
	f(ctx, 0, 0, w, h, 0x101010);
	if (target >= 1) {
		int cx, cy;
		target_centre(target, w, h, &cx, &cy);
		f(ctx, cx - TGT / 2, cy - TGT / 2, TGT, TGT, bright ? 0xffff00 : 0x705000);
		f(ctx, cx - 20, cy - 20, 40, 40, 0xff0000);
	} else {
		const int gap = w / (bars + 1);
		for (int i = 0; i < bars; i++)
			f(ctx, gap * (i + 1) - 30, 80, 60, h - 160, bright ? bar_rgb : (bar_rgb >> 1) & 0x7f7f7f);
	}
}

struct tpath {
	struct kms *k;
	struct dumb *d; /* CPU path: two dumb buffers */
	struct glctx *g; /* GPU path when set */
};

/* Shows the step's screen, bright and dim alternating every 250 ms, until the taps or contacts arrive or
 * the timeout. need 1: one touch-down; need > 1: that many contacts at once. */
static int touch_step(struct tpath *pa, int tfd, struct tstate *ts, int target, int bars, uint32_t bar, double timeout,
		      int need)
{
	struct kms *k = pa->k;
	struct cpu_target a = {0}, b = {0};
	if (!pa->g) {
		a = (struct cpu_target){pa->d[0].map, pa->d[0].pitch, k->w, k->h};
		b = (struct cpu_target){pa->d[1].map, pa->d[1].pitch, k->w, k->h};
		touch_screen(cpu_rect, &a, k->w, k->h, target, bars, 1, bar);
		touch_screen(cpu_rect, &b, k->w, k->h, target, bars, 0, bar);
	}
	for (double t0 = mono(); ts->active && mono() - t0 < 5;) /* the last step's fingers lift first */
		touch_pump(tfd, ts, 50);
	ts->downs = 0;
	ts->max_active = 0;
	ts->pn = 0;
	const double t0 = mono();
	int f = 0;
	double next = 0;
	while (mono() - t0 < timeout) {
		if (mono() >= next) {
			if (pa->g) {
				struct gl_target gt = {k->h};
				touch_screen(gl_rect, &gt, k->w, k->h, target, bars, !(f & 1), bar);
				gl_present(pa->g, k, NULL);
			} else
				kms_show(k, pa->d[f & 1].fb);
			f++;
			next = mono() + 0.25;
		}
		touch_pump(tfd, ts, 30);
		if (need == 1 && ts->downs > 0)
			return 1;
		if (need > 1 && ts->max_active >= need) {
			for (double t1 = mono(); mono() - t1 < 0.3;) /* let the other fingers land */
				touch_pump(tfd, ts, 30);
			return 1;
		}
	}
	return 0;
}

/* No libm: the binary links libc and libdl only. */
static double dabs(double x) { return x < 0 ? -x : x; }
static double dist(double a, double b)
{
	double q = a * a + b * b, r = q > 1 ? q : 1;
	for (int i = 0; i < 40; i++)
		r = 0.5 * (r + q / r);
	return q > 0 ? r : 0;
}

/* Least squares fb = A * (raw x, raw y, 1) over n taps; returns 0 if singular. */
static int fit_affine(int n, const double *rx, const double *ry, const double *v, double out[3])
{
	double m[3][4] = {{0}};
	for (int i = 0; i < n; i++) {
		const double r[3] = {rx[i], ry[i], 1};
		for (int a = 0; a < 3; a++) {
			for (int b = 0; b < 3; b++)
				m[a][b] += r[a] * r[b];
			m[a][3] += r[a] * v[i];
		}
	}
	for (int c = 0; c < 3; c++) {
		int piv = c;
		for (int r = c + 1; r < 3; r++)
			if (dabs(m[r][c]) > dabs(m[piv][c]))
				piv = r;
		if (dabs(m[piv][c]) < 1e-9)
			return 0;
		for (int x = 0; x < 4; x++) {
			const double t = m[c][x];
			m[c][x] = m[piv][x];
			m[piv][x] = t;
		}
		for (int r = 0; r < 3; r++)
			if (r != c) {
				const double q = m[r][c] / m[c][c];
				for (int x = c; x < 4; x++)
					m[r][x] -= q * m[c][x];
			}
	}
	for (int c = 0; c < 3; c++)
		out[c] = m[c][3] / m[c][c];
	return 1;
}

/* Guided touch check, nothing for the owner to report: one flashing target at a time at known framebuffer
 * positions (four corners and an off-centre point), drawn first by the CPU (dumb buffers) and then by the GPU
 * (GBM/EGL, scissored clears); then two and five fingers. The CPU taps give the touch-to-framebuffer mapping;
 * the off-centre and GPU taps check it, and show whether the GPU path lands where the CPU path does. */
static int mode_touch(double timeout)
{
	const char *card = getenv("KERN_DRM_CARD") ? getenv("KERN_DRM_CARD") : "/dev/dri/card0";
	lg("mode touch: %s, %.0f s per step", card, timeout);
	struct kms k;
	memset(&k, 0, sizeof k);
	k.fd = open(card, O_RDWR | O_CLOEXEC);
	if (k.fd == -1) {
		lg("%s: open: %s", card, strerror(errno));
		return 1;
	}
	xioctl(k.fd, DRM_IOCTL_SET_MASTER, NULL);
	if (!is_master(k.fd)) {
		lg("RESULT touch: not master (is MPC still running?); nothing drawn");
		close(k.fd);
		return 1;
	}
	if (kms_pick(&k) != 0) {
		close(k.fd);
		return 1;
	}
	struct dumb d[2];
	memset(d, 0, sizeof d);
	if (dumb_create(&k, &d[0]) != 0 || dumb_create(&k, &d[1]) != 0) {
		lg("RESULT touch: no dumb buffers");
		close(k.fd);
		return 1;
	}
	char tp[64], tn[128];
	const int tfd = touch_open(tp, sizeof tp, tn, sizeof tn);
	if (tfd == -1) {
		lg("RESULT touch: no device with absolute axes");
		dumb_destroy(&k, &d[0]);
		dumb_destroy(&k, &d[1]);
		close(k.fd);
		return 1;
	}
	touch_info(tfd, tp, tn);
	struct tstate ts;
	memset(&ts, 0, sizeof ts);
	double rx[2][5], ry[2][5];
	int hit[2][5] = {{0}};
	struct glctx g;
	memset(&g, 0, sizeof g);
	for (int path = 0; path < 2; path++) {
		struct tpath pa = {&k, d, NULL};
		if (path == 1) {
			if (gl_init(&g, k.fd, k.w, k.h, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING) != 0) {
				lg("GPU path: EGL/GLES failed, GPU targets skipped");
				break;
			}
			pa.g = &g;
		}
		for (int c = 1; c <= 5; c++) {
			int cx, cy;
			target_centre(c, k.w, k.h, &cx, &cy);
			lg("TARGET %s %d of 5 at framebuffer %d,%d: tap the flashing yellow square", path ? "GPU" : "CPU", c, cx,
			   cy);
			if (touch_step(&pa, tfd, &ts, c, 0, 0, timeout, 1)) {
				rx[path][c - 1] = ts.dx;
				ry[path][c - 1] = ts.dy;
				hit[path][c - 1] = 1;
				lg("RESULT %s target %d (fb %d,%d) tapped at raw %d,%d", path ? "GPU" : "CPU", c, cx, cy, ts.dx, ts.dy);
			} else
				lg("RESULT %s target %d (fb %d,%d): no tap within %.0f s, skipped", path ? "GPU" : "CPU", c, cx, cy,
				   timeout);
		}
	}
	static const int fingers[] = {2, 5};
	static const uint32_t colour[] = {0x00ff00, 0x00a0ff};
	for (int i = 0; i < 2; i++) {
		struct tpath pa = {&k, d, g.dpy != EGL_NO_DISPLAY && g.surf ? &g : NULL};
		lg("FINGERS %d (%d bars on the screen): put %d fingers on the screen at once", fingers[i], fingers[i],
		   fingers[i]);
		const int got = touch_step(&pa, tfd, &ts, 0, fingers[i], colour[i], timeout, fingers[i]);
		char pos[256] = "";
		for (int j = 0, o = 0; j < ts.pn && o < (int)sizeof pos - 16; j++)
			o += snprintf(pos + o, sizeof pos - (size_t)o, " %d,%d", ts.px[j], ts.py[j]);
		lg("RESULT fingers %d: %s, most contacts at once %d, raw%s", fingers[i], got ? "seen" : "not seen",
		   ts.max_active, pos);
	}
	if (g.surf) {
		struct gl_target gt = {k.h};
		gl_rect(&gt, 0, 0, k.w, k.h, 0x00a000);
		gl_present(&g, &k, NULL);
	}

	/* The mapping, from the CPU corner taps (targets 1-4); target 5 and the GPU taps check it. */
	double fx[5], fy[5], ax[5], ay[5], cxs[3], cys[3];
	int n = 0;
	for (int c = 1; c <= 4; c++)
		if (hit[0][c - 1]) {
			int cx, cy;
			target_centre(c, k.w, k.h, &cx, &cy);
			ax[n] = rx[0][c - 1];
			ay[n] = ry[0][c - 1];
			fx[n] = cx;
			fy[n] = cy;
			n++;
		}
	if (n >= 3 && fit_affine(n, ax, ay, fx, cxs) && fit_affine(n, ax, ay, fy, cys)) {
		lg("RESULT mapping (CPU corners, %d taps): fb x = %.4f*raw_x %+.4f*raw_y %+.1f; fb y = %.4f*raw_x %+.4f*raw_y %+.1f",
		   n, cxs[0], cxs[1], cxs[2], cys[0], cys[1], cys[2]);
		const int swap = dabs(cxs[1]) > dabs(cxs[0]);
		const double sx = swap ? cxs[1] : cxs[0], sy = swap ? cys[0] : cys[1];
		lg("RESULT axes: fb x follows raw %s (%s), fb y follows raw %s (%s)", swap ? "y" : "x",
		   sx > 0 ? "same direction" : "mirrored", swap ? "x" : "y", sy > 0 ? "same direction" : "mirrored");
		for (int path = 0; path < 2; path++)
			for (int c = 1; c <= 5; c++) {
				if (!hit[path][c - 1] || (path == 0 && c < 5))
					continue;
				int cx, cy;
				target_centre(c, k.w, k.h, &cx, &cy);
				const double px = cxs[0] * rx[path][c - 1] + cxs[1] * ry[path][c - 1] + cxs[2];
				const double py = cys[0] * rx[path][c - 1] + cys[1] * ry[path][c - 1] + cys[2];
				lg("RESULT check %s target %d: drawn at fb %d,%d, tap maps to %.0f,%.0f (off by %.0f px; y-flipped "
				   "would be off by %.0f px)",
				   path ? "GPU" : "CPU", c, cx, cy, px, py, dist(px - cx, py - cy), dist(px - cx, py - (k.h - cy)));
			}
	} else
		lg("RESULT mapping: fewer than 3 CPU corner taps, no mapping");
	lg("RESULT touch: CPU %d of 5, GPU %d of 5 targets tapped; %d touch reports in all",
	   hit[0][0] + hit[0][1] + hit[0][2] + hit[0][3] + hit[0][4], hit[1][0] + hit[1][1] + hit[1][2] + hit[1][3] + hit[1][4],
	   ts.reports);
	sleep_s(1.0);
	close(tfd);
	if (g.dpy != EGL_NO_DISPLAY || g.dev)
		gl_teardown(&g, k.fd);
	dumb_destroy(&k, &d[0]);
	dumb_destroy(&k, &d[1]);
	lg("%s: DROP_MASTER: %s", card, xioctl(k.fd, DRM_IOCTL_DROP_MASTER, NULL) == 0 ? "ok" : strerror(errno));
	close(k.fd);
	return 0;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGALRM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);
	const char *mode = argc > 1 ? argv[1] : "info";
	lg("kern-drm %s, pid %d", mode, (int)getpid());
	if (!strcmp(mode, "info")) {
		alarm(30);
		return mode_info();
	}
	if (!strcmp(mode, "gl")) {
		alarm(60);
		return mode_gl(argc > 2 ? argv[2] : "/dev/dri/renderD128", argc > 3 ? atoi(argv[3]) : 120);
	}
	if (!strcmp(mode, "draw")) {
		const int frames = argc > 2 ? atoi(argv[2]) : 300;
		const double hold = argc > 3 ? atof(argv[3]) : 3.0;
		const double touch_s = argc > 4 ? atof(argv[4]) : 12.0;
		if (frames < 2 || frames > 3600 || hold < 0 || hold > 20 || touch_s < 0 || touch_s > 60) {
			fprintf(stderr, "draw: frames 2..3600, hold 0..20 s, touch 0..60 s\n");
			return 2;
		}
		/* Own time limit: setup and patterns, 120 dumb frames, the GL frames at 60 Hz, touch, margin. */
		alarm((unsigned)(20 + 4 * hold + 2.1 + 2 + (30 + frames) / 50 + touch_s + 15));
		return mode_draw(frames, hold, touch_s);
	}
	if (!strcmp(mode, "touch")) {
		const double timeout = argc > 2 ? atof(argv[2]) : 20.0;
		if (timeout < 3 || timeout > 30) {
			fprintf(stderr, "touch: timeout 3..30 s per step\n");
			return 2;
		}
		alarm((unsigned)(12 * (timeout + 5) + 30));
		return mode_touch(timeout);
	}
	fprintf(stderr, "usage: kern-drm info | gl [node] [frames] | draw [frames] [hold_s] [touch_s] | touch [timeout_s]\n");
	return 2;
}
