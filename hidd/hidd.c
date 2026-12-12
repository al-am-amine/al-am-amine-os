/* pocket-hidd — turns the phone into a Bluetooth HID keyboard.
 *
 * Runs as root on the stock BlueZ 4.93 stack (with the input.so plugin
 * removed so PSM 17/19 are free). Registers an HID SDP record over D-Bus
 * (hand-rolled wire protocol: the binary is static, no libdbus), sets the
 * class of device to "keyboard", listens on L2CAP PSM 0x11/0x13 and types
 * text that the Pocket app sends on the abstract unix socket @pocket-hid.
 *
 * Client protocol (one line per command, reply is one line):
 *   STATUS            -> OK <connected 0|1> <host-addr|->
 *   TYPE <hex-utf8>   -> OK <typed> <skipped>
 *   KEY <name>        -> OK          (ENTER TAB ESC BKSP UP DOWN LEFT RIGHT ...)
 *   CONNECT           -> OK|ERR      (reconnect to the last paired host)
 *   DISCOVERABLE      -> OK
 *   DISCONNECT        -> OK
 */
#include <errno.h>
#include <stddef.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define AF_BT 31
#define BTPROTO_L2CAP 0
#define BTPROTO_HCI 1
#define SOL_L2CAP 6
#define HOST_FILE "/data/pocket/hid_host"
#define OS_FILE "/data/pocket/hid_os" /* win | linux | mac: how non-ASCII characters are typed */
#define UID_FILE "/system/etc/pocket.uid"

typedef struct { uint8_t b[6]; } __attribute__((packed)) bdaddr_t;
struct sockaddr_l2 {
  uint16_t family;
  uint16_t psm;
  bdaddr_t bdaddr;
  uint16_t cid;
} __attribute__((packed));
struct sockaddr_hci {
  uint16_t family;
  uint16_t dev;
  uint16_t channel;
};

