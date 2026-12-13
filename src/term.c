/* AL-AM-AMINE Terminal: a VT100/xterm subset emulator on a pty running
 * BusyBox ash, with scrollback, 256 colours, alt screen and an extra-keys row. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "apps.h"
#include "i18n.h"
#include "settings.h"

#define COLS_MAX 96
#define ROWS_MAX 64
#define SB_LINES 600
#define FPX 15.0f /* ~52 columns: readable on this small screen, still enough for tools */

enum { A_BOLD = 1, A_REV = 2, A_UL = 4 };
typedef struct { uint32_t ch; uint16_t fg, bg; uint8_t at; } cell_t; /* fg/bg 256 = default */

static cell_t pri[ROWS_MAX][COLS_MAX], alt[ROWS_MAX][COLS_MAX], (*scr)[COLS_MAX] = pri;
static cell_t sb[SB_LINES][COLS_MAX];
static int sb_head, sb_n; /* ring buffer of scrolled-off lines */
static int cols = 56, rows = 24, cx, cy, scx, scy, top, bot, wrapnext, cursor_on = 1, using_alt;
static uint16_t cfg = 256, cbg = 256;
static uint8_t cat_;
static int mfd = -1, pid = -1, ctrl, cw = 8, lh = 17, view_back; /* lines scrolled back */
static int in_kali;             /* the shell we spawned is Kali's zsh */
static char pending[320];       /* queued by term_run() for the next enter */
static int pending_run, pending_set;
static char sendq[360];         /* a queued line waits for a fresh shell's first prompt */
static int sendq_n;
static int st, csi_n, csi_p[16], csi_priv, utf_need;
static uint32_t utf_cp;
static int dirty = 1;
static char title[64] = "Terminal";

static uint32_t pal[256];

static void init_palette(void) {
  /* 16 base colours tuned to the AL-AM-AMINE theme */
  static const int base[16][3] = {{12, 12, 18},   {255, 84, 104}, {64, 214, 170},  {255, 184, 64},
                                  {56, 140, 255}, {170, 110, 255}, {60, 210, 230}, {210, 206, 222},
                                  {90, 86, 110},  {255, 120, 140}, {110, 240, 200}, {255, 210, 110},
                                  {110, 175, 255}, {200, 150, 255}, {120, 230, 245}, {250, 248, 255}};
  for (int i = 0; i < 16; i++) pal[i] = rgb(base[i][0], base[i][1], base[i][2]);
  for (int i = 16; i < 232; i++) {
    int n = i - 16, r = n / 36, g = n / 6 % 6, b = n % 6;
    pal[i] = rgb(r ? r * 40 + 55 : 0, g ? g * 40 + 55 : 0, b ? b * 40 + 55 : 0);
  }
  for (int i = 232; i < 256; i++) { int v = 8 + (i - 232) * 10; pal[i] = rgb(v, v, v); }
}

static cell_t blank(void) { return (cell_t){' ', cfg, cbg, 0}; }

static void clear_line(cell_t *l, int from, int to) {
  for (int x = from; x < to && x < COLS_MAX; x++) l[x] = blank();
}

static void push_sb(cell_t *l) {
  if (using_alt) return;
  memcpy(sb[sb_head], l, sizeof sb[0]);
  sb_head = (sb_head + 1) % SB_LINES;
  if (sb_n < SB_LINES) sb_n++;
}

static void scroll_up(int t, int b, int n) {
  for (int k = 0; k < n; k++) {
    if (t == 0) push_sb(scr[0]);
    memmove(scr[t], scr[t + 1], sizeof scr[0] * (b - t));
    clear_line(scr[b], 0, COLS_MAX);
  }
  dirty = 1;
}

static void scroll_down(int t, int b, int n) {
  for (int k = 0; k < n; k++) {
    memmove(scr[t + 1], scr[t], sizeof scr[0] * (b - t));
    clear_line(scr[t], 0, COLS_MAX);
  }
  dirty = 1;
}

static void newline(void) {
  if (cy == bot) scroll_up(top, bot, 1);
  else if (cy < rows - 1) cy++;
}

static void put(uint32_t ch) {
  if (wrapnext) { cx = 0; newline(); wrapnext = 0; }
  scr[cy][cx] = (cell_t){ch, cfg, cbg, cat_};
  if (cx == cols - 1) wrapnext = 1;
  else cx++;
  dirty = 1;
}

static int P(int i, int def) { return i < csi_n && csi_p[i] > 0 ? csi_p[i] : def; }

static void clampc(void) {
  if (cx < 0) cx = 0;
  if (cx >= cols) cx = cols - 1;
  if (cy < 0) cy = 0;
  if (cy >= rows) cy = rows - 1;
  wrapnext = 0;
}

