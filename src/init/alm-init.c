/* alm-init: AL-AM-AMINE's own first process (PID 1), replacing Android's init and ueventd.
 *
 * It does what this system needs from them and nothing else:
 *   - /proc, /sys, /dev (tmpfs), /dev/pts; device nodes from sysfs at boot (coldboot) and from
 *     kernel uevents after it (hotplug), with the ownership rules of the ueventd*.rc files in
 *     the ramdisk; /dev/block/platform/<host>/by-name links; firmware requests answered
 *   - the mounts, environment and USB setup that init.rc held
 *   - the property area in the format Android 4.1's bionic reads (ANDROID_PROPERTY_WORKSPACE),
 *     with /default.prop, build.prop and persist.* loaded, and a property_service socket so
 *     setprop keeps working (dhcpcd publishes DNS that way; ctl.start/ctl.stop run adbd)
 *   - adbd (restarted if it dies), the splash and /data/alm/bin/boot.sh; orphans are reaped
 *
 * The old binaries that still come from /system (adbd, bluetoothd, dhcpcd, ...) cannot tell
 * the difference, so they can be replaced one at a time later.
 *
 * Way back: hold Volume Down while the phone starts and Android's init (kept in the ramdisk as
 * /init.android, reading the same /init.rc) starts instead. Run as anything but PID 1, the
 * program is a test tool:  alm-init coldboot   lists the nodes it would create, and the ones
 * that differ from the running /dev;  alm-init props   prints the props it would load.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <linux/input.h>
#include <linux/netlink.h>
#include <linux/futex.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>

#define SYSTEM_DEV "/dev/block/mmcblk0p9"
#define DATA_DEV "/dev/block/mmcblk0p12"
#define PATH_ENV "/sbin:/alm/bin:/system/bin:/system/xbin"

static int is_init, dry; /* dry: test mode, nothing is changed */
static int kmsg = -1;

static void say(const char *fmt, ...) {
  char b[512];
  va_list ap;
  va_start(ap, fmt);
  int n = snprintf(b, sizeof b, is_init ? "<6>alm-init: " : "");
  n += vsnprintf(b + n, sizeof b - n, fmt, ap);
  va_end(ap);
  if (n >= (int)sizeof b - 1) n = sizeof b - 2;
  b[n++] = '\n';
  if (is_init && kmsg >= 0) write(kmsg, b, n);
  else if (!is_init) fwrite(b, 1, n, stdout);
}

static void wr(const char *path, const char *v) {
  int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0) return;
  write(fd, v, strlen(v));
  close(fd);
}

static int rd(const char *path, char *b, int cap) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return -1;
  int n = read(fd, b, cap - 1);
  close(fd);
  if (n < 0) n = 0;
  b[n] = 0;
  return n;
}

static void mkdirs(const char *path, mode_t m) { /* mkdir -p, for the parents of a node */
  char p[256];
  snprintf(p, sizeof p, "%s", path);
  for (char *s = p + 1; *s; s++)
    if (*s == '/') { *s = 0; mkdir(p, m); *s = '/'; }
  mkdir(p, m);
}

/* ================================================================ device rules (ueventd*.rc) */

static const struct { const char *n; unsigned id; } aids[] = {
  {"root", 0}, {"system", 1000}, {"radio", 1001}, {"bluetooth", 1002}, {"graphics", 1003}, {"input", 1004},
  {"audio", 1005}, {"camera", 1006}, {"log", 1007}, {"compass", 1008}, {"mount", 1009}, {"wifi", 1010},
  {"adb", 1011}, {"install", 1012}, {"media", 1013}, {"dhcp", 1014}, {"sdcard_rw", 1015}, {"vpn", 1016},
  {"keystore", 1017}, {"usb", 1018}, {"drm", 1019}, {"mdnsr", 1020}, {"gps", 1021}, {"media_rw", 1023},
  {"mtp", 1024}, {"drmrpc", 1026}, {"nfc", 1027}, {"shell", 2000}, {"cache", 2001}, {"diag", 2002},
  {"net_bt_admin", 3001}, {"net_bt", 3002}, {"inet", 3003}, {"net_raw", 3004}, {"net_admin", 3005},
};

static unsigned aid(const char *n) {
  for (unsigned i = 0; i < sizeof aids / sizeof aids[0]; i++)
    if (!strcmp(aids[i].n, n)) return aids[i].id;
  return 0;
}

typedef struct { char path[96], attr[32]; mode_t mode; unsigned uid, gid; } rule_t;
static rule_t dev_rules[160], sys_rules[16];
static int ndev_rules, nsys_rules;

static void load_rules(const char *file) {
  FILE *f = fopen(file, "re");
  if (!f) return;
  char l[256];
  while (fgets(l, sizeof l, f)) {
    char a[96], b[32], c[32], d[32], e[32];
    int n = sscanf(l, "%95s %31s %31s %31s %31s", a, b, c, d, e);
    if (n < 4 || a[0] != '/') continue;
    if (!strncmp(a, "/dev/", 5) && n == 4 && ndev_rules < 160) {
      rule_t *r = &dev_rules[ndev_rules++];
      snprintf(r->path, sizeof r->path, "%s", a);
      r->mode = strtoul(b, 0, 8);
      r->uid = aid(c);
      r->gid = aid(d);
    } else if (!strncmp(a, "/sys/", 5) && n == 5 && nsys_rules < 16) {
      rule_t *r = &sys_rules[nsys_rules++];
      snprintf(r->path, sizeof r->path, "%s", a);
      snprintf(r->attr, sizeof r->attr, "%s", b);
      r->mode = strtoul(c, 0, 8);
      r->uid = aid(d);
      r->gid = aid(e);
    }
  }
  fclose(f);
}