static void logm(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void logm(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  time_t t = time(0);
  struct tm tm;
  localtime_r(&t, &tm);
  fprintf(stderr, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
  va_end(ap);
}

/* ------------------------------------------------------------------ D-Bus */

typedef struct { uint8_t *p; size_t n, cap; } buf_t;

static void b_need(buf_t *b, size_t k) {
  if (b->n + k > b->cap) {
    b->cap = (b->n + k) * 2 + 64;
    b->p = realloc(b->p, b->cap);
  }
}
static void b_pad(buf_t *b, size_t a) { while (b->n % a) { b_need(b, 1); b->p[b->n++] = 0; } }
static void b_u8(buf_t *b, uint8_t v) { b_need(b, 1); b->p[b->n++] = v; }
static void b_u32(buf_t *b, uint32_t v) { b_pad(b, 4); b_need(b, 4); memcpy(b->p + b->n, &v, 4); b->n += 4; }
static void b_str(buf_t *b, const char *s) {
  uint32_t l = strlen(s);
  b_u32(b, l);
  b_need(b, l + 1);
  memcpy(b->p + b->n, s, l + 1);
  b->n += l + 1;
}
static void b_sig(buf_t *b, const char *s) {
  uint8_t l = strlen(s);
  b_u8(b, l);
  b_need(b, l + 1);
  memcpy(b->p + b->n, s, l + 1);
  b->n += l + 1;
}
static void b_field(buf_t *b, uint8_t code, const char *sig, const char *val) {
  b_pad(b, 8);
  b_u8(b, code);
  b_sig(b, sig);
  if (sig[0] == 'g') b_sig(b, val); else b_str(b, val);
}

static int dbus_fd = -1;
static uint32_t dbus_serial = 1;

static int read_full(int fd, void *p, size_t n) {
  size_t got = 0;
  while (got < n) {
    ssize_t r = read(fd, (char *)p + got, n - got);
    if (r <= 0) { if (r < 0 && errno == EINTR) continue; return -1; }
    got += r;
  }
  return 0;
}

static int dbus_connect(void) {
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un a = {0};
  a.sun_family = AF_UNIX;
  strcpy(a.sun_path, "/dev/socket/dbus");
  if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { logm("dbus connect: %s", strerror(errno)); close(fd); return -1; }
  char uid[16], hex[40] = {0}, line[256];
  snprintf(uid, sizeof uid, "%d", (int)getuid());
  for (size_t i = 0; uid[i]; i++) sprintf(hex + i * 2, "%02x", uid[i]);
  write(fd, "\0", 1);
  int l = snprintf(line, sizeof line, "AUTH EXTERNAL %s\r\n", hex);
  write(fd, line, l);
  int n = 0;
  while (n < (int)sizeof line - 1 && read(fd, line + n, 1) == 1) { if (line[n++] == '\n') break; }
  line[n] = 0;
  if (strncmp(line, "OK", 2) != 0) { logm("dbus auth failed: %s", line); close(fd); return -1; }
  write(fd, "BEGIN\r\n", 7);
  dbus_fd = fd;
  return 0;
}

/* Sends a method call; body is pre-marshalled. Returns reply body (malloc'd)
 * or NULL on error. Skips unrelated messages (signals). */
static uint8_t *dbus_call(const char *dest, const char *path, const char *iface, const char *member,
                          const char *sig, const uint8_t *body, uint32_t blen, int *is_err, uint32_t *rlen) {
  buf_t h = {0};
  uint32_t serial = dbus_serial++;
  b_u8(&h, 'l'); b_u8(&h, 1); b_u8(&h, 0); b_u8(&h, 1);
  b_u32(&h, blen);
  b_u32(&h, serial);
  b_u32(&h, 0); /* fields array length, patched below */
  size_t arr_start = h.n;
  b_field(&h, 1, "o", path);
  if (iface) b_field(&h, 2, "s", iface);
  b_field(&h, 3, "s", member);
  if (dest) b_field(&h, 6, "s", dest);
  if (sig && *sig) b_field(&h, 8, "g", sig);
  uint32_t alen = h.n - arr_start;
  memcpy(h.p + 12, &alen, 4);
  b_pad(&h, 8);
  if (write(dbus_fd, h.p, h.n) != (ssize_t)h.n || (blen && write(dbus_fd, body, blen) != (ssize_t)blen)) {
    free(h.p);
    return NULL;
  }
  free(h.p);
  for (;;) {
    uint8_t fh[16];
    if (read_full(dbus_fd, fh, 16)) return NULL;
    uint32_t bl, fl;
    memcpy(&bl, fh + 4, 4);
    memcpy(&fl, fh + 12, 4);
    uint32_t hl = 16 + fl;
    uint32_t padded = (hl + 7) & ~7u;
    uint8_t *rest = malloc(padded - 16 + bl + 1);
    if (read_full(dbus_fd, rest, padded - 16 + bl)) { free(rest); return NULL; }
    /* find REPLY_SERIAL (code 5, sig "u") */
    uint32_t reply_to = 0;
    size_t i = 0;
    while (i < fl) {
      i = (i + 7) & ~7u; /* fields start at offset 16 which is 8-aligned */
      if (i >= fl) break;
      uint8_t code = rest[i];
      uint8_t sl = rest[i + 1];
      char s0 = rest[i + 2];
      i += 3 + sl;
      if (s0 == 'u') { i = (i + 3) & ~3u; uint32_t v; memcpy(&v, rest + i, 4); if (code == 5) reply_to = v; i += 4; }
      else if (s0 == 's' || s0 == 'o') { i = (i + 3) & ~3u; uint32_t sl2; memcpy(&sl2, rest + i, 4); i += 4 + sl2 + 1; }
      else if (s0 == 'g') { uint8_t gl = rest[i]; i += 1 + gl + 1; }
      else break;
    }
    uint8_t type = fh[1];
    if ((type == 2 || type == 3) && reply_to == serial) {
      uint8_t *b = malloc(bl + 1);
      memcpy(b, rest + (padded - 16), bl);
      b[bl] = 0;
      free(rest);
      *is_err = type == 3;
      if (rlen) *rlen = bl;
      return b;
    }
    free(rest);
  }
}

static const char HID_DESC_HEX[] =
    "05010906a1018501050719e029e71500250175019508810295017508810395057501"
    "050819012905910295017503910395067508150025650507190029658100c0";

static char *sdp_xml(void) {
  /* strip the stray quote used only to keep the literal readable */
  char desc[256] = {0};
  size_t j = 0;
  for (const char *p = HID_DESC_HEX; *p && j < sizeof desc - 1; p++) if (*p != '\'') desc[j++] = *p;
  static char x[4096];
  snprintf(x, sizeof x,
           "<?xml version=\"1.0\" encoding=\"UTF-8\" ?><record>"
           "<attribute id=\"0x0001\"><sequence><uuid value=\"0x1124\" /></sequence></attribute>"
           "<attribute id=\"0x0004\"><sequence><sequence><uuid value=\"0x0100\" /><uint16 value=\"0x0011\" /></sequence>"
           "<sequence><uuid value=\"0x0011\" /></sequence></sequence></attribute>"
           "<attribute id=\"0x0005\"><sequence><uuid value=\"0x1002\" /></sequence></attribute>"
           "<attribute id=\"0x0006\"><sequence><uint16 value=\"0x656e\" /><uint16 value=\"0x006a\" /><uint16 value=\"0x0100\" /></sequence></attribute>"
           "<attribute id=\"0x0009\"><sequence><sequence><uuid value=\"0x1124\" /><uint16 value=\"0x0100\" /></sequence></sequence></attribute>"
           "<attribute id=\"0x000d\"><sequence><sequence><sequence><uuid value=\"0x0100\" /><uint16 value=\"0x0013\" /></sequence>"
           "<sequence><uuid value=\"0x0011\" /></sequence></sequence></sequence></attribute>"
           "<attribute id=\"0x0100\"><text value=\"Pocket Keyboard\" /></attribute>"
           "<attribute id=\"0x0101\"><text value=\"Keyboard\" /></attribute>"
           "<attribute id=\"0x0102\"><text value=\"Pocket OS\" /></attribute>"
           "<attribute id=\"0x0200\"><uint16 value=\"0x0100\" /></attribute>"
           "<attribute id=\"0x0201\"><uint16 value=\"0x0111\" /></attribute>"
           "<attribute id=\"0x0202\"><uint8 value=\"0x40\" /></attribute>"
           "<attribute id=\"0x0203\"><uint8 value=\"0x00\" /></attribute>"
           "<attribute id=\"0x0204\"><boolean value=\"true\" /></attribute>"
           "<attribute id=\"0x0205\"><boolean value=\"true\" /></attribute>"
           "<attribute id=\"0x0206\"><sequence><sequence><uint8 value=\"0x22\" /><text encoding=\"hex\" value=\"%s\" /></sequence></sequence></attribute>"
           "<attribute id=\"0x0207\"><sequence><sequence><uint16 value=\"0x0409\" /><uint16 value=\"0x0100\" /></sequence></sequence></attribute>"
           "<attribute id=\"0x020b\"><uint16 value=\"0x0100\" /></attribute>"
           "<attribute id=\"0x020c\"><uint16 value=\"0x0c80\" /></attribute>"
           "<attribute id=\"0x020d\"><boolean value=\"true\" /></attribute>"
           "<attribute id=\"0x020e\"><boolean value=\"true\" /></attribute>"
           "</record>",
           desc);
  return x;
}

/* SDP data-element encoder (big endian, BlueZ local registration PDU) */
static void de_u8(buf_t *b, uint8_t v) { b_u8(b, 0x08); b_u8(b, v); }
static void de_u16(buf_t *b, uint16_t v) { b_u8(b, 0x09); b_u8(b, v >> 8); b_u8(b, v & 0xff); }
static void de_uuid(buf_t *b, uint16_t v) { b_u8(b, 0x19); b_u8(b, v >> 8); b_u8(b, v & 0xff); }
static void de_bool(buf_t *b, int v) { b_u8(b, 0x28); b_u8(b, v ? 1 : 0); }
static void de_text(buf_t *b, const uint8_t *t, size_t n) {
  b_u8(b, 0x25); b_u8(b, (uint8_t)n);
  b_need(b, n); memcpy(b->p + b->n, t, n); b->n += n;
}
static void de_str(buf_t *b, const char *s) { de_text(b, (const uint8_t *)s, strlen(s)); }
static size_t de_seq_begin(buf_t *b) { b_u8(b, 0x36); b_u8(b, 0); b_u8(b, 0); return b->n; }
static void de_seq_end(buf_t *b, size_t at) {
  size_t len = b->n - at;
  b->p[at - 2] = len >> 8; b->p[at - 1] = len & 0xff;
}

static int sdp_fd = -1;

static int register_sdp(void) {
  uint8_t desc[128];
  size_t dl = 0;
  for (const char *p = HID_DESC_HEX; p[0] && p[1]; p += 2) {
    unsigned v; sscanf(p, "%2x", &v); desc[dl++] = v;
  }
  buf_t r = {0};
  size_t rec = de_seq_begin(&r), a, c, d;
  /* 0x0000 ServiceRecordHandle: fixed, so the server adds it as-is */
  de_u16(&r, 0x0000); b_u8(&r, 0x0A); b_u8(&r, 0x00); b_u8(&r, 0x01); b_u8(&r, 0x01); b_u8(&r, 0x24);
  /* 0x0001 ServiceClassIDList */
  de_u16(&r, 0x0001); a = de_seq_begin(&r); de_uuid(&r, 0x1124); de_seq_end(&r, a);
  /* 0x0004 ProtocolDescriptorList: L2CAP psm 0x11, HIDP */
  de_u16(&r, 0x0004); a = de_seq_begin(&r);
  c = de_seq_begin(&r); de_uuid(&r, 0x0100); de_u16(&r, 0x0011); de_seq_end(&r, c);
  c = de_seq_begin(&r); de_uuid(&r, 0x0011); de_seq_end(&r, c);
  de_seq_end(&r, a);
  /* 0x0005 BrowseGroupList */
  de_u16(&r, 0x0005); a = de_seq_begin(&r); de_uuid(&r, 0x1002); de_seq_end(&r, a);
  /* 0x0006 LanguageBaseAttributeIDList */
  de_u16(&r, 0x0006); a = de_seq_begin(&r); de_u16(&r, 0x656e); de_u16(&r, 0x006a); de_u16(&r, 0x0100); de_seq_end(&r, a);
  /* 0x0009 BluetoothProfileDescriptorList */
  de_u16(&r, 0x0009); a = de_seq_begin(&r);
  c = de_seq_begin(&r); de_uuid(&r, 0x1124); de_u16(&r, 0x0101); de_seq_end(&r, c);
  de_seq_end(&r, a);
  /* 0x000d AdditionalProtocolDescriptorLists: L2CAP psm 0x13, HIDP */
  de_u16(&r, 0x000d); a = de_seq_begin(&r); c = de_seq_begin(&r);
  d = de_seq_begin(&r); de_uuid(&r, 0x0100); de_u16(&r, 0x0013); de_seq_end(&r, d);
  d = de_seq_begin(&r); de_uuid(&r, 0x0011); de_seq_end(&r, d);
  de_seq_end(&r, c); de_seq_end(&r, a);
  de_u16(&r, 0x0100); de_str(&r, "Pocket Keyboard");
  de_u16(&r, 0x0101); de_str(&r, "Keyboard");
  de_u16(&r, 0x0102); de_str(&r, "Pocket OS");
  de_u16(&r, 0x0200); de_u16(&r, 0x0100);
  de_u16(&r, 0x0201); de_u16(&r, 0x0111);
  de_u16(&r, 0x0202); de_u8(&r, 0x40);
  de_u16(&r, 0x0203); de_u8(&r, 0x00);
  de_u16(&r, 0x0204); de_bool(&r, 1);
  de_u16(&r, 0x0205); de_bool(&r, 1);
  de_u16(&r, 0x0206); a = de_seq_begin(&r); c = de_seq_begin(&r);
  de_u8(&r, 0x22); de_text(&r, desc, dl); de_seq_end(&r, c); de_seq_end(&r, a);
  de_u16(&r, 0x0207); a = de_seq_begin(&r); c = de_seq_begin(&r);
  de_u16(&r, 0x0409); de_u16(&r, 0x0100); de_seq_end(&r, c); de_seq_end(&r, a);
  de_u16(&r, 0x020b); de_u16(&r, 0x0100);
  de_u16(&r, 0x020c); de_u16(&r, 0x0c80);
  de_u16(&r, 0x020d); de_bool(&r, 1);
  de_u16(&r, 0x020e); de_bool(&r, 1);
  de_seq_end(&r, rec);

  if (sdp_fd >= 0) close(sdp_fd);
  sdp_fd = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un ua = {0};
  ua.sun_family = AF_UNIX;
  strcpy(ua.sun_path, "/dev/socket/bluetooth");
  if (connect(sdp_fd, (struct sockaddr *)&ua, sizeof ua) < 0) {
    logm("sdp connect: %s", strerror(errno)); close(sdp_fd); sdp_fd = -1; free(r.p); return -1;
  }
  buf_t q = {0};
  uint16_t plen = 1 + r.n;
  b_u8(&q, 0x75); b_u8(&q, 0x00); b_u8(&q, 0x01); b_u8(&q, plen >> 8); b_u8(&q, plen & 0xff);
  b_u8(&q, 0);                               /* flags */
  b_need(&q, r.n); memcpy(q.p + q.n, r.p, r.n); q.n += r.n;
  free(r.p);
  write(sdp_fd, q.p, q.n);
  free(q.p);
  uint8_t rsp[64];
  ssize_t n = read(sdp_fd, rsp, sizeof rsp);
  { char hx[200] = {0}; for (int i = 0; i < n && i < 40; i++) sprintf(hx + i * 3, "%02x ", rsp[i]); logm("sdp rsp: %s", hx); }
  if (n >= 9 && rsp[0] == 0x76) {
    logm("SDP record registered, handle 0x%02x%02x%02x%02x", rsp[5], rsp[6], rsp[7], rsp[8]);
    return 0;
  }
  logm("SDP register failed (n=%d pdu=0x%02x)", (int)n, n > 0 ? rsp[0] : 0);
  close(sdp_fd); sdp_fd = -1;
  return -1;
}

/* -------------------------------------------------------------------- HCI */

static int hci_cmd(uint16_t ogf, uint16_t ocf, const uint8_t *p, uint8_t plen) {
  int s = socket(AF_BT, SOCK_RAW, BTPROTO_HCI);
  if (s < 0) return -1;
  struct sockaddr_hci a = {AF_BT, 0, 0};
  if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) { close(s); return -1; }
  uint8_t pkt[260];
  uint16_t op = (ogf << 10) | ocf;
  pkt[0] = 0x01;
  pkt[1] = op & 0xff;
  pkt[2] = op >> 8;
  pkt[3] = plen;
  memcpy(pkt + 4, p, plen);
  int r = write(s, pkt, 4 + plen) == 4 + plen ? 0 : -1;
  close(s);
  return r;
}

static void set_keyboard_class(void) {
  /* major: peripheral (0x05), minor: keyboard (0x40); services: rendering +
   * audio, so phones also offer the phone as a speaker (alm-audio's A2DP sink) */
  uint8_t c[3] = {0x40, 0x05, 0x24}; /* 0x240540 (0x25 also set "limited discoverable") */
  hci_cmd(0x03, 0x0024, c, 3);
}

static void set_discoverable(void) {
  uint8_t v = 0x03; /* inquiry + page scan */
  hci_cmd(0x03, 0x001a, &v, 1);
}

/* Settings > Bluetooth > Visible: keep the radio as the owner chose it, whatever
 * bluetoothd does (its discoverable timeout used to hide the phone after 2 min) */
static time_t pair_until; /* "Pair new": visible for 3 minutes whatever the setting */
static void keep_visibility(void) {
  if (time(0) < pair_until) { set_discoverable(); return; }
  char buf[4096];
  int f = open("/data/alm/settings.conf", O_RDONLY);
  if (f < 0) return;
  ssize_t n = read(f, buf, sizeof buf - 1);
  close(f);
  if (n <= 0) return;
  buf[n] = 0;
  const char *p = strstr(buf, "bt_visible=");
  if (!p || (p != buf && p[-1] != '\n')) return;
  uint8_t v = p[11] == '1' ? 0x03 : 0x02; /* visible + connectable, or paired computers only */
  hci_cmd(0x03, 0x001a, &v, 1);
}

/* ------------------------------------------------------------------ L2CAP */

static int l2_listen(uint16_t psm) {
  int s = socket(AF_BT, SOCK_SEQPACKET, BTPROTO_L2CAP);
  if (s < 0) return -1;
  struct sockaddr_l2 a;
  memset(&a, 0, sizeof a);
  a.family = AF_BT;
  a.psm = psm;
  if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) { logm("bind psm %u: %s", psm, strerror(errno)); close(s); return -1; }
  if (listen(s, 1) < 0) { close(s); return -1; }
  return s;
}