static void sgr(void) {
  if (!csi_n) { cfg = cbg = 256; cat_ = 0; return; }
  for (int i = 0; i < csi_n; i++) {
    int p = csi_p[i];
    if (p == 0) { cfg = cbg = 256; cat_ = 0; }
    else if (p == 1) cat_ |= A_BOLD;
    else if (p == 4) cat_ |= A_UL;
    else if (p == 7) cat_ |= A_REV;
    else if (p == 22) cat_ &= ~A_BOLD;
    else if (p == 24) cat_ &= ~A_UL;
    else if (p == 27) cat_ &= ~A_REV;
    else if (p >= 30 && p <= 37) cfg = p - 30;
    else if (p == 39) cfg = 256;
    else if (p >= 40 && p <= 47) cbg = p - 40;
    else if (p == 49) cbg = 256;
    else if (p >= 90 && p <= 97) cfg = p - 90 + 8;
    else if (p >= 100 && p <= 107) cbg = p - 100 + 8;
    else if ((p == 38 || p == 48) && i + 2 < csi_n && csi_p[i + 1] == 5) {
      if (p == 38) cfg = csi_p[i + 2] & 255; else cbg = csi_p[i + 2] & 255;
      i += 2;
    } else if ((p == 38 || p == 48) && i + 4 < csi_n && csi_p[i + 1] == 2) { /* truecolor -> nearest cube */
      int r = csi_p[i + 2], g = csi_p[i + 3], b = csi_p[i + 4];
      int idx = 16 + 36 * (r * 5 / 255) + 6 * (g * 5 / 255) + b * 5 / 255;
      if (p == 38) cfg = idx; else cbg = idx;
      i += 4;
    }
  }
}

static void set_alt(int on) {
  if (on == using_alt) return;
  using_alt = on;
  scr = on ? alt : pri;
  if (on) for (int y = 0; y < ROWS_MAX; y++) clear_line(alt[y], 0, COLS_MAX);
  dirty = 1;
}

static void csi(char f) {
  switch (f) {
    case 'A': cy -= P(0, 1); clampc(); break;
    case 'B': cy += P(0, 1); clampc(); break;
    case 'C': cx += P(0, 1); clampc(); break;
    case 'D': cx -= P(0, 1); clampc(); break;
    case 'E': cy += P(0, 1); cx = 0; clampc(); break;
    case 'F': cy -= P(0, 1); cx = 0; clampc(); break;
    case 'G': cx = P(0, 1) - 1; clampc(); break;
    case 'd': cy = P(0, 1) - 1; clampc(); break;
    case 'H': case 'f': cy = P(0, 1) - 1; cx = P(1, 1) - 1; clampc(); break;
    case 'J': {
      int m = csi_n ? csi_p[0] : 0;
      if (m == 0) { clear_line(scr[cy], cx, COLS_MAX); for (int y = cy + 1; y < rows; y++) clear_line(scr[y], 0, COLS_MAX); }
      else if (m == 1) { clear_line(scr[cy], 0, cx + 1); for (int y = 0; y < cy; y++) clear_line(scr[y], 0, COLS_MAX); }
      else for (int y = 0; y < rows; y++) clear_line(scr[y], 0, COLS_MAX);
      dirty = 1;
      break;
    }
    case 'K': {
      int m = csi_n ? csi_p[0] : 0;
      if (m == 0) clear_line(scr[cy], cx, COLS_MAX);
      else if (m == 1) clear_line(scr[cy], 0, cx + 1);
      else clear_line(scr[cy], 0, COLS_MAX);
      dirty = 1;
      break;
    }
    case 'L': if (cy >= top && cy <= bot) scroll_down(cy, bot, P(0, 1)); break;
    case 'M': if (cy >= top && cy <= bot) { int t0 = top; top = cy; scroll_up(cy, bot, P(0, 1)); top = t0; } break;
    case 'S': scroll_up(top, bot, P(0, 1)); break;
    case 'T': scroll_down(top, bot, P(0, 1)); break;
    case 'P': { int n = P(0, 1); memmove(&scr[cy][cx], &scr[cy][cx + n < cols ? cx + n : cols], sizeof(cell_t) * (cols - cx - n > 0 ? cols - cx - n : 0)); clear_line(scr[cy], cols - n, cols); dirty = 1; break; }
    case '@': { int n = P(0, 1); if (cx + n < cols) memmove(&scr[cy][cx + n], &scr[cy][cx], sizeof(cell_t) * (cols - cx - n)); clear_line(scr[cy], cx, cx + n); dirty = 1; break; }
    case 'X': clear_line(scr[cy], cx, cx + P(0, 1)); dirty = 1; break;
    case 'm': sgr(); break;
    case 'r': top = P(0, 1) - 1; bot = P(1, rows) - 1; if (top < 0 || bot >= rows || top >= bot) { top = 0; bot = rows - 1; } cx = cy = 0; break;
    case 's': scx = cx; scy = cy; break;
    case 'u': cx = scx; cy = scy; clampc(); break;
    case 'n': if (P(0, 0) == 6 && mfd >= 0) { char b[32]; int n = snprintf(b, sizeof b, "\033[%d;%dR", cy + 1, cx + 1); write(mfd, b, n); } break;
    case 'c': if (mfd >= 0) write(mfd, "\033[?6c", 5); break;
    case 'h': case 'l': {
      int on = f == 'h';
      if (csi_priv) for (int i = 0; i < csi_n; i++) {
        if (csi_p[i] == 25) cursor_on = on;
        if (csi_p[i] == 1049 || csi_p[i] == 47 || csi_p[i] == 1047) {
          if (on) { scx = cx; scy = cy; set_alt(1); } else { set_alt(0); cx = scx; cy = scy; }
        }
      }
      dirty = 1;
      break;
    }
  }
}

