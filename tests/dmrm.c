/* Dev tool: remove the almsd device-mapper volume (after a test card). */
#include <fcntl.h>
#include <linux/dm-ioctl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
int main(void) {
  struct dm_ioctl io;
  memset(&io, 0, sizeof io);
  io.version[0] = DM_VERSION_MAJOR;
  io.data_size = sizeof io;
  io.data_start = sizeof io;
  strcpy(io.name, "almsd");
  int fd = open("/dev/device-mapper", O_RDWR);
  if (fd < 0 || ioctl(fd, DM_DEV_REMOVE, &io)) { perror("remove"); return 1; }
  puts("removed");
  return 0;
}
