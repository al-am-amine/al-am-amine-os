/* Dev test: press and release one key in a single process (no sendevent storm). */
#include <fcntl.h>
#include <linux/input.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static void ev(int fd, int t, int c, int v) { struct input_event e; memset(&e, 0, sizeof e); e.type = t; e.code = c; e.value = v; write(fd, &e, sizeof e); }
int main(int c, char **v) {
  if (c < 3) return 2;
  int fd = open(v[1], O_WRONLY);
  int code = atoi(v[2]);
  ev(fd, EV_KEY, code, 1); ev(fd, EV_SYN, 0, 0);
  usleep(60000);
  ev(fd, EV_KEY, code, 0); ev(fd, EV_SYN, 0, 0);
  return 0;
}