static void feed(const unsigned char *b, int n) {
  for (int i = 0; i < n; i++) {
    unsigned char c = b[i];
    if (st == 0) {
      if (utf_need) {
        if ((c & 0xC0) == 0x80) { utf_cp = utf_cp << 6 | (c & 0x3F); if (--utf_need == 0) put(utf_cp); continue; }
        utf_need = 0;
      }
      if (c == 27) { st = 1; continue; }
      if (c == '\r') { cx = 0; wrapnext = 0; continue; }
      if (c == '\n' || c == 11 || c == 12) { newline(); wrapnext = 0; continue; }
      if (c == 8) { if (cx > 0) cx--; wrapnext = 0; continue; }
      if (c == '\t') { cx = (cx / 8 + 1) * 8; if (cx >= cols) cx = cols - 1; continue; }
      if (c == 7 || c < 32) continue;
      if (c >= 0xF0) { utf_cp = c & 7; utf_need = 3; continue; }
      if (c >= 0xE0) { utf_cp = c & 15; utf_need = 2; continue; }
      if (c >= 0xC0) { utf_cp = c & 31; utf_need = 1; continue; }
      put(c);
    } else if (st == 1) { /* after ESC */
      st = 0;
      if (c == '[') { st = 2; csi_n = 0; csi_priv = 0; memset(csi_p, 0, sizeof csi_p); }
      else if (c == ']') st = 3;
      else if (c == '(' || c == ')') st = 4;
      else if (c == '7') { scx = cx; scy = cy; }
      else if (c == '8') { cx = scx; cy = scy; clampc(); }
      else if (c == 'M') { if (cy == top) scroll_down(top, bot, 1); else if (cy > 0) cy--; }
      else if (c == 'D') newline();
      else if (c == 'E') { cx = 0; newline(); }
      else if (c == 'c') { cfg = cbg = 256; cat_ = 0; cx = cy = 0; top = 0; bot = rows - 1; for (int y = 0; y < rows; y++) clear_line(scr[y], 0, COLS_MAX); }
    } else if (st == 2) { /* CSI */
      if (c == '?' || c == '>' || c == '=') csi_priv = 1;
      else if (c >= '0' && c <= '9') { if (!csi_n) csi_n = 1; csi_p[csi_n - 1] = csi_p[csi_n - 1] * 10 + (c - '0'); }
      else if (c == ';') { if (!csi_n) csi_n = 1; if (csi_n < 16) csi_n++; }
      else if (c >= 0x40 && c <= 0x7E) { csi(c); st = 0; }
    } else if (st == 3) { /* OSC: ESC ] ... BEL or ST */
      static char osc[80];
      static int on;
      if (c == 7 || c == 27) {
        osc[on] = 0;
        if ((osc[0] == '0' || osc[0] == '2') && osc[1] == ';') snprintf(title, sizeof title, "%s", osc + 2);
        on = 0;
        st = c == 27 ? 1 : 0;
      } else if (on < 79) osc[on++] = c;
    } else st = 0; /* charset designation: ignore */
  }
}

static void set_size(int r) {
  if (r > ROWS_MAX) r = ROWS_MAX;
  if (r < 4) r = 4;
  if (r == rows && mfd >= 0) return;
  /* shrinking: push top lines into scrollback so the cursor stays visible */
  while (r < rows && cy >= r) {
    push_sb(scr[0]);
    memmove(scr[0], scr[1], sizeof scr[0] * (ROWS_MAX - 1));
    clear_line(scr[ROWS_MAX - 1], 0, COLS_MAX);
    cy--;
  }
  rows = r;
  top = 0;
  bot = rows - 1;
  if (cy >= rows) cy = rows - 1;
  if (mfd >= 0) {
    struct winsize ws = {(unsigned short)rows, (unsigned short)cols, (unsigned short)(cols * cw), (unsigned short)(rows * lh)};
    ioctl(mfd, TIOCSWINSZ, &ws);
  }
  dirty = 1;
}

