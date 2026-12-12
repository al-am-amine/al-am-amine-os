/* System → Self-test: runs /data/alm/bin/alm-selftest on a worker thread and
 * shows its PASS/WARN/FAIL lines. The UI never waits for it. */
#include "apps.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define NL 72
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static struct { char kind, text[72]; } L[NL]; /* kind: P W F (result) S (section) */
static int nl, busy, done, np, nw, nf;
static uint64_t ran_at;

/* drop ANSI colour codes */
static void plain(char *s) {
  char *w = s;
  for (char *r = s; *r; r++) {
    if (*r == 27) { while (*r && *r != 'm') r++; if (!*r) break; continue; }
    if (*r == '\n' || *r == '\r') continue;
    *w++ = *r;
  }
  *w = 0;
}

static void *run(void *arg) {
  (void)arg;
  FILE *p = popen("sh /data/alm/bin/alm-selftest 2>&1", "r");
  char line[256];
  int n = 0, a = 0, b = 0, c = 0;
  typeof(L[0]) tmp[NL];
  while (p && fgets(line, sizeof line, p)) {
    plain(line);
    char *s = line;
    while (*s == ' ') s++;
    if (!*s) continue;
    char k = 'S';
    if (!strncmp(s, "PASS", 4)) { k = 'P'; a++; s += 4; }
    else if (!strncmp(s, "WARN", 4)) { k = 'W'; b++; s += 4; }
    else if (!strncmp(s, "FAIL", 4)) { k = 'F'; c++; s += 4; }
    else if (strstr(s, "passed,")) continue; /* summary: we count ourselves */
    while (*s == ' ') s++;
    if (n < NL) { tmp[n].kind = k; snprintf(tmp[n].text, sizeof tmp[n].text, "%s", s); n++; }
  }
  if (p) pclose(p);
  pthread_mutex_lock(&m);
  memcpy(L, tmp, sizeof(tmp[0]) * n);
  nl = n; np = a; nw = b; nf = c;
  busy = 0; done = 1;
  pthread_mutex_unlock(&m);
  return 0;
}

static void start(void) {
  pthread_t t;
  busy = 1;
  if (pthread_create(&t, 0, run, 0) == 0) pthread_detach(t);
  else busy = 0;
  ran_at = U.t;
}

/* draws the section at *y (inside a scrolling page); returns nothing, moves *y */
void selftest_section(int *y) {
  int W = U.fb.w;
  pthread_mutex_lock(&m);
  int b = busy, d = done, n = nl, a = np, w = nw, f = nf;
  pthread_mutex_unlock(&m);

  text(&U.fb, F_UI, 15, 22, *y, "SELF-TEST", C_ACC, 255);
  *y += 26;
  rrect_vg(&U.fb, 14, *y, W - 28, 76, 14, C_CARD2, C_CARD, 255);
  char s[80];
  if (b) snprintf(s, sizeof s, "Checking every part of the system...");
  else if (d) snprintf(s, sizeof s, "%d passed  ·  %d warnings  ·  %d failed", a, w, f);
  else snprintf(s, sizeof s, "Services, security, radios, audio, Kali");
  text(&U.fb, F_UI, 17, 30, *y + 12, d || b ? (f ? "Problems found" : w ? "Working, with notes" : b ? "Running" : "All good")
                                            : "Check the whole system",
       !d || b ? C_TEXT : f ? C_BAD : w ? C_WARN : C_GOOD, 255);
  text(&U.fb, F_UI, 15, 30, *y + 44, s, C_MUTED, 255);
  if (b) {
    for (int i = 0; i < 3; i++) disc_aa(&U.fb, W - 80 + i * 16, *y + 38, 4, C_ACC, (int)(U.t / 160 + i) % 3 == 0 ? 255 : 90);
    ui_wake(160);
  } else if (ui_button(ui_id("st-run", 0), (rect_t){W - 112, *y + 16, 84, 44}, d ? "Again" : "Run", B_ACCENT)) start();
  *y += 88;
  if (!d || b) return;

  for (int i = 0; i < n; i++) {
    pthread_mutex_lock(&m);
    char k = L[i].kind, t[72];
    memcpy(t, L[i].text, sizeof t);
    pthread_mutex_unlock(&m);
    if (k == 'S') {
      text(&U.fb, F_UI, 15, 26, *y + 6, t, C_PURP, 255);
      *y += 30;
      continue;
    }
    uint32_t c = k == 'P' ? C_GOOD : k == 'W' ? C_WARN : C_BAD;
    disc_aa(&U.fb, 32, *y + 11, 4.5f, c, 255);
    int h = ui_wrap(46, *y, W - 66, t, 16, k == 'P' ? C_MUTED : C_TEXT, F_UI);
    *y += (h > 22 ? h : 22) + 6;
  }
  *y += 8;
}