/* the last matching line wins, as in ueventd (the SoC file is read after the generic one) */
static void perms(const char *path, mode_t *mode, unsigned *uid, unsigned *gid) {
  *mode = 0600;
  *uid = *gid = 0;
  for (int i = 0; i < ndev_rules; i++) {
    rule_t *r = &dev_rules[i];
    size_t L = strlen(r->path);
    int hit = r->path[L - 1] == '*' ? !strncmp(path, r->path, L - 1) : !strcmp(path, r->path);
    if (hit) { *mode = r->mode; *uid = r->uid; *gid = r->gid; }
  }
}

/* ================================================================ nodes */

typedef struct {
  const char *action, *devpath, *subsystem, *devname, *partname, *firmware;
  int major, minor;
} uev_t;

static void node_path(const uev_t *e, char *p, int cap) {
  const char *name = strrchr(e->devpath, '/');
  name = name ? name + 1 : e->devpath;
  const char *s = e->subsystem ? e->subsystem : "";
  if (!strcmp(s, "block")) snprintf(p, cap, "/dev/block/%s", name);
  else if (!strcmp(s, "graphics")) snprintf(p, cap, "/dev/graphics/%s", name);
  else if (!strcmp(s, "input")) snprintf(p, cap, "/dev/input/%s", name);
  else if (!strcmp(s, "sound")) snprintf(p, cap, "/dev/snd/%s", name);
  else if (!strcmp(s, "misc") && !strncmp(name, "log_", 4)) snprintf(p, cap, "/dev/log/%s", name + 4);
  /* names below /dev as Android's ueventd gives them (the device's own name: /dev/device-mapper,
   * /dev/tun), which the system's programs open; only USB and the like keep the kernel's path */
  else if (e->devname && strchr(e->devname, '/') && !strncmp(e->devname, "bus/", 4)) snprintf(p, cap, "/dev/%s", e->devname);
  else snprintf(p, cap, "/dev/%s", name);
}

/* the kernel's own name when it differs (/dev/net/tun, /dev/mapper/control): a link, for
 * Kali and other Linux programs */
static void alias_path(const uev_t *e, const char *p, char *a, int cap) {
  a[0] = 0;
  if (!e->devname || !*e->devname) return;
  char k[160];
  snprintf(k, sizeof k, "/dev/%s", e->devname);
  if (strcmp(k, p) && strncmp(p, "/dev/block/", 11) && strncmp(p, "/dev/input/", 11) && strncmp(p, "/dev/graphics/", 14) &&
      strncmp(p, "/dev/snd/", 9) && strncmp(p, "/dev/log/", 9))
    snprintf(a, cap, "%s", k);
}

static int coldboot_report; /* test mode: print what differs from the running /dev */

static void make_node(const uev_t *e) {
  if (e->major < 0 || e->minor < 0) return;
  char p[160];
  node_path(e, p, sizeof p);
  int blk = e->subsystem && !strcmp(e->subsystem, "block");
  dev_t dv = makedev(e->major, e->minor);
  mode_t mode;
  unsigned uid, gid;
  perms(p, &mode, &uid, &gid);
  if (dry) {
    struct stat st;
    const char *what = stat(p, &st) != 0 ? "MISSING" : st.st_rdev != dv ? "DIFFERS"
                       : (st.st_mode & 07777) != mode ? "MODE" : 0;
    if (coldboot_report == 2 || what)
      say("%-8s %s %c %d:%d %04o %u:%u", what ? what : "ok", p, blk ? 'b' : 'c', e->major, e->minor, mode, uid, gid);
    char al[160];
    alias_path(e, p, al, sizeof al);
    if (al[0] && coldboot_report == 2) say("link     %s -> %s", al, p);
    return;
  }
  char *sl = strrchr(p, '/');
  *sl = 0;
  mkdirs(p, 0755);
  *sl = '/';
  unlink(p);
  if (mknod(p, (blk ? S_IFBLK : S_IFCHR) | mode, dv) == 0) {
    chown(p, uid, gid);
    chmod(p, mode); /* mknod applies the umask */
  }
  char al[160];
  alias_path(e, p, al, sizeof al);
  if (al[0]) {
    char *s2 = strrchr(al, '/');
    *s2 = 0;
    mkdirs(al, 0755);
    *s2 = '/';
    unlink(al);
    symlink(p, al);
  }
  /* /dev/block/platform/<host>/by-name/<PART>: the flashing and backup tools use these */
  if (blk && e->partname && *e->partname) {
    const char *h = strstr(e->devpath, "/devices/platform/");
    if (h) {
      h += 18;
      const char *end = strchr(h, '/');
      if (end) {
        char l[200];
        snprintf(l, sizeof l, "/dev/block/platform/%.*s/by-name", (int)(end - h), h);
        mkdirs(l, 0755);
        snprintf(l + strlen(l), sizeof l - strlen(l), "/%s", e->partname);
        unlink(l);
        symlink(p, l);
      }
    }
  }
  /* sysfs attributes from the rules (input enable/poll_delay) */
  for (int i = 0; i < nsys_rules; i++) {
    char full[200];
    snprintf(full, sizeof full, "/sys%s", e->devpath);
    if (fnmatch(sys_rules[i].path, full, 0)) continue;
    snprintf(full + strlen(full), sizeof full - strlen(full), "/%s", sys_rules[i].attr);
    chown(full, sys_rules[i].uid, sys_rules[i].gid);
    chmod(full, sys_rules[i].mode);
  }
}

static void remove_node(const uev_t *e) {
  if (dry || e->major < 0) return;
  char p[160], al[160];
  node_path(e, p, sizeof p);
  alias_path(e, p, al, sizeof al);
  unlink(p);
  if (al[0]) unlink(al);
}

/* firmware asked by a driver: answered from the usual Android places, in a child so a slow
 * flash read never holds up the event loop */