static void spawn(void) {
  mfd = open("/dev/ptmx", O_RDWR | O_NOCTTY);
  if (mfd < 0) return;
  grantpt(mfd);
  unlockpt(mfd);
  char *sname = ptsname(mfd);
  pid = fork();
  if (pid == 0) {
    setsid();
    int s = open(sname, O_RDWR);
    ioctl(s, TIOCSCTTY, 0);
    dup2(s, 0); dup2(s, 1); dup2(s, 2);
    if (s > 2) close(s);
    for (int fd = 3; fd < 256; fd++) close(fd);
    signal(SIGPIPE, SIG_DFL);
    setenv("TERM", "xterm-256color", 1);
    setenv("HOME", "/data/alm/home", 1);
    setenv("PATH", "/data/alm/bin:/system/bin:/system/xbin:/sbin", 1);
    setenv("LD_LIBRARY_PATH", "/system/lib", 1);
    setenv("ENV", "/data/alm/home/.ashrc", 1);
    setenv("HOSTNAME", "al-am-amine", 1);
    setenv("USER", "root", 1);
    setenv("LOGNAME", "root", 1);
    chdir("/data/alm/home");
    /* Kali (native root chroot) when installed and chosen in Settings */
    if (S.term_kali && access("/data/alm/kali.where", F_OK) == 0) {
      execl("/system/bin/sh", "sh", "/data/alm/bin/kali", (char *)0);
    }
    execl("/data/alm/bin/busybox", "-sh", (char *)0);
    execl("/system/bin/sh", "-sh", (char *)0);
    _exit(127);
  }
  in_kali = S.term_kali && access("/data/alm/kali.where", F_OK) == 0;
  fcntl(mfd, F_SETFL, O_NONBLOCK);
  ui_watch_fd(mfd, 1);
  struct winsize ws = {(unsigned short)rows, (unsigned short)cols, 0, 0};
  ioctl(mfd, TIOCSWINSZ, &ws);
}

static void write_rc(void) {
  char probe[64] = "";
  FILE *o = fopen("/data/alm/home/.ashrc", "r");
  if (o) { fgets(probe, sizeof probe, o); fclose(o); }
  if (!strncmp(probe, "# alm-rc 2", 10)) return; /* current version present (user may append below) */
  system("mkdir -p /data/alm/home");
  FILE *f = fopen("/data/alm/home/.ashrc", "w");
  if (!f) return;
  /* Kali-style two-line prompt in the AL-AM-AMINE colours */
  fputs("# alm-rc 2\n"
        "export PS1='\\[\\e[38;5;208m\\]\\342\\224\\214\\342\\224\\200\\342\\224\\200(\\[\\e[1;38;5;141m\\]root@al-am-amine\\[\\e[0;38;5;208m\\])-[\\[\\e[1;38;5;75m\\]\\w\\[\\e[0;38;5;208m\\]]\\n\\[\\e[38;5;208m\\]\\342\\224\\224\\342\\224\\200\\[\\e[1;38;5;141m\\]#\\[\\e[0m\\] '\n"
        "alias ls='ls --color=auto' ll='ls -la' la='ls -A' grep='grep --color=auto'\n"
        "alias ip='busybox ip' ..='cd ..'\n"
        "export HISTFILE=/data/alm/home/.ash_history HISTSIZE=2000\n",
        f);
  fclose(f);
}


/* open the terminal with CMD typed (run=1: and Enter pressed). Commands are
 * Kali commands: from the plain shell they go through the 'kali' launcher. */
/* 1 while a command (not just the idle shell) runs in the terminal: a scan or
 * an install must keep the phone awake after the screen turns off. Looks for
 * any process in the terminal's session that is not one of the shells. */
int term_busy(void) {
  if (pid <= 0) return 0;
  DIR *d = opendir("/proc");
  struct dirent *e;
  int busy = 0;
  while (d && !busy && (e = readdir(d))) {
    if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
    char p[64], b[512];
    snprintf(p, sizeof p, "/proc/%s/stat", e->d_name);
    FILE *f = fopen(p, "r");
    if (!f) continue;
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    char *l = strchr(b, '('), *r = strrchr(b, ')');
    if (!l || !r) continue;
    *r = 0;
    char st;
    int ppid, pgrp, sid;
    if (sscanf(r + 1, " %c %d %d %d", &st, &ppid, &pgrp, &sid) != 4 || sid != pid || atoi(e->d_name) == pid) continue;
    static const char *idle[] = {"sh", "-sh", "bash", "ash", "busybox", "chroot", "su", "login", 0};
    int shell = 0;
    for (int i = 0; idle[i]; i++) if (!strcmp(l + 1, idle[i])) shell = 1;
    if (!shell && st != 'Z') busy = 1;
  }
  if (d) closedir(d);
  return busy;
}

void term_run(const char *cmd, int run) {
  snprintf(pending, sizeof pending, "%s", cmd);
  pending_run = run;
  pending_set = 1;
  app_push(&APP_TERM);
}

