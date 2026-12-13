/* libgetrandom.so: getrandom() and getentropy() for Kali on this phone.
 *
 * The phone's kernel is 3.0; the getrandom system call arrived in 3.17. Kali
 * rolling is built for newer kernels, and some of its programs call
 * getrandom() with no fallback, so they stop with "Function not implemented"
 * (ENOSYS). git is one: "unable to get random bytes for temporary file".
 *
 * The 'kali' launcher preloads this library in the Kali root through
 * /etc/ld.so.preload, so every program there gets a getrandom() that reads
 * /dev/urandom. That is what the kernel's own call does once its pool is ready,
 * which it is long after boot. GRND_RANDOM also reads /dev/urandom: on 3.0,
 * /dev/random can block for minutes, and modern kernels made both the same.
 *
 * Freestanding on purpose: it needs no C library to build, so the Android NDK
 * can make a library that Kali's glibc loads. The file I/O is raw ARM EABI
 * system calls; only __errno_location comes from glibc, found at load time. */

typedef unsigned long size_t;
typedef long ssize_t;

extern int *__errno_location(void) __attribute__((weak));

#define NR_read 3
#define NR_open 5
#define NR_close 6
#define O_RDONLY 0
#define O_CLOEXEC 02000000
#define EINTR 4
#define EIO 5
#define EFAULT 14
#define EINVAL 22
#define GRND_NONBLOCK 1
#define GRND_RANDOM 2
#define GRND_INSECURE 4

static long sys3(long n, long a, long b, long c) {
  register long r0 __asm__("r0") = a;
  register long r1 __asm__("r1") = b;
  register long r2 __asm__("r2") = c;
  register long r7 __asm__("r7") = n;
  __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
  return r0;
}

static long fail(int e) {
  if (__errno_location) *__errno_location() = e;
  return -1;
}

static ssize_t fill(void *buf, size_t len, unsigned int flags) {
  if (flags & ~(unsigned)(GRND_NONBLOCK | GRND_RANDOM | GRND_INSECURE)) return fail(EINVAL);
  if (!len) return 0;
  if (!buf) return fail(EFAULT);
  long fd = sys3(NR_open, (long)"/dev/urandom", O_RDONLY | O_CLOEXEC, 0);
  if (fd < 0) return fail((int)-fd);
  size_t got = 0;
  while (got < len) {
    long n = sys3(NR_read, fd, (long)((char *)buf + got), (long)(len - got));
    if (n == -EINTR) continue;
    if (n <= 0) {
      sys3(NR_close, fd, 0, 0);
      return got ? (ssize_t)got : fail(n < 0 ? (int)-n : EIO);
    }
    got += (size_t)n;
  }
  sys3(NR_close, fd, 0, 0);
  return (ssize_t)got;
}

__attribute__((visibility("default"))) ssize_t getrandom(void *buf, size_t len, unsigned int flags) {
  return fill(buf, len, flags);
}

/* at most 256 bytes, all or nothing, as the C library defines it */
__attribute__((visibility("default"))) int getentropy(void *buf, size_t len) {
  if (len > 256) return (int)fail(EIO);
  return fill(buf, len, 0) == (ssize_t)len ? 0 : -1;
}
