/* Dev probe: list device-mapper targets the kernel offers (is dm-crypt there?). */
#include <fcntl.h>
#include <linux/dm-ioctl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
int main(void) {
  int fd = open("/dev/device-mapper", O_RDWR);
  if (fd < 0) { perror("device-mapper"); return 1; }
  static char buf[16384];
  struct dm_ioctl *io = (struct dm_ioctl *)buf;
  memset(buf, 0, sizeof buf);
  io->version[0] = DM_VERSION_MAJOR; io->version[1] = 0; io->version[2] = 0;
  io->data_size = sizeof buf; io->data_start = sizeof *io;
  if (ioctl(fd, DM_LIST_VERSIONS, io) < 0) { perror("DM_LIST_VERSIONS"); return 1; }
  printf("dm %u.%u.%u\n", io->version[0], io->version[1], io->version[2]);
  struct dm_target_versions *t = (struct dm_target_versions *)(buf + io->data_start);
  for (;;) {
    printf("target %s %u.%u.%u\n", t->name, t->version[0], t->version[1], t->version[2]);
    if (!t->next) break;
    t = (struct dm_target_versions *)((char *)t + t->next);
  }
  return 0;
}
