/* Only for the profile-generating (training) build: libgcov.a from Ubuntu 24.04's cross GCC 13 was
 * built against glibc 2.39 with 64-bit time_t and calls __fcntl_time64, which glibc 2.31 lacks.
 * _TIME_BITS=64 implies _FILE_OFFSET_BITS=64, so its F_SETLKW is F_SETLKW64: forward to fcntl64. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdarg.h>
int fcntl64(int fd, int cmd, ...);
int __fcntl_time64(int fd, int cmd, ...) {
    va_list ap;
    va_start(ap, cmd);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return fcntl64(fd, cmd, arg);
}