static void term_enter(void) {
  if (!pal[15]) init_palette();
  U.kb_raw = 1;
  U.focus = ui_id("term", 0);
  U.kb_nev = 0;
  int fresh = pid <= 0;
  if (fresh) {
    cw = text_width(F_MONO, FPX, "M");
    lh = (int)(FPX * 1.32f);
    cols = (U.fb.w - 8) / cw;
    if (cols > COLS_MAX) cols = COLS_MAX;
    for (int y = 0; y < ROWS_MAX; y++) { clear_line(pri[y], 0, COLS_MAX); clear_line(alt[y], 0, COLS_MAX); }
    cx = cy = 0;
    rows = 24;
    top = 0;
    bot = rows - 1;
    write_rc();
    spawn();
    const char *motd = S.term_kali && access("/data/alm/kali.where", F_OK) == 0
        ? "\033[38;5;208m AL-AM-AMINE\033[0m \033[38;5;141m\xc2\xb7 Kali Linux\033[0m  \033[38;5;245mroot \xc2\xb7 apt \xc2\xb7 kali setup\033[0m\r\n"
        : "\033[38;5;208m AL-AM-AMINE\033[0m \033[38;5;141mterminal\033[0m  \033[38;5;245mkali \xc2\xb7 alpine\033[0m\r\n";
    feed((const unsigned char *)motd, strlen(motd));
  }
  if (pending_set) {
    char b[360];
    pending_set = 0;
    /* the pty buffers the line until the shell is ready to read it; an empty
     * command just means "be in Kali" */
    int n = !pending[0] ? (in_kali ? 0 : snprintf(b, sizeof b, "\025kali\r"))
                        : snprintf(b, sizeof b, "\025%s%s%s", in_kali ? "" : "kali ", pending, pending_run ? "\r" : "");
    /* a fresh shell would echo a line typed before it is ready: send it at its first prompt */
    if (n > 0 && fresh) { memcpy(sendq, b, n); sendq_n = n; }
    else if (mfd >= 0 && n > 0) write(mfd, b, n);
    view_back = 0;
    if (!pending_run) U.focus = ui_id("term", 0);
    else U.focus = 0;
    pending[0] = 0;
  }
}

static void term_leave(void) {
  U.kb_raw = 0;
  U.kb_nev = 0;
  U.focus = 0;
}

static void send(const char *s, int n) {
  if (mfd >= 0) write(mfd, s, n);
  view_back = 0;
}

/* extra keys above the on-screen keyboard */
static void extra_keys(int y) {
  static const char *lab[] = {"esc", "tab", "ctrl", "<", "^", "v", ">", "|", "/", "-", "~"};
  int n = 11, w = U.fb.w / n;
  rect(&U.fb, 0, y, U.fb.w, 48, rgb(14, 13, 22));
  for (int i = 0; i < n; i++) {
    rect_t r = {i * w, y, i == n - 1 ? U.fb.w - i * w : w, 48};
    unsigned id = ui_id("xk", i);
    int inside = ui_hit(r), clicked = 0;
    if (U.pressed && inside) U.active = id;
    int held = U.active == id && U.down;
    if (U.released && U.active == id) { clicked = inside; U.active = 0; }
    int on = held || (i == 2 && ctrl);
    rrect(&U.fb, r.x + 2, r.y + 5, r.w - 4, r.h - 10, 7, on ? (i == 2 ? C_ACC2 : rgb(60, 72, 94)) : rgb(28, 34, 45), 255);
    int tw = text_width(F_UI, 19, lab[i]);
    text(&U.fb, F_UI, 19, r.x + (r.w - tw) / 2, r.y + 13, lab[i], i == 2 && ctrl ? C_ACC : rgb(210, 206, 228), 255);
    if (!clicked) continue;
    static const char *seq[] = {"\033", "\t", 0, "\033[D", "\033[A", "\033[B", "\033[C", "|", "/", "-", "~"};
    if (i == 2) ctrl = !ctrl;
    else send(seq[i], strlen(seq[i]));
  }
}

