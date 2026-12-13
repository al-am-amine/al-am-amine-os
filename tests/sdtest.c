/* SD card encryption on a loop device standing in for the card (run as root on the phone):
 *   sdtest /dev/block/loopN
 * prepares the "card", writes a file, re-seals the key under a new code, pulls the card,
 * destroys the primary header, and checks that the new code still opens it (from the copy)
 * while the old and a wrong code do not. Uses the phone's own /data/alm/sd.key, read only. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>

#include "../src/sd.h"

static int fails;
#define CHECK(c, what) do { int ok_ = (c); printf("%s %s\n", ok_ ? "ok   " : "FAIL ", what); fails += !ok_; } while (0)

static int wait_state(int want, int secs) {
  for (int i = 0; i < secs * 10; i++) {
    if (sd_state() == want) return 1;
    usleep(100000);
  }
  printf("      state %d: %s\n", sd_state(), sd_message());
  return 0;
}

static void read_salt(const char *dev, off_t off, unsigned char out[16]) {
  int f = open(dev, O_RDONLY);
  memset(out, 0, 16);
  if (f >= 0) { pread(f, out, 16, off + 16); close(f); }
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: sdtest /dev/block/loopN\n"); return 2; }
  const char *dev = argv[1];
  if (access("/data/alm/sd.key", R_OK)) { fprintf(stderr, "no device key\n"); return 2; }
  setenv("ALM_SD_DEV", dev, 1);
  sd_init();
  CHECK(wait_state(SD_BLANK, 10), "blank card seen");

  sd_prepare_arm(1);
  sd_on_unlock("0:111111");
  CHECK(wait_state(SD_READY, 180), "prepared, encrypted and mounted");
  FILE *f = fopen("/sdcard/home/t.txt", "w");
  CHECK(f && fputs("AL-AM-AMINE sd test\n", f) >= 0 && fclose(f) == 0, "file written on the card");
  sync();

  unsigned char a0[16], a1[16], b0[16], b1[16];
  read_salt(dev, 0, a0);
  read_salt(dev, 4096, a1);
  CHECK(!memcmp(a0, a1, 16), "header and copy are the same");
  sd_on_new_code("0:222222");
  for (int i = 0; i < 100; i++) { /* the re-seal draws a new salt into both copies */
    read_salt(dev, 0, b0);
    if (memcmp(a0, b0, 16)) break;
    usleep(100000);
  }
  sleep(1);
  read_salt(dev, 0, b0);
  read_salt(dev, 4096, b1);
  CHECK(memcmp(a0, b0, 16) && !memcmp(b0, b1, 16), "re-sealed: both copies under the new code");

  setenv("ALM_SD_DEV", "/dev/block/none", 1); /* pull the card */
  CHECK(wait_state(SD_NONE, 10), "card pulled: unmounted");
  int z = open(dev, O_WRONLY); /* destroy the primary header */
  char zero[4096] = {0};
  CHECK(z >= 0 && pwrite(z, zero, sizeof zero, 0) == sizeof zero && fsync(z) == 0, "primary header destroyed");
  if (z >= 0) close(z);
  setenv("ALM_SD_DEV", dev, 1); /* put it back */
  CHECK(wait_state(SD_LOCKED, 10), "card back: found by its copy, locked");

  sd_on_unlock("0:999999");
  sleep(4);
  CHECK(sd_state() == SD_LOCKED, "a wrong code does not open it");
  sd_on_unlock("0:111111");
  sleep(4);
  CHECK(sd_state() == SD_LOCKED, "the old code does not open it");
  sd_on_unlock("0:222222");
  CHECK(wait_state(SD_READY, 60), "the new code opens it from the copy");
  char line[64] = "";
  f = fopen("/sdcard/home/t.txt", "r");
  if (f) { fgets(line, sizeof line, f); fclose(f); }
  CHECK(!strcmp(line, "AL-AM-AMINE sd test\n"), "the file is intact");

  setenv("ALM_SD_DEV", "/dev/block/none", 1);
  wait_state(SD_NONE, 10);
  printf(fails ? "\n%d FAILED\n" : "\nall sd tests passed\n", fails);
  return fails != 0;
}