static int l2_connect(const bdaddr_t *dst, uint16_t psm) {
  int s = socket(AF_BT, SOCK_SEQPACKET, BTPROTO_L2CAP);
  if (s < 0) return -1;
  struct sockaddr_l2 a;
  memset(&a, 0, sizeof a);
  a.family = AF_BT;
  a.psm = psm;
  a.bdaddr = *dst;
  if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { logm("connect psm %u: %s", psm, strerror(errno)); close(s); return -1; }
  return s;
}

static void ba2str(const bdaddr_t *b, char *out) {
  sprintf(out, "%02X:%02X:%02X:%02X:%02X:%02X", b->b[5], b->b[4], b->b[3], b->b[2], b->b[1], b->b[0]);
}
static int str2ba(const char *s, bdaddr_t *b) {
  unsigned v[6];
  if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return -1;
  for (int i = 0; i < 6; i++) b->b[5 - i] = v[i];
  return 0;
}

/* ---------------------------------------------------------------- keymap */

/* US layout: ASCII -> (shift?, usage) */
static int ascii_key(unsigned char c, uint8_t *mod, uint8_t *key) {
  static const char *sh_num = ")!@#$%^&*(";
  *mod = 0;
  if (c >= 'a' && c <= 'z') { *key = 4 + c - 'a'; return 1; }
  if (c >= 'A' && c <= 'Z') { *key = 4 + c - 'A'; *mod = 2; return 1; }
  if (c >= '1' && c <= '9') { *key = 30 + c - '1'; return 1; }
  if (c == '0') { *key = 39; return 1; }
  for (int i = 0; i < 10; i++) if (c == (unsigned char)sh_num[i]) { *key = i == 0 ? 39 : 29 + i; *mod = 2; return 1; }
  switch (c) {
    case '\n': *key = 40; return 1;
    case '\t': *key = 43; return 1;
    case ' ': *key = 44; return 1;
    case '-': *key = 45; return 1; case '_': *key = 45; *mod = 2; return 1;
    case '=': *key = 46; return 1; case '+': *key = 46; *mod = 2; return 1;
    case '[': *key = 47; return 1; case '{': *key = 47; *mod = 2; return 1;
    case ']': *key = 48; return 1; case '}': *key = 48; *mod = 2; return 1;
    case '\\': *key = 49; return 1; case '|': *key = 49; *mod = 2; return 1;
    case ';': *key = 51; return 1; case ':': *key = 51; *mod = 2; return 1;
    case '\'': *key = 52; return 1; case '"': *key = 52; *mod = 2; return 1;
    case '`': *key = 53; return 1; case '~': *key = 53; *mod = 2; return 1;
    case ',': *key = 54; return 1; case '<': *key = 54; *mod = 2; return 1;
    case '.': *key = 55; return 1; case '>': *key = 55; *mod = 2; return 1;
    case '/': *key = 56; return 1; case '?': *key = 56; *mod = 2; return 1;
  }
  return 0;
}