/* box drawing + blocks are drawn as geometry: crisp, and the font lacks them */
static int box_glyph(uint32_t ch, int x, int y, uint32_t col) {
  int l = 0, r = 0, u = 0, d = 0;
  if (ch >= 0x2580 && ch <= 0x259F) {
    if (ch == 0x2588) rect(&U.fb, x, y, cw, lh, col);
    else if (ch == 0x2580) rect(&U.fb, x, y, cw, lh / 2, col);
    else if (ch == 0x2584) rect(&U.fb, x, y + lh / 2, cw, lh - lh / 2, col);
    else if (ch == 0x258C) rect(&U.fb, x, y, cw / 2, lh, col);
    else if (ch == 0x2590) rect(&U.fb, x + cw / 2, y, cw - cw / 2, lh, col);
    else if (ch >= 0x2591 && ch <= 0x2593) rect_a(&U.fb, x, y, cw, lh, col, (ch - 0x2590) * 64);
    else return 0;
    return 1;
  }
  if (ch < 0x2500 || ch > 0x257F) return 0;
  switch (ch) {
    case 0x2500: case 0x2501: case 0x2550: case 0x2574: case 0x2576: l = r = 1; break;
    case 0x2502: case 0x2503: case 0x2551: u = d = 1; break;
    case 0x250C: case 0x250F: case 0x2554: case 0x256D: r = d = 1; break;
    case 0x2510: case 0x2513: case 0x2557: case 0x256E: l = d = 1; break;
    case 0x2514: case 0x2517: case 0x255A: case 0x2570: r = u = 1; break;
    case 0x2518: case 0x251B: case 0x255D: case 0x256F: l = u = 1; break;
    case 0x251C: case 0x2523: case 0x2560: u = d = r = 1; break;
    case 0x2524: case 0x252B: case 0x2563: u = d = l = 1; break;
    case 0x252C: case 0x2533: case 0x2566: l = r = d = 1; break;
    case 0x2534: case 0x253B: case 0x2569: l = r = u = 1; break;
    case 0x253C: case 0x254B: case 0x256C: l = r = u = d = 1; break;
    default: return 0;
  }
  int mx = x + cw / 2, my = y + lh / 2;
  if (l) rect(&U.fb, x, my, mx - x + 1, 1, col);
  if (r) rect(&U.fb, mx, my, x + cw - mx, 1, col);
  if (u) rect(&U.fb, mx, y, 1, my - y + 1, col);
  if (d) rect(&U.fb, mx, my, 1, y + lh - my, col);
  return 1;
}

/* quick commands: long Kali command lines in one tap (small screen, small keyboard) */
static const struct { const char *title, *sub, *cmd; int run; } QC[] = {
    {"My addresses", "interfaces, IP, route", "ip -br addr; ip route\n", 1},
    {"Who is on my network", "nmap ping sweep of the local /24", "nmap -sn $(ip -4 route | awk '/src/{print $1; exit}')\n", 1},
    {"Scan a host", "top 100 ports + versions", "nmap -F -sV ", 0},
    {"Open ports here", "what this phone is listening on", "ss -tulpn\n", 1},
    {"Internet check", "ping + DNS + public IP", "ping -c 3 1.1.1.1; nslookup kali.org | tail -3; curl -s https://api.ipify.org; echo\n", 1},
    {"DNS lookup", "dig a domain", "dig +short ", 0},
    {"Whois", "domain or IP owner", "whois ", 0},
    {"HTTP headers", "what a web server says", "curl -sI ", 0},
    {"Crack a hash", "john: give it a hash file", "john ", 0},
    {"Capture packets", "tcpdump on wlan0 (Ctrl+C stops)", "tcpdump -i wlan0 -n -c 50\n", 1},
    {"System load", "htop (q quits)", "htop\n", 1},
    {"Disk space", "free space for tools", "df -h / /data 2>/dev/null\n", 1},
    {"Update Kali", "apt update + upgrade", "apt update && apt -y upgrade\n", 1},
    {"Add Kali tools", "lean tool set that fits the phone", "exit\n", 2},
};
static int qc_open;

static void quick_sheet(void) {
  int n = sizeof QC / sizeof QC[0];
  float a = ui_anim(ui_id("qc", 0), qc_open ? 1 : 0, 14);
  if (a < 0.01f) return;
  clip_reset(&U.fb);
  rect_a(&U.fb, 0, 40, U.fb.w, U.fb.h - 40, rgb(0, 0, 0), (int)(a * 150));
  int top = 96 + (int)((1 - ease_out(a)) * (U.fb.h - 96));
  rrect(&U.fb, 0, top, U.fb.w, U.fb.h - top + 20, 20, rgb(18, 22, 30), 255);
  hgrad3(&U.fb, 20, top, U.fb.w - 40, 1, C_ACC, C_PURP, C_BLUE, 200);
  text(&U.fb, F_UI, 24, 18, top + 14, "Quick commands", C_TEXT, 255);
  if (ui_button(ui_id("qc-x", 0), (rect_t){U.fb.w - 96, top + 6, 86, 42}, "Close", B_GHOST)) qc_open = 0;
  rect_t view = {0, top + 56, U.fb.w, U.fb.h - top - 56};
  clip(&U.fb, view.x, view.y, view.w, view.h);
  int off = ui_scroll(ui_id("qc-s", 0), view, n * 62 + 16);
  for (int i = 0; i < n; i++) {
    int y = view.y - off + i * 62;
    if (y > U.fb.h || y + 62 < view.y) continue;
    rect_t r = {10, y, U.fb.w - 20, 58};
    unsigned id = ui_id("qc-r", i);
    int clicked = 0;
    if (U.pressed && ui_hit(r) && !U.active && a > 0.95f) U.active = id;
    int held = U.active == id && U.down && ui_hit(r) && !U.moved;
    if (U.released && U.active == id) { clicked = ui_hit(r) && !U.moved; U.active = 0; }
    rrect(&U.fb, r.x, r.y, r.w, r.h, 12, held ? rgb(42, 52, 68) : rgb(28, 34, 45), 255);
    text(&U.fb, F_UI, 20, r.x + 14, r.y + 8, QC[i].title, C_TEXT, 255);
    text(&U.fb, F_UI, 16, r.x + 14, r.y + 33, QC[i].sub, C_MUTED, 255);
    text(&U.fb, F_MONO, 13, r.x + r.w - 26, r.y + 20, QC[i].run == 1 ? ">" : "_", QC[i].run == 1 ? C_ACC : C_MUTED, 255);
    if (clicked) {
      qc_open = 0;
      if (QC[i].run == 2) { const char *c = "kali setup\n"; send(c, strlen(c)); }
      else {
        /* expand the "\n" written in the table into a real Enter */
        char b[300];
        snprintf(b, sizeof b, "%s", QC[i].cmd);
        int L = strlen(b);
        if (L && b[L - 1] == '\n') b[L - 1] = '\r'; /* Enter */
        send("\025", 1); /* clear whatever is half typed (Ctrl+U) */
        send(b, L);
        if (!QC[i].run) U.focus = ui_id("term", 0); /* needs an argument: keyboard up */
      }
    }
  }
  clip_reset(&U.fb);
  U.animating = U.animating || (a > 0.01f && a < 0.99f);
}