static void load_firmware(const uev_t *e) {
  if (dry || !e->firmware) return;
  pid_t pid = fork();
  if (pid != 0) return;
  static const char *dirs[] = {"/system/etc/firmware", "/system/vendor/firmware", "/vendor/firmware", "/etc/firmware"};
  char lp[200], dp[200], fp[200];
  snprintf(lp, sizeof lp, "/sys%s/loading", e->devpath);
  snprintf(dp, sizeof dp, "/sys%s/data", e->devpath);
  int fw = -1;
  for (int i = 0; i < 4 && fw < 0; i++) {
    snprintf(fp, sizeof fp, "%s/%s", dirs[i], e->firmware);
    fw = open(fp, O_RDONLY | O_CLOEXEC);
  }
  int ld = open(lp, O_WRONLY | O_CLOEXEC), da = open(dp, O_WRONLY | O_CLOEXEC);
  if (fw < 0 || ld < 0 || da < 0) {
    if (ld >= 0) write(ld, "-1", 2);
    _exit(1);
  }
  write(ld, "1", 1);
  char b[4096];
  int n, ok = 1;
  while ((n = read(fw, b, sizeof b)) > 0)
    if (write(da, b, n) != n) { ok = 0; break; }
  write(ld, ok && n == 0 ? "0" : "-1", 2);
  _exit(0);
}

static void handle(const uev_t *e) {
  if (!e->action || !e->devpath) return;
  if (!strcmp(e->action, "add") && e->subsystem && !strcmp(e->subsystem, "firmware")) { load_firmware(e); return; }
  if (!strcmp(e->action, "add") || !strcmp(e->action, "change")) make_node(e);
  else if (!strcmp(e->action, "remove")) remove_node(e);
}

/* key=value lines (a uevent file) or NUL-separated fields (a netlink message) */
static void parse_uev(char *buf, int n, char sep, uev_t *e) {
  for (int i = 0; i < n;) {
    char *k = buf + i;
    char *end = memchr(k, sep, n - i);
    if (end) *end = 0;
    int len = end ? (int)(end - k) : n - i;
    if (!strncmp(k, "ACTION=", 7)) e->action = k + 7;
    else if (!strncmp(k, "DEVPATH=", 8)) e->devpath = k + 8;
    else if (!strncmp(k, "SUBSYSTEM=", 10)) e->subsystem = k + 10;
    else if (!strncmp(k, "DEVNAME=", 8)) e->devname = k + 8;
    else if (!strncmp(k, "PARTNAME=", 9)) e->partname = k + 9;
    else if (!strncmp(k, "FIRMWARE=", 9)) e->firmware = k + 9;
    else if (!strncmp(k, "MAJOR=", 6)) e->major = atoi(k + 6);
    else if (!strncmp(k, "MINOR=", 6)) e->minor = atoi(k + 6);
    i += len + 1;
  }
}

/* every device the kernel already has: sysfs/devices/.../uevent with MAJOR= */
static int ncold;
static void coldboot(const char *dir, int depth) {
  if (depth > 24) return;
  DIR *d = opendir(dir);
  if (!d) return;
  struct dirent *de;
  while ((de = readdir(d))) {
    if (de->d_name[0] == '.' || de->d_type != DT_DIR) continue;
    char p[512];
    snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
    char u[512], ss[256];
    snprintf(u, sizeof u, "%s/uevent", p);
    char buf[1024];
    int n = rd(u, buf, sizeof buf);
    if (n > 0 && strstr(buf, "MAJOR=")) {
      uev_t e = {.action = "add", .major = -1, .minor = -1};
      parse_uev(buf, n, '\n', &e);
      e.devpath = p + 4; /* without "/sys" */
      snprintf(u, sizeof u, "%s/subsystem", p);
      int l = readlink(u, ss, sizeof ss - 1);
      if (l > 0) {
        ss[l] = 0;
        char *b = strrchr(ss, '/');
        e.subsystem = b ? b + 1 : ss;
      }
      make_node(&e);
      ncold++;
    }
    coldboot(p, depth + 1);
  }
  closedir(d);
}

/* ================================================================ properties (bionic 4.1 ABI) */

#define PROP_NAME_MAX 32
#define PROP_VALUE_MAX 92
#define PA_COUNT_MAX 247
#define PA_INFO_START 1024
#define PA_SIZE 32768
typedef struct { unsigned volatile count, serial; unsigned magic, version, reserved[4], toc[PA_COUNT_MAX]; } prop_area;
typedef struct { char name[PROP_NAME_MAX]; unsigned volatile serial; char value[PROP_VALUE_MAX]; } prop_info;
typedef struct { unsigned cmd; char name[PROP_NAME_MAX]; char value[PROP_VALUE_MAX]; } prop_msg;

static prop_area *pa;
static int pa_fd = -1;

static void futex_wake(volatile unsigned *a) { syscall(__NR_futex, a, FUTEX_WAKE, 0x7fffffff, 0, 0, 0); }

static prop_info *prop_find(const char *name) {
  if (!pa) return 0;
  unsigned len = strlen(name);
  for (unsigned i = 0; i < pa->count; i++) {
    unsigned t = pa->toc[i];
    prop_info *pi = (prop_info *)((char *)pa + (t & 0xffffff));
    if ((t >> 24) == len && !memcmp(pi->name, name, len)) return pi;
  }
  return 0;
}

static const char *prop_get(const char *name) {
  prop_info *pi = prop_find(name);
  return pi ? pi->value : "";
}

static void prop_save(const char *name, const char *value);

