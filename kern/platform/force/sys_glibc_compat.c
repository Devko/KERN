/*
 * KERN platform, Force: glibc 2.31 compatibility for the statically linked libstdc++.
 *
 * Why this exists: the only GCC 13 cross compiler at hand (Ubuntu 24.04's arm-linux-gnueabihf-g++)
 * ships a libstdc++.a built against glibc 2.39 with 64-bit time_t (_TIME_BITS=64). Linked against the
 * glibc 2.31 sysroot (05 §2), its objects reference symbols 2.31 does not have. The few that KERN
 * pulls in are defined here, on top of 2.31's own functions, so the binaries need no GLIBC_ symbol
 * newer than 2.31 (make check-glibc). A new undefined reference at link time means a new libstdc++
 * object came in: add its shim here, or avoid the feature in engine/UI code.
 *
 * The real fix is a cross GCC built against the sysroot (the build container of 05 §2); then this
 * file goes away. Desktop builds never compile it.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

/* glibc >= 2.32: nonzero while the process has one thread. 0 means "assume threads": libstdc++
 * then always uses atomic reference counts, which is always correct. */
char __libc_single_threaded = 0;

/* armhf 64-bit time_t timespec (glibc's struct __timespec64): 64-bit seconds, 32-bit nanoseconds,
 * 32 bits of padding. */
struct kern_timespec64 {
	int64_t tv_sec;
	int32_t tv_nsec;
	int32_t pad_;
};

int __clock_gettime64(clockid_t id, struct kern_timespec64 *out)
{
	struct timespec ts;
	const int r = clock_gettime(id, &ts);
	if (r == 0 && out) {
		out->tv_sec = ts.tv_sec;
		out->tv_nsec = (int32_t)ts.tv_nsec;
		out->pad_ = 0;
	}
	return r;
}

int __nanosleep64(const struct kern_timespec64 *req, struct kern_timespec64 *rem)
{
	struct timespec r = {(time_t)(req->tv_sec > INT32_MAX ? INT32_MAX : req->tv_sec), req->tv_nsec};
	struct timespec left = {0, 0};
	const int ret = nanosleep(&r, &left);
	if (rem) {
		rem->tv_sec = left.tv_sec;
		rem->tv_nsec = (int32_t)left.tv_nsec;
		rem->pad_ = 0;
	}
	return ret;
}

/* Used by std::random_device for RNDGETENTCNT only (no time structures in the argument). */
int __ioctl_time64(int fd, unsigned long request, ...)
{
	va_list ap;
	va_start(ap, request);
	void *arg = va_arg(ap, void *);
	va_end(ap);
	return ioctl(fd, request, arg);
}

/* C23 variants (glibc 2.38) differ from the classic ones only in accepting a 0b prefix. */
unsigned long __isoc23_strtoul(const char *s, char **end, int base) { return strtoul(s, end, base); }
long __isoc23_strtol(const char *s, char **end, int base) { return strtol(s, end, base); }
unsigned long long __isoc23_strtoull(const char *s, char **end, int base) { return strtoull(s, end, base); }
long long __isoc23_strtoll(const char *s, char **end, int base) { return strtoll(s, end, base); }

int __isoc23_sscanf(const char *s, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	const int r = vsscanf(s, fmt, ap);
	va_end(ap);
	return r;
}

int __isoc23_vsscanf(const char *s, const char *fmt, va_list ap) { return vsscanf(s, fmt, ap); }

/* glibc 2.36. getrandom is 2.25. */
uint32_t arc4random(void)
{
	uint32_t v = 0;
	if (getrandom(&v, sizeof v, 0) != (ssize_t)sizeof v) {
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		v = (uint32_t)ts.tv_nsec * 2654435761u ^ (uint32_t)getpid();
	}
	return v;
}