static int term_back(void) {
  if (!qc_open) return 0;
  qc_open = 0;
  return 1;
}

static void term_draw(void) {
  /* while the quick sheet is up, the terminal underneath takes no touches */
  int sp = U.pressed, sr = U.released, sd = U.down;
  if (qc_open) U.pressed = U.released = U.down = 0;
  /* the header follows the interface language like every other app (back and
   * title at the reading start); only the terminal itself stays left-to-right */
  ui_rtl(ui_lang == LANG_AR);
  rect(&U.fb, 0, 40, U.fb.w, 44, rgb(7, 9, 13));
  if (ui_button(ui_id("t-back", 0), (rect_t){2, 42, 50, 42}, "\xe2\x80\xb9", B_GHOST)) { app_pop(); return; }
  char tt[48];
  snprintf(tt, sizeof tt, "%s", title);
  while (text_width(F_UI, 20, tt) > U.fb.w - 54 - 186 && strlen(tt) > 4) { tt[strlen(tt) - 4] = 0; strcat(tt, "..."); }
  text(&U.fb, F_UI, 20, 54, 53, tt, C_TEXT, 255);
  int kbon = U.focus == ui_id("term", 0);
  if (ui_button(ui_id("t-qc", 0), (rect_t){U.fb.w - 182, 44, 86, 38}, "Tools", B_NORMAL)) { qc_open = 1; U.focus = 0; }
  if (ui_button(ui_id("t-kb", kbon), (rect_t){U.fb.w - 92, 44, 86, 38}, kbon ? "Hide" : "Type", B_GHOST))
    U.focus = kbon ? 0 : ui_id("term", 0);
  hgrad3(&U.fb, 0, 83, U.fb.w, 1, C_ACC, C_PURP, C_BLUE, 200);
  ui_rtl(0); /* the terminal body: English, left-to-right */

  /* keys typed on the on-screen keyboard */
  if (U.kb_nev) {
    for (int i = 0; i < U.kb_nev; i++) {
      char c = U.kb_ev[i];
      if (ctrl && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ' || c == '[' || c == '\\')) {
        c = c == ' ' ? 0 : c == '[' ? 27 : c == '\\' ? 28 : (c & 31);
        ctrl = 0;
      }
      send(&c, 1);
    }
    U.kb_nev = 0;
    /* give the shell a moment to echo, so the letter shows in this very frame */
    if (mfd >= 0) {
      struct pollfd pf = {mfd, POLLIN, 0};
      poll(&pf, 1, 6);
    }
  }

  /* pump the pty */
  if (mfd >= 0) {
    unsigned char buf[4096];
    int got, total = 0;
    while (total < 64 * 1024 && (got = read(mfd, buf, sizeof buf)) > 0) { feed(buf, got); total += got; }
    if (total && sendq_n) { write(mfd, sendq, sendq_n); sendq_n = 0; } /* the shell has spoken: it is ready */
    if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) { /* shell exited: respawn */
      ui_watch_fd(mfd, 0);
      close(mfd);
      mfd = -1;
      waitpid(pid, 0, WNOHANG);
      pid = -1;
      const char *m = "\r\n\033[38;5;208m[session ended - restarting]\033[0m\r\n";
      feed((const unsigned char *)m, strlen(m));
      spawn();
    }
    if (total) view_back = 0;
  }
  /* lay out for the keyboard's final height: resizing the pty on every frame of
   * the slide made the shell redraw (letters vanishing and coming back) */
  int area_top = 86, kbh = ui_kb_target(), xk = kbh > 0 ? 48 : 0;
  int area_h = U.fb.h - area_top - kbh - xk;
  set_size(area_h / lh);
  rect_t view = {0, area_top, U.fb.w, area_h};

  /* volume keys page through the output (the screen is small) */
  if (U.key == K_VOLUP || U.key == K_VOLDN) {
    view_back += U.key == K_VOLUP ? rows / 2 : -rows / 2;
    if (view_back < 0) view_back = 0;
    if (view_back > sb_n) view_back = sb_n;
    U.key = K_NONE;
  }
  /* tap on the text area raises the keyboard */
  if (U.released && ui_hit(view) && !U.moved && U.focus != ui_id("term", 0)) U.focus = ui_id("term", 0);
  /* drag to read scrollback */
  static int drag0, back0;
  if (U.pressed && ui_hit(view)) { drag0 = U.py; back0 = view_back; }
  if (U.down && U.moved && ui_hit(view) && !U.active) {
    view_back = back0 + (U.py - drag0) / lh;
    if (view_back < 0) view_back = 0;
    if (view_back > sb_n) view_back = sb_n;
  }

  rect(&U.fb, 0, area_top, U.fb.w, area_h, rgb(6, 6, 10));
  clip(&U.fb, 0, area_top, U.fb.w, area_h);
  int y0 = area_top + 2 + (area_h - rows * lh) / 2 * 0;
  for (int r = 0; r < rows; r++) {
    int src = r - view_back; /* <0 : from scrollback */
    cell_t *line;
    if (src >= 0) line = scr[src];
    else {
      int k = -src;
      if (k > sb_n) continue;
      line = sb[(sb_head - k + SB_LINES) % SB_LINES];
    }
    int y = y0 + r * lh;
    /* backgrounds in runs */
    for (int x = 0; x < cols; x++) {
      cell_t c = line[x];
      int rev = c.at & A_REV;
      uint16_t bgi = rev ? (c.fg == 256 ? 7 : c.fg) : c.bg;
      if (bgi != 256) rect(&U.fb, 4 + x * cw, y, cw, lh, pal[bgi]);
    }
    for (int x = 0; x < cols; x++) {
      cell_t c = line[x];
      if (c.ch == ' ' || !c.ch) continue;
      int rev = c.at & A_REV;
      uint16_t fgi = rev ? (c.bg == 256 ? 0 : c.bg) : c.fg;
      uint32_t col = fgi == 256 ? C_TEXT : pal[(c.at & A_BOLD) && fgi < 8 ? fgi + 8 : fgi];
      if (c.ch == 0x327F) c.ch = '@';             /* Kali prompt sign, missing from the font */
      else if (c.ch > 0xFFFF) c.ch = '*';          /* emoji etc. */
      if (box_glyph(c.ch, 4 + x * cw, y, col)) continue;
      char u[5];
      int n = 0;
      uint32_t ch = c.ch;
      if (ch < 0x80) u[n++] = ch;
      else if (ch < 0x800) { u[n++] = 0xC0 | ch >> 6; u[n++] = 0x80 | (ch & 63); }
      else { u[n++] = 0xE0 | ch >> 12; u[n++] = 0x80 | (ch >> 6 & 63); u[n++] = 0x80 | (ch & 63); }
      u[n] = 0;
      text(&U.fb, F_MONO, FPX, 4 + x * cw, y + 1, u, col, 255);
      if (c.at & A_UL) rect(&U.fb, 4 + x * cw, y + lh - 2, cw, 1, col);
    }
  }
  /* block cursor with a soft blink */
  if (cursor_on && !view_back) {
    int ph = U.t % 1060; /* blink with a timer, not a 60 fps redraw */
    rect_a(&U.fb, 4 + cx * cw, y0 + cy * lh, cw, lh, C_ACC, ph < 530 ? 220 : 70);
    ui_wake(ph < 530 ? 530 - ph : 1060 - ph);
  }
  if (view_back) {
    char m[32];
    snprintf(m, sizeof m, "scrollback -%d", view_back);
    int w = text_width(F_UI, 16, m) + 16;
    rrect(&U.fb, U.fb.w - w - 8, area_top + 6, w, 24, 12, C_PURP2, 230);
    text(&U.fb, F_UI, 16, U.fb.w - w, area_top + 10, m, C_TEXT, 255);
  }
  clip_reset(&U.fb);
  if (xk) extra_keys(U.fb.h - kbh - 48);
  U.pressed = sp; U.released = sr; U.down = sd;
  quick_sheet();
  dirty = 0;
}

const app_t APP_TERM = {"Terminal", "root shell · tools", 0, term_draw, term_enter, term_leave, term_back, 0};