static const struct { const char *n; uint8_t mod, key; } NAMED[] = {
    {"ENTER", 0, 40}, {"ESC", 0, 41}, {"BKSP", 0, 42}, {"TAB", 0, 43}, {"SPACE", 0, 44},
    {"RIGHT", 0, 79}, {"LEFT", 0, 80}, {"DOWN", 0, 81}, {"UP", 0, 82}, {"HOME", 0, 74},
    {"END", 0, 77}, {"PGUP", 0, 75}, {"PGDN", 0, 78}, {"DEL", 0, 76}, {"F5", 0, 62},
    {"CTRL_A", 1, 4}, {"CTRL_C", 1, 6}, {"CTRL_V", 1, 25}, {"CTRL_L", 1, 15}, {"WIN_L", 8, 15},
    {"WIN_R", 8, 21}, {"ALT_TAB", 4, 43}, {"CTRL_ALT_DEL", 5, 76}, {"WIN", 8, 0},
};

/* --------------------------------------------------------------- session */

static int srv_ctrl = -1, srv_intr = -1, s_ctrl = -1, s_intr = -1;
static bdaddr_t host;
static int have_host;

static int send_report(uint8_t mod, uint8_t key) {
  uint8_t r[10] = {0xA1, 0x01, mod, 0, key, 0, 0, 0, 0, 0};
  if (s_intr < 0) return -1;
  if (send(s_intr, r, sizeof r, 0) != sizeof r) return -1;
  return 0;
}

