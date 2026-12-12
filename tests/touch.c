/* Dev tool: a realistic finger on the touch panel (event2, MT protocol B).
 *   touch drag X1 Y1 X2 Y2 MS [HOLD_MS]   move at 60 Hz over MS, hold, lift
 *   touch fling X1 Y1 X2 Y2 MS            same, lift without holding
 *   touch path MS_PER_SEG HOLD_MS X1 Y1 X2 Y2 ...   one stroke through every point
 * Used to measure scrolling frame by frame (run alm-shell with ALM_TRACE=1). */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static int fd;
static void ev(int t, int c, int v) {
  struct input_event e;
  memset(&e, 0, sizeof e);
  gettimeofday(&e.time, 0);
  e.type = t; e.code = c; e.value = v;
  if (write(fd, &e, sizeof e) != sizeof e) perror("write");
}
static void at(int x, int y) { ev(EV_ABS, ABS_MT_POSITION_X, x); ev(EV_ABS, ABS_MT_POSITION_Y, y); ev(EV_SYN, SYN_REPORT, 0); }
static long ms_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000; }

static void seg(int x1, int y1, int x2, int y2, int ms) {
  long t0 = ms_now();
  for (;;) {
    usleep(16667);
    long t = ms_now() - t0;
    float f = ms > 0 && t < ms ? (float)t / ms : 1;
    at(x1 + (int)((x2 - x1) * f), y1 + (int)((y2 - y1) * f));
    if (f >= 1) break;
  }
}

int main(int argc, char **argv) {
  if (argc >= 7 && !strcmp(argv[1], "path")) {
    int ms = atoi(argv[2]), hold = atoi(argv[3]), n = (argc - 4) / 2;
    fd = open("/dev/input/event2", O_WRONLY);
    if (fd < 0) { perror("event2"); return 1; }
    ev(EV_ABS, ABS_MT_SLOT, 0);
    ev(EV_ABS, ABS_MT_TRACKING_ID, 9);
    ev(EV_ABS, ABS_MT_TOUCH_MAJOR, 10);
    at(atoi(argv[4]), atoi(argv[5]));
    for (int i = 1; i < n; i++) seg(atoi(argv[2 + 2 * i]), atoi(argv[3 + 2 * i]), atoi(argv[4 + 2 * i]), atoi(argv[5 + 2 * i]), ms);
    if (hold > 0) usleep(hold * 1000);
    ev(EV_ABS, ABS_MT_TRACKING_ID, -1);
    ev(EV_SYN, SYN_REPORT, 0);
    close(fd);
    return 0;
  }
  if (argc < 7) { fprintf(stderr, "usage: touch drag|fling x1 y1 x2 y2 ms [hold]\n"); return 2; }
  int x1 = atoi(argv[2]), y1 = atoi(argv[3]), x2 = atoi(argv[4]), y2 = atoi(argv[5]), ms = atoi(argv[6]);
  int hold = argc > 7 ? atoi(argv[7]) : (strcmp(argv[1], "drag") ? 0 : 300);
  fd = open("/dev/input/event2", O_WRONLY);
  if (fd < 0) { perror("event2"); return 1; }
  ev(EV_ABS, ABS_MT_SLOT, 0);
  ev(EV_ABS, ABS_MT_TRACKING_ID, 9);
  ev(EV_ABS, ABS_MT_TOUCH_MAJOR, 10);
  at(x1, y1);
  long t0 = ms_now();
  for (;;) {
    usleep(16667);
    long t = ms_now() - t0;
    float f = ms > 0 && t < ms ? (float)t / ms : 1;
    at(x1 + (int)((x2 - x1) * f), y1 + (int)((y2 - y1) * f));
    if (f >= 1) break;
  }
  if (hold > 0) usleep(hold * 1000);
  ev(EV_ABS, ABS_MT_TRACKING_ID, -1);
  ev(EV_SYN, SYN_REPORT, 0);
  close(fd);
  return 0;
}