static int prop_set(const char *name, const char *value) {
  size_t nl = strlen(name), vl = strlen(value);
  if (!pa || nl == 0 || nl >= PROP_NAME_MAX || vl >= PROP_VALUE_MAX) return -1;
  prop_info *pi = prop_find(name);
  if (pi) {
    if (!strncmp(name, "ro.", 3)) return -1; /* read-only once set, as in Android */
    pi->serial = pi->serial | 1;             /* dirty: readers wait */
    memcpy(pi->value, value, vl + 1);
    pi->serial = (vl << 24) | ((pi->serial + 1) & 0xffffff);
    futex_wake(&pi->serial);
  } else {
    if (pa->count >= PA_COUNT_MAX) return -1;
    unsigned off = PA_INFO_START + pa->count * sizeof(prop_info);
    pi = (prop_info *)((char *)pa + off);
    memcpy(pi->name, name, nl + 1);
    memcpy(pi->value, value, vl + 1);
    pi->serial = vl << 24;
    pa->toc[pa->count] = (nl << 24) | off;
    pa->count++;
  }
  pa->serial++;
  futex_wake(&pa->serial);
  if (!strncmp(name, "persist.", 8)) prop_save(name, value);
  return 0;
}

static int persist_ready;
static void prop_save(const char *name, const char *value) {
  if (!persist_ready || dry) return;
  char p[128], t[140];
  snprintf(p, sizeof p, "/data/property/%s", name);
  snprintf(t, sizeof t, "/data/property/.temp.%s", name);
  int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return;
  write(fd, value, strlen(value));
  close(fd);
  rename(t, p);
}

static void props_file(const char *file) {
  FILE *f = fopen(file, "re");
  if (!f) return;
  char l[256];
  while (fgets(l, sizeof l, f)) {
    char *s = l;
    while (isspace((unsigned char)*s)) s++;
    if (*s == '#' || !*s) continue;
    char *eq = strchr(s, '=');
    if (!eq) continue;
    *eq = 0;
    char *v = eq + 1, *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    v[strcspn(v, "\r\n")] = 0;
    if (dry) say("%s=%s  (%s)", s, v, file);
    else prop_set(s, v);
  }
  fclose(f);
}

static void props_persist(void) {
  DIR *d = opendir("/data/property");
  if (!d) { if (!dry) mkdir("/data/property", 0700); persist_ready = 1; return; }
  struct dirent *de;
  while ((de = readdir(d))) {
    if (strncmp(de->d_name, "persist.", 8)) continue;
    char p[128], v[PROP_VALUE_MAX];
    snprintf(p, sizeof p, "/data/property/%s", de->d_name);
    if (rd(p, v, sizeof v) >= 0) {
      if (dry) say("%s=%s  (persist)", de->d_name, v);
      else prop_set(de->d_name, v);
    }
  }
  closedir(d);
  persist_ready = 1;
}

static void prop_put(const char *n, const char *v, const char *from) {
  if (dry) say("%s=%s  (%s)", n, v, from);
  else prop_set(n, v);
}

/* As Android 4.1's init: androidboot.X=Y on the kernel command line becomes ro.boot.X and ro.X
 * (mode becomes ro.bootmode); ro.hardware and ro.revision come from /proc/cpuinfo when the
 * bootloader gave none; ro.factorytest is 0. */
static void props_cmdline(void) {
  char c[2048];
  if (rd("/proc/cmdline", c, sizeof c) > 0)
    for (char *t = strtok(c, " \n"); t; t = strtok(0, " \n")) {
      if (strncmp(t, "androidboot.", 12)) continue;
      char *eq = strchr(t, '=');
      if (!eq) continue;
      *eq = 0;
      char n[PROP_NAME_MAX];
      snprintf(n, sizeof n, "ro.boot.%s", t + 12);
      prop_put(n, eq + 1, "cmdline");
      snprintf(n, sizeof n, "ro.%s", !strcmp(t + 12, "mode") ? "bootmode" : t + 12);
      prop_put(n, eq + 1, "cmdline");
    }
  char ci[4096], v[64];
  if (rd("/proc/cpuinfo", ci, sizeof ci) > 0) {
    char *h = strstr(ci, "\nHardware");
    if (h && (h = strchr(h, ':')) && !prop_find("ro.hardware")) {
      int n = 0;
      for (h++; *h == ' ' || *h == '\t'; h++) {}
      while (h[n] && h[n] != '\n' && n < 63) { v[n] = tolower((unsigned char)h[n]); n++; }
      v[n] = 0;
      prop_put("ro.hardware", v, "cpuinfo");
    }
    char *r = strstr(ci, "\nRevision");
    if (r && (r = strchr(r, ':'))) {
      for (r++; *r == ' ' || *r == '\t'; r++) {}
      snprintf(v, sizeof v, "%lu", strtoul(r, 0, 16)); /* Android prints it in decimal */
      prop_put("ro.revision", v, "cpuinfo");
    }
  }
  prop_put("ro.factorytest", "0", "init");
  /* what Android's init sets when the bootloader says nothing */
  static const char *unk[] = {"ro.bootmode", "ro.baseband", "ro.bootloader", "ro.carrier", 0};
  for (int i = 0; unk[i]; i++) if (dry || !prop_find(unk[i])) prop_put(unk[i], "unknown", "default");
}

