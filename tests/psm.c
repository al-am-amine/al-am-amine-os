/* Dev probe: can we bind L2CAP PSM N (is bluetoothd holding it)? */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>
struct sockaddr_l2 { uint16_t family, psm; uint8_t b[6]; uint16_t cid; } __attribute__((packed));
int main(int c, char **v) {
  int s = socket(31, SOCK_SEQPACKET, 0);
  struct sockaddr_l2 a; memset(&a, 0, sizeof a); a.family = 31; a.psm = atoi(v[1]);
  printf("psm %d: %s\n", a.psm, bind(s, (void *)&a, sizeof a) ? strerror(errno) : "free");
  return 0;
}