static int tap(uint8_t mod, uint8_t key) {
  if (send_report(mod, key)) return -1;
  usleep(9000);
  if (send_report(0, 0)) return -1;
  usleep(9000);
  return 0;
}

/* --------------------------------------------------------- unicode input
 * A HID keyboard only has keys, so characters outside US ASCII are typed with
 * the computer's own Unicode entry (each needs a one-time setting on the PC):
 *   win   : hold Alt, numpad '+', hex digits   (registry EnableHexNumpad = 1)
 *   linux : Ctrl+Shift+U, hex digits, Space    (GTK / IBus, on by default)
 *   mac   : hold Option, 4 hex digits          (input source "Unicode Hex Input") */
static char host_os[8] = "win";
static int host_leds = -1; /* bit0 Num Lock, from the computer's LED report */

static void load_os(void) {
  char b[8] = {0};
  int f = open(OS_FILE, O_RDONLY);
  if (f < 0) return;
  read(f, b, sizeof b - 1);
  close(f);
  b[strcspn(b, "\r\n")] = 0;
  if (!strcmp(b, "win") || !strcmp(b, "linux") || !strcmp(b, "mac")) snprintf(host_os, sizeof host_os, "%s", b);
}

static void save_os(void) {
  int f = open(OS_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (f < 0) return;
  write(f, host_os, strlen(host_os));
  close(f);
}

static uint8_t hex_key(int d) { return d == 0 ? 39 : d < 10 ? 29 + d : 4 + d - 10; } /* 0-9 row, a-f letters */
static uint8_t kp_key(int d) { return d == 0 ? 0x62 : 0x58 + d; }                    /* numpad 0-9 */

static int tap(uint8_t mod, uint8_t key);
static int send_report(uint8_t mod, uint8_t key);

static int uni_hex(uint32_t cp, char *out) { return sprintf(out, cp > 0xFFFF ? "%x" : "%04x", cp); }

static int uni_type(uint32_t cp) {
  char h[12];
  int n = uni_hex(cp, h);
  if (!strcmp(host_os, "linux")) {
    if (tap(0x03, 0x18)) return -1; /* Ctrl+Shift+U */
    for (int i = 0; i < n; i++) if (tap(0, hex_key(h[i] <= '9' ? h[i] - '0' : h[i] - 'a' + 10))) return -1;
    return tap(0, 44); /* Space commits */
  }
  if (!strcmp(host_os, "mac")) {
    uint32_t u[2] = {cp, 0};
    int nu = 1;
    if (cp > 0xFFFF) { cp -= 0x10000; u[0] = 0xD800 + (cp >> 10); u[1] = 0xDC00 + (cp & 0x3FF); nu = 2; }
    for (int k = 0; k < nu; k++) {
      char g[8];
      sprintf(g, "%04x", u[k]);
      for (int i = 0; i < 4; i++) {
        int d = g[i] <= '9' ? g[i] - '0' : g[i] - 'a' + 10;
        if (send_report(0x04, hex_key(d)) || send_report(0x04, 0)) return -1;
        usleep(9000);
      }
      if (send_report(0, 0)) return -1;
      usleep(9000);
    }
    return 0;
  }
  /* windows: numpad digits need Num Lock on */
  int numlock_off = host_leds >= 0 && !(host_leds & 1);
  if (numlock_off && tap(0, 0x53)) return -1;
  if (send_report(0x04, 0) || send_report(0x04, 0x57) || send_report(0x04, 0)) return -1; /* Alt down, numpad + */
  usleep(9000);
  for (int i = 0; i < n; i++) {
    int d = h[i] <= '9' ? h[i] - '0' : h[i] - 'a' + 10;
    uint8_t k = d < 10 ? kp_key(d) : hex_key(d);
    if (send_report(0x04, k) || send_report(0x04, 0)) return -1;
    usleep(9000);
  }
  if (send_report(0, 0)) return -1; /* Alt up types the character */
  usleep(12000);
  if (numlock_off) tap(0, 0x53);
  return 0;
}

static void close_session(void) {
  if (s_intr >= 0) close(s_intr);
  if (s_ctrl >= 0) close(s_ctrl);
  s_intr = s_ctrl = -1;
  logm("session closed");
}

static void save_host(void) {
  int f = open(HOST_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (f < 0) return;
  char s[20];
  ba2str(&host, s);
  write(f, s, strlen(s));
  close(f);
}

static void load_host(void) {
  char s[32] = {0};
  int f = open(HOST_FILE, O_RDONLY);
  if (f < 0) return;
  read(f, s, sizeof s - 1);
  close(f);
  have_host = str2ba(s, &host) == 0;
}

static int do_connect(void) {
  if (s_intr >= 0) return 0;
  if (!have_host) return -1;
  close_session();
  s_ctrl = l2_connect(&host, 0x11);
  if (s_ctrl < 0) return -1;
  s_intr = l2_connect(&host, 0x13);
  if (s_intr < 0) { close_session(); return -1; }
  logm("reconnected to host");
  return 0;
}

static void handle_ctrl_msg(void) {
  uint8_t b[64];
  ssize_t n = recv(s_ctrl, b, sizeof b, 0);
  if (n <= 0) { close_session(); return; }
  uint8_t t = b[0] >> 4;
  uint8_t ok = 0x00, unsupported = 0x03;
  if (t == 0x1 && (b[0] & 0x0f) == 0x05) { close_session(); return; } /* virtual cable unplug */
  if (t == 0x7 || t == 0x9 || t == 0x5) send(s_ctrl, &ok, 1, 0);  /* SET_PROTOCOL, SET_IDLE, SET_REPORT */
  else if (t == 0x4) {                                                /* GET_REPORT */
    uint8_t r[10] = {0xA1, 0x01, 0, 0, 0, 0, 0, 0, 0, 0};
    send(s_ctrl, r, sizeof r, 0);
  } else if (t == 0x6 || t == 0x8) {                                  /* GET_PROTOCOL / GET_IDLE */
    uint8_t r[2] = {0xA0, t == 0x6 ? 1 : 0};
    send(s_ctrl, r, 2, 0);
  } else send(s_ctrl, &unsupported, 1, 0);
}

/* ---------------------------------------------------------------- client */

static uid_t app_uid(void) {
  char b[16] = {0};
  int f = open(UID_FILE, O_RDONLY);
  if (f < 0) return (uid_t)-1;
  read(f, b, sizeof b - 1);
  close(f);
  return (uid_t)atoi(b);
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static void client_cmd(int c, char *line) {
  char out[128];
  size_t L = strlen(line);
  while (L && (line[L - 1] == '\n' || line[L - 1] == '\r')) line[--L] = 0;
  if (!strcmp(line, "STATUS")) {
    char a[20] = "-";
    if (have_host) ba2str(&host, a);
    snprintf(out, sizeof out, "OK %d %s\n", s_intr >= 0, a);
  } else if (!strncmp(line, "TYPE ", 5)) {
    if (s_intr < 0) do_connect();
    if (s_intr < 0) snprintf(out, sizeof out, "ERR not-connected\n");
    else {
      int typed = 0, skipped = 0;
      uint8_t bytes[2048];
      int nb = 0;
      for (char *p = line + 5; p[0] && p[1] && nb < (int)sizeof bytes; p += 2) {
        int hi = hexval(p[0]), lo = hexval(p[1]);
        if (hi < 0 || lo < 0) break;
        bytes[nb++] = hi << 4 | lo;
      }
      for (int i = 0; i < nb;) {
        uint32_t cp = bytes[i];
        int len = cp < 0x80 ? 1 : (cp & 0xE0) == 0xC0 ? 2 : (cp & 0xF0) == 0xE0 ? 3 : (cp & 0xF8) == 0xF0 ? 4 : 1;
        if (len > 1) {
          cp &= 0xFF >> (len + 1);
          for (int k = 1; k < len && i + k < nb; k++) cp = cp << 6 | (bytes[i + k] & 63);
        }
        i += len;
        uint8_t mod, key;
        if (cp < 0x80 && ascii_key(cp, &mod, &key)) { if (tap(mod, key)) break; typed++; }
        else if (cp >= 0x80) { if (uni_type(cp)) break; typed++; }
        else skipped++;
      }
      memset(bytes, 0, sizeof bytes); /* may hold typed secrets */
      snprintf(out, sizeof out, "OK %d %d\n", typed, skipped);
    }
  } else if (!strncmp(line, "KEY ", 4)) {
    if (s_intr < 0) do_connect();
    int done = 0;
    for (size_t i = 0; i < sizeof NAMED / sizeof NAMED[0]; i++)
      if (!strcmp(line + 4, NAMED[i].n)) { done = tap(NAMED[i].mod, NAMED[i].key) == 0; break; }
    snprintf(out, sizeof out, done ? "OK\n" : "ERR\n");
  } else if (!strncmp(line, "OS ", 3)) {
    const char *o = line + 3;
    if (!strcmp(o, "win") || !strcmp(o, "linux") || !strcmp(o, "mac")) {
      snprintf(host_os, sizeof host_os, "%s", o);
      save_os();
      snprintf(out, sizeof out, "OK %s\n", host_os);
    } else snprintf(out, sizeof out, "ERR os\n");
  } else if (!strcmp(line, "OS")) {
    snprintf(out, sizeof out, "OK %s\n", host_os);
  } else if (!strcmp(line, "CONNECT")) {
    snprintf(out, sizeof out, do_connect() == 0 ? "OK\n" : "ERR\n");
  } else if (!strcmp(line, "DISCOVERABLE")) {
    pair_until = time(0) + 180;
    set_keyboard_class();
    set_discoverable();
    snprintf(out, sizeof out, "OK\n");
  } else if (!strcmp(line, "DISCONNECT")) {
    close_session();
    snprintf(out, sizeof out, "OK\n");
  } else snprintf(out, sizeof out, "ERR unknown\n");
  write(c, out, strlen(out));
}

int main(int argc, char **argv) {
  signal(SIGPIPE, SIG_IGN);
  if (argc > 1 && !strcmp(argv[1], "-d")) { /* daemonize, log to file */
    if (fork() > 0) return 0;
    setsid();
    int lf = open("/data/pocket/hidd.log", O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (lf >= 0) { dup2(lf, 2); dup2(lf, 1); }
    int nf = open("/dev/null", O_RDONLY);
    if (nf >= 0) dup2(nf, 0);
  }
  load_host();
  load_os();
  for (int i = 0; i < 30 && register_sdp() != 0; i++) sleep(2);
  set_keyboard_class();
  srv_ctrl = l2_listen(0x11);
  srv_intr = l2_listen(0x13);
  if (srv_ctrl < 0 || srv_intr < 0) { logm("cannot listen on HID PSMs"); return 1; }

  int ls = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un ua = {0};
  ua.sun_family = AF_UNIX;
  const char *name = "pocket-hid";
  memcpy(ua.sun_path + 1, name, strlen(name));
  if (bind(ls, (struct sockaddr *)&ua, offsetof(struct sockaddr_un, sun_path) + 1 + strlen(name)) < 0 || listen(ls, 4) < 0) {
    logm("control socket: %s", strerror(errno));
    return 1;
  }
  logm("pocket-hidd ready");
  time_t last_class = 0;
  for (;;) {
    struct pollfd p[6];
    int n = 0;
    p[n++] = (struct pollfd){srv_ctrl, POLLIN, 0};
    p[n++] = (struct pollfd){srv_intr, POLLIN, 0};
    p[n++] = (struct pollfd){ls, POLLIN, 0};
    int ic = -1, ii = -1;
    if (s_ctrl >= 0) { ic = n; p[n++] = (struct pollfd){s_ctrl, POLLIN, 0}; }
    if (s_intr >= 0) { ii = n; p[n++] = (struct pollfd){s_intr, POLLIN, 0}; }
    int is = -1;
    if (sdp_fd >= 0) { is = n; p[n++] = (struct pollfd){sdp_fd, POLLIN, 0}; }
    int r = poll(p, n, 5000);
    if (time(0) - last_class > 20) { set_keyboard_class(); keep_visibility(); last_class = time(0); } /* bluetoothd resets them */
    if (sdp_fd < 0 && time(0) - last_class > 5) register_sdp();
    if (r <= 0) continue;
    if (is >= 0 && (p[is].revents & (POLLIN | POLLHUP | POLLERR))) {
      logm("bluetoothd went away; re-registering");
      close(sdp_fd); sdp_fd = -1; sleep(3); register_sdp(); set_keyboard_class();
      continue;
    }
    if (p[0].revents & POLLIN) {
      struct sockaddr_l2 a;
      socklen_t al = sizeof a;
      int s = accept(srv_ctrl, (struct sockaddr *)&a, &al);
      if (s >= 0) {
        if (s_ctrl >= 0) close(s_ctrl);
        s_ctrl = s;
        host = a.bdaddr;
        have_host = 1;
        save_host();
        char hs[20];
        ba2str(&host, hs);
        logm("control channel from %s", hs);
      }
    }
    if (p[1].revents & POLLIN) {
      int s = accept(srv_intr, 0, 0);
      if (s >= 0) { if (s_intr >= 0) close(s_intr); s_intr = s; logm("interrupt channel up"); }
    }
    if (p[2].revents & POLLIN) {
      int c = accept(ls, 0, 0);
      if (c >= 0) {
        struct ucred cr;
        socklen_t cl = sizeof cr;
        if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cr, &cl) == 0 && (cr.uid == 0 || cr.uid == 2000 || cr.uid == app_uid())) {
          static char line[65536];
          int len = 0;
          ssize_t k;
          while (len < (int)sizeof line - 1 && (k = read(c, line + len, sizeof line - 1 - len)) > 0) {
            len += k;
            if (line[len - 1] == '\n') break;
          }
          line[len] = 0;
          client_cmd(c, line);
        }
        close(c);
      }
    }
    if (ic >= 0 && ic < n && (p[ic].revents & (POLLIN | POLLHUP | POLLERR))) {
      if (p[ic].revents & POLLIN) handle_ctrl_msg(); else close_session();
    }
    if (ii >= 0 && ii < n && s_intr >= 0 && (p[ii].revents & (POLLHUP | POLLERR))) close_session();
    else if (ii >= 0 && ii < n && s_intr >= 0 && (p[ii].revents & POLLIN)) {
      uint8_t b[64];
      ssize_t got = recv(s_intr, b, sizeof b, 0);
      if (got <= 0) close_session();
      else if (got >= 3 && b[0] == 0xA2 && b[1] == 0x01) host_leds = b[2]; /* LED state: Num/Caps/Scroll Lock */
    }
  }
}