static int props_init(const char *file) {
  int fd = open(file, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0 || ftruncate(fd, PA_SIZE) < 0) return -1;
  void *m = mmap(0, PA_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (m == MAP_FAILED) return -1;
  pa = m;
  memset(pa, 0, PA_SIZE);
  pa->magic = 0x504f5250;
  pa->version = 0x45434f76;
  pa_fd = open(file, O_RDONLY | O_CLOEXEC); /* children get a dup without CLOEXEC */
  unlink(file);
  return pa_fd < 0 ? -1 : 0;
}

/* ================================================================ services */

typedef struct {
  const char *name;
  const char *argv[4];
  int oneshot, want;
  pid_t pid;
  uint64_t started;
  int quick_deaths;
  uint64_t hold_until;
} svc_t;

static svc_t svcs[] = {
  {"adbd", {"/sbin/adbd", 0}, 0, 0, 0, 0, 0, 0},
  {"splash", {"/sbin/alm-splash", 0}, 1, 0, 0, 0, 0, 0},
  {"almboot", {"/system/bin/sh", "/data/alm/bin/boot.sh", 0}, 1, 0, 0, 0, 0, 0},
};
#define NSVC (int)(sizeof svcs / sizeof svcs[0])

static uint64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static svc_t *svc_by_name(const char *n) {
  for (int i = 0; i < NSVC; i++) if (!strcmp(svcs[i].name, n)) return &svcs[i];
  return 0;
}

static void svc_start(svc_t *s) {
  s->want = 1;
  if (s->pid > 0 || now_ms() < s->hold_until) return;
  pid_t pid = fork();
  if (pid < 0) return;
  if (pid == 0) {
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, 0);
    setsid();
    int nul = open("/dev/null", O_RDWR);
    if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
    if (pa_fd >= 0) {
      int fd = dup(pa_fd); /* dup drops CLOEXEC */
      char w[32];
      snprintf(w, sizeof w, "%d,%d", fd, PA_SIZE);
      setenv("ANDROID_PROPERTY_WORKSPACE", w, 1);
    }
    execv(s->argv[0], (char *const *)s->argv);
    _exit(127);
  }
  s->pid = pid;
  s->started = now_ms();
  char st[48];
  snprintf(st, sizeof st, "init.svc.%s", s->name);
  prop_set(st, "running");
  say("started %s (%d)", s->name, pid);
}

static void svc_stop(svc_t *s) {
  s->want = 0;
  if (s->pid > 0) kill(s->pid, SIGKILL);
}

static void svc_died(pid_t pid, int status) {
  for (int i = 0; i < NSVC; i++) {
    svc_t *s = &svcs[i];
    if (s->pid != pid) continue;
    s->pid = 0;
    char st[48];
    snprintf(st, sizeof st, "init.svc.%s", s->name);
    prop_set(st, "stopped");
    say("%s exited (%d)", s->name, WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status));
    if (s->oneshot || !s->want) return;
    /* restarted at once, unless it keeps dying: then every 5 s */
    s->quick_deaths = now_ms() - s->started < 4000 ? s->quick_deaths + 1 : 0;
    if (s->quick_deaths >= 4) s->hold_until = now_ms() + 5000;
    svc_start(s);
    return;
  }
}

/* ================================================================ property_service */

static int prop_sock = -1;

static void prop_request(int fd) {
  prop_msg m;
  struct ucred cr;
  socklen_t cl = sizeof cr;
  int n = recv(fd, &m, sizeof m, 0);
  if (n != (int)sizeof m || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &cl) < 0) return;
  m.name[PROP_NAME_MAX - 1] = 0;
  m.value[PROP_VALUE_MAX - 1] = 0;
  if (m.cmd != 1) return;
  /* only root may start or stop services; the daemons that publish state (dhcp, wifi,
   * bluetooth, system) may set the rest */
  int priv = cr.uid == 0;
  if (!strncmp(m.name, "ctl.", 4)) {
    if (!priv) return;
    svc_t *s = svc_by_name(m.value);
    if (!s) { say("no service %s", m.value); return; }
    if (!strcmp(m.name, "ctl.start")) { s->hold_until = 0; s->quick_deaths = 0; svc_start(s); }
    else if (!strcmp(m.name, "ctl.stop")) svc_stop(s);
    return;
  }
  if (!priv && cr.uid != 1000 && cr.uid != 1002 && cr.uid != 1010 && cr.uid != 1014) return;
  if (!strcmp(m.name, "sys.powerctl") && priv) {
    sync();
    if (!strncmp(m.value, "shutdown", 8)) reboot(RB_POWER_OFF);
    else if (!strncmp(m.value, "reboot,", 7))
      syscall(__NR_reboot, 0xfee1dead, 672274793, 0xA1B2C3D4, m.value + 7);
    else if (!strncmp(m.value, "reboot", 6)) reboot(RB_AUTOBOOT);
    return;
  }
  prop_set(m.name, m.value);
}

static int prop_service_open(void) {
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (s < 0) return -1;
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  snprintf(a.sun_path, sizeof a.sun_path, "/dev/socket/property_service");
  unlink(a.sun_path);
  if (bind(s, (struct sockaddr *)&a, sizeof a) < 0 || listen(s, 8) < 0) { close(s); return -1; }
  chmod(a.sun_path, 0666);
  return s;
}

/* ================================================================ boot */

static int sigpipe[2] = {-1, -1};
static void on_signal(int sig) {
  char c = (char)sig;
  write(sigpipe[1], &c, 1);
}

static void reap(void) {
  int st;
  pid_t p;
  while ((p = waitpid(-1, &st, WNOHANG)) > 0) svc_died(p, st);
}

static int key_held(int code) {
  DIR *d = opendir("/dev/input");
  if (!d) return 0;
  struct dirent *de;
  int held = 0;
  while (!held && (de = readdir(d))) {
    if (strncmp(de->d_name, "event", 5)) continue;
    char p[64];
    snprintf(p, sizeof p, "/dev/input/%s", de->d_name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) continue;
    unsigned char keys[KEY_MAX / 8 + 1] = {0};
    if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) >= 0 && (keys[code / 8] & (1 << (code % 8)))) held = 1;
    close(fd);
  }
  closedir(d);
  return held;
}

static void ifup_lo(void) {
  int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (s < 0) return;
  struct ifreq r;
  memset(&r, 0, sizeof r);
  snprintf(r.ifr_name, IFNAMSIZ, "lo");
  if (ioctl(s, SIOCGIFFLAGS, &r) == 0) {
    r.ifr_flags |= IFF_UP;
    ioctl(s, SIOCSIFFLAGS, &r);
  }
  close(s);
}

static int wait_for(const char *p, int ms) {
  for (int i = 0; i < ms / 50; i++) {
    if (access(p, F_OK) == 0) return 0;
    usleep(50000);
  }
  return -1;
}

static void usb_adb(void) {
  const char *g = "/sys/class/android_usb/android0/";
  char p[96];
#define G(f, v) (snprintf(p, sizeof p, "%s" f, g), wr(p, v))
  G("enable", "0");
  G("idVendor", "04e8");
  G("idProduct", "6860");
  G("functions", "adb");
  G("iManufacturer", "AL-AM-AMINE");
  G("iProduct", "AL-AM-AMINE");
  G("iSerial", prop_get("ro.serialno"));
  G("enable", "1");
#undef G
}

static int adb_wanted(void) {
  char s[4096];
  if (rd("/data/alm/settings.conf", s, sizeof s) <= 0) return 1;
  return !strstr(s, "\nadb=0") && strncmp(s, "adb=0", 5);
}

/* the input nodes alone, straight from /sys/class/input, so the way back works even if
 * something later in the boot (the full device scan) were to fail */
static void input_nodes(void) {
  DIR *d = opendir("/sys/class/input");
  if (!d) return;
  mkdir("/dev/input", 0755);
  struct dirent *de;
  while ((de = readdir(d))) {
    if (strncmp(de->d_name, "event", 5)) continue;
    char p[96], v[32];
    int ma, mi;
    snprintf(p, sizeof p, "/sys/class/input/%s/dev", de->d_name);
    if (rd(p, v, sizeof v) <= 0 || sscanf(v, "%d:%d", &ma, &mi) != 2) continue;
    snprintf(p, sizeof p, "/dev/input/%s", de->d_name);
    mknod(p, S_IFCHR | 0600, makedev(ma, mi));
  }
  closedir(d);
}

/* Is this boot good? The shell deletes init.tries once its first frame is up, and on a cable
 * (the phone lives on USB) the PC must see the phone configured when adb is wanted. */
static int tries_now;
static uint64_t check_at;
static void boot_check(void) {
  check_at = 0;
  char st[32] = "", on[8] = "";
  int ui = access("/data/alm/init.tries", F_OK) != 0;
  rd("/sys/class/power_supply/usb/online", on, sizeof on);
  rd("/sys/class/android_usb/android0/state", st, sizeof st);
  int usb_ok = on[0] != '1' || !adb_wanted() || !strncmp(st, "CONFIGURED", 10);
  if (ui && usb_ok) { say("boot good"); return; }
  say("boot not good (shell %s, usb %s): rebooting, try %d of 3", ui ? "up" : "not up", st, tries_now);
  char t[16];
  snprintf(t, sizeof t, "%d\n", tries_now);
  int fd = open("/data/alm/init.tries", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd >= 0) { write(fd, t, strlen(t)); fsync(fd); close(fd); }
  sync();
  reboot(RB_AUTOBOOT);
}

static void fallback_to_android(const char *why, char **argv) {
  say("%s: starting Android's init instead", why);
  umount2("/tmp", MNT_DETACH);
  umount2("/data", MNT_DETACH);
  umount2("/system", MNT_DETACH);
  unlink("/etc");
  umount2("/dev/pts", MNT_DETACH);
  umount2("/dev", MNT_DETACH);
  umount2("/sys", MNT_DETACH);
  umount2("/proc", MNT_DETACH);
  execv("/init.android", argv);
}

static int pid1(char **argv) {
  is_init = 1;
  umask(0);
  mkdir("/dev", 0755);
  mkdir("/proc", 0755);
  mkdir("/sys", 0755);
  mount("tmpfs", "/dev", "tmpfs", MS_NOSUID, "mode=0755");
  mkdir("/dev/pts", 0755);
  mkdir("/dev/socket", 0755);
  mount("devpts", "/dev/pts", "devpts", 0, 0);
  mount("proc", "/proc", "proc", 0, 0);
  mount("sysfs", "/sys", "sysfs", 0, 0);
  symlink("/proc/self/fd", "/dev/fd"); /* the standard links: bash's <(...) and /dev/stdin use them */
  symlink("/proc/self/fd/0", "/dev/stdin");
  symlink("/proc/self/fd/1", "/dev/stdout");
  symlink("/proc/self/fd/2", "/dev/stderr");
  mkdir("/dev/shm", 01777);
  mount("tmpfs", "/dev/shm", "tmpfs", MS_NOSUID | MS_NODEV, "size=64m");
  mknod("/dev/kmsg", S_IFCHR | 0600, makedev(1, 11));
  mknod("/dev/null", S_IFCHR | 0666, makedev(1, 3));
  kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
  say("AL-AM-AMINE init starting");
  input_nodes();
  if (key_held(KEY_VOLUMEDOWN)) fallback_to_android("Volume Down held", argv);

  /* hotplug socket first, so nothing that appears during coldboot is missed */
  int nl = socket(PF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
  if (nl >= 0) {
    struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_pid = getpid(), .nl_groups = 0xffffffff};
    int sz = 256 * 1024;
    setsockopt(nl, SOL_SOCKET, SO_RCVBUFFORCE, &sz, sizeof sz);
    if (bind(nl, (struct sockaddr *)&a, sizeof a) < 0) { close(nl); nl = -1; }
  }
  load_rules("/ueventd.rc");
  load_rules("/ueventd.sc6820i.rc");
  uint64_t t0 = now_ms();
  coldboot("/sys/devices", 0);
  say("coldboot: %d devices in %llu ms", ncold, (unsigned long long)(now_ms() - t0));

  if (props_init("/dev/__properties__") < 0) say("no property area");
  props_file("/default.prop");
  props_cmdline();

  /* filesystems (init.rc's "on init" and "on fs") */
  mkdir("/system", 0755);
  mkdir("/data", 0771);
  mkdir("/tmp", 0755);
  mkdir("/sdcard", 0755);
  mount("tmpfs", "/tmp", "tmpfs", 0, 0);
  symlink("/system/etc", "/etc");
  wr("/proc/sys/kernel/hostname", "al-am-amine");
  /* without /system nothing runs, and without /data the boot count cannot be kept (the health
   * check would then reboot for ever): Android's init, which knows how to report it */
  if (wait_for(SYSTEM_DEV, 5000) || mount(SYSTEM_DEV, "/system", "ext4", MS_RDONLY, 0)) {
    say("cannot mount /system: %s", strerror(errno));
    fallback_to_android("no /system", argv);
  }
  if (wait_for(DATA_DEV, 5000) || mount(DATA_DEV, "/data", "ext4", MS_NOSUID | MS_NODEV | MS_NOATIME, 0)) {
    say("cannot mount /data: %s", strerror(errno));
    fallback_to_android("no /data", argv);
  }
  /* Boots that never reached the shell's first frame are counted here (the shell deletes the
   * count). After 3 in a row this init stands aside for good, until init.disabled is removed. */
  if (access("/data/alm/init.disabled", F_OK) == 0) fallback_to_android("/data/alm/init.disabled", argv);
  {
    char t[16] = "";
    rd("/data/alm/init.tries", t, sizeof t);
    int tries = atoi(t);
    if (tries >= 3) {
      int fd = open("/data/alm/init.disabled", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
      if (fd >= 0) { write(fd, "3 boots without the shell\n", 26); close(fd); }
      unlink("/data/alm/init.tries");
      sync();
      fallback_to_android("3 boots without the shell", argv);
    }
    tries_now = tries + 1;
    snprintf(t, sizeof t, "%d\n", tries + 1);
    int fd = open("/data/alm/init.tries", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) { write(fd, t, strlen(t)); fsync(fd); close(fd); }
  }
  props_file("/system/build.prop");
  props_file("/default.prop"); /* ours win over the stock build.prop (ro.* keeps the first) */
  props_persist();

  setenv("PATH", PATH_ENV, 1);
  setenv("LD_LIBRARY_PATH", "/system/lib", 1);
  setenv("ANDROID_ROOT", "/system", 1);
  setenv("ANDROID_DATA", "/data", 1);
  setenv("HOME", "/data/alm/home", 1);

  prop_sock = prop_service_open();
  if (prop_sock < 0) say("no property service: %s", strerror(errno));

  /* "on boot" */
  ifup_lo();
  wr("/sys/class/backlight/panel/brightness", "150");
  usb_adb();
  pipe2(sigpipe, O_CLOEXEC | O_NONBLOCK);
  struct sigaction sa = {.sa_handler = on_signal, .sa_flags = SA_RESTART | SA_NOCLDSTOP};
  sigaction(SIGCHLD, &sa, 0);
  if (adb_wanted()) svc_start(svc_by_name("adbd"));
  svc_start(svc_by_name("splash"));
  svc_start(svc_by_name("almboot"));
  prop_set("sys.boot_completed", "1");
  check_at = now_ms() + 90000;

  /* the loop: devices, properties, children */
  for (;;) {
    struct pollfd p[3] = {{nl, POLLIN, 0}, {prop_sock, POLLIN, 0}, {sigpipe[0], POLLIN, 0}};
    int tmo = -1;
    if (check_at) tmo = check_at > now_ms() ? (int)(check_at - now_ms()) : 0;
    for (int i = 0; i < NSVC; i++)
      if (svcs[i].want && !svcs[i].pid && svcs[i].hold_until) {
        int64_t d = (int64_t)svcs[i].hold_until - (int64_t)now_ms();
        if (tmo < 0 || d < tmo) tmo = d < 0 ? 0 : (int)d;
      }
    if (poll(p, 3, tmo) < 0 && errno != EINTR) usleep(100000);
    if (p[0].revents & POLLIN) {
      char buf[2048];
      int n;
      while ((n = recv(nl, buf, sizeof buf - 1, 0)) > 0) {
        buf[n] = 0;
        uev_t e = {.major = -1, .minor = -1};
        parse_uev(buf, n, 0, &e);
        handle(&e);
      }
    }
    if (p[1].revents & POLLIN) {
      int c = accept4(prop_sock, 0, 0, SOCK_CLOEXEC);
      if (c >= 0) {
        struct timeval tv = {2, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        prop_request(c);
        close(c);
      }
    }
    if (p[2].revents & POLLIN) {
      char b[16];
      while (read(sigpipe[0], b, sizeof b) > 0) {}
    }
    reap();
    if (check_at && now_ms() >= check_at) boot_check();
    for (int i = 0; i < NSVC; i++)
      if (svcs[i].want && !svcs[i].pid && svcs[i].hold_until && now_ms() >= svcs[i].hold_until) {
        svcs[i].hold_until = 0;
        svc_start(&svcs[i]);
      }
  }
}

int main(int argc, char **argv) {
  const char *b = strrchr(argv[0], '/');
  b = b ? b + 1 : argv[0];
  /* the stock /sbin/ueventd link points at /init; only Android's init (fallback) runs it */
  if (!strcmp(b, "ueventd")) { execv("/init.android", argv); return 1; }
  if (getpid() == 1) return pid1(argv);

  /* test tool */
  dry = 1;
  if (argc > 1 && !strcmp(argv[1], "coldboot")) {
    coldboot_report = argc > 2 && !strcmp(argv[2], "-a") ? 2 : 1;
    load_rules(argc > 3 ? argv[3] : "/ueventd.rc");
    load_rules("/ueventd.sc6820i.rc");
    uint64_t t0 = now_ms();
    coldboot("/sys/devices", 0);
    say("%d devices, %llu ms (lines above: nodes that would differ from /dev; -a lists all)", ncold,
        (unsigned long long)(now_ms() - t0));
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "props")) {
    props_file("/default.prop");
    props_cmdline();
    props_file("/system/build.prop");
    props_persist();
    return 0;
  }
  /* the area as Android 4.1's own getprop reads it: alm-init props-test /system/bin/getprop [NAME] */
  if (argc > 2 && !strcmp(argv[1], "props-test")) {
    dry = 0;
    if (props_init("/tmp/alm-init-props") < 0) { perror("props"); return 1; }
    props_file("/default.prop");
    props_cmdline();
    props_file("/system/build.prop");
    props_file("/default.prop");
    props_persist();
    prop_set("alm.test.value", "AL-AM-AMINE");
    prop_set("alm.test.value", "changed"); /* the update path */
    int fd = dup(pa_fd);
    char w[32];
    snprintf(w, sizeof w, "%d,%d", fd, PA_SIZE);
    setenv("ANDROID_PROPERTY_WORKSPACE", w, 1);
    printf("%u properties in the area\n", pa->count);
    fflush(stdout);
    execv(argv[2], argv + 2);
    perror(argv[2]);
    return 1;
  }
  /* setprop -> our property_service, in a private mount namespace (the running init's socket is
   * left alone): alm-init service-test "setprop a b; getprop a" */
  /* the real thing, out of harm's way: in a private mount namespace a fresh tmpfs /dev is filled
   * as at boot (nodes, owners, modes, links), then every device node of the running /dev is
   * looked up in it: alm-init devtest */
  if (argc > 1 && !strcmp(argv[1], "devtest")) {
    dry = 0;
    const char *old = "/data/local/tmp/.alm-olddev";
    mkdir(old, 0700);
    if (unshare(CLONE_NEWNS) < 0 || mount(0, "/", 0, MS_REC | MS_PRIVATE, 0) < 0) { perror("namespace"); return 1; }
    if (mount("/dev", old, 0, MS_BIND | MS_REC, 0) < 0) { perror("bind"); return 1; }
    if (mount("tmpfs", "/dev", "tmpfs", MS_NOSUID, "mode=0755") < 0) { perror("tmpfs"); return 1; }
    umask(0);
    load_rules("/ueventd.rc");
    load_rules("/ueventd.sc6820i.rc");
    uint64_t t0 = now_ms();
    input_nodes();
    coldboot("/sys/devices", 0);
    printf("built %d devices in %llu ms\n", ncold, (unsigned long long)(now_ms() - t0));
    int same = 0, bad = 0;
    char cmd[256];
    snprintf(cmd, sizeof cmd, "/data/alm/bin/busybox find %s -type c -o -type b", old);
    FILE *f = popen(cmd, "r");
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
      line[strcspn(line, "\n")] = 0;
      const char *rel = line + strlen(old);
      if (!strncmp(rel, "/pts/", 5)) continue; /* terminals: made by devpts, not by init */
      char np[256];
      snprintf(np, sizeof np, "/dev%s", rel);
      struct stat a, b;
      if (stat(line, &a) < 0) continue;
      if (stat(np, &b) < 0) { printf("MISSING %s\n", np); bad++; continue; }
      if ((a.st_mode & S_IFMT) != (b.st_mode & S_IFMT) || a.st_rdev != b.st_rdev || (a.st_mode & 07777) != (b.st_mode & 07777) ||
          a.st_uid != b.st_uid || a.st_gid != b.st_gid) {
        printf("DIFFERS %s: now %o %u:%u %d:%d, ours %o %u:%u %d:%d\n", np, a.st_mode & 07777, a.st_uid, a.st_gid, major(a.st_rdev),
               minor(a.st_rdev), b.st_mode & 07777, b.st_uid, b.st_gid, major(b.st_rdev), minor(b.st_rdev));
        bad++;
      } else same++;
    }
    if (f) pclose(f);
    printf("%d identical, %d different\n", same, bad);
    snprintf(cmd, sizeof cmd, "/data/alm/bin/busybox ls -la /dev/net /dev/mapper /dev/block/platform/*/by-name 2>&1 | /data/alm/bin/busybox head -12");
    system(cmd);
    umount2("/dev", MNT_DETACH);
    umount2(old, MNT_DETACH);
    rmdir(old);
    return bad != 0;
  }
  if (argc > 2 && !strcmp(argv[1], "service-test")) {
    dry = 0;
    if (unshare(CLONE_NEWNS) < 0 || mount(0, "/", 0, MS_REC | MS_PRIVATE, 0) < 0) { perror("namespace"); return 1; }
    if (mount("tmpfs", "/dev/socket", "tmpfs", 0, "mode=0755") < 0) { perror("tmpfs"); return 1; }
    if (props_init("/dev/socket/.props") < 0) { perror("props"); return 1; }
    props_file("/default.prop");
    prop_sock = prop_service_open();
    if (prop_sock < 0) { perror("service"); return 1; }
    int fd = dup(pa_fd);
    char w[32];
    snprintf(w, sizeof w, "%d,%d", fd, PA_SIZE);
    setenv("ANDROID_PROPERTY_WORKSPACE", w, 1);
    pid_t c = fork();
    if (c == 0) { execl("/system/bin/sh", "sh", "-c", argv[2], (char *)0); _exit(127); }
    int status;
    while (waitpid(c, &status, WNOHANG) == 0) {
      struct pollfd p = {prop_sock, POLLIN, 0};
      if (poll(&p, 1, 100) > 0) {
        int k = accept4(prop_sock, 0, 0, SOCK_CLOEXEC);
        if (k >= 0) { prop_request(k); close(k); }
      }
    }
    printf("adbd wanted after the commands: %d\n", svc_by_name("adbd")->want);
    return 0;
  }
  fprintf(stderr, "alm-init runs as PID 1. Tests: alm-init coldboot [-a] | props | props-test GETPROP [NAME]\n");
  return 2;
}
