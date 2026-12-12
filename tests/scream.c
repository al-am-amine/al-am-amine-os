/* Dev test: send a Scream-format tone (24-bit 48 kHz) to 127.0.0.1:4010. */
#include <arpa/inet.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
int main(int c, char **v) {
  double secs = c > 1 ? atof(v[1]) : 5, amp = c > 2 ? atof(v[2]) : 0.5;
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(4010); a.sin_addr.s_addr = htonl(0x7f000001);
  unsigned char p[5 + 1152] = {1, 24, 2, 3, 0};
  struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
  for (long n = 0; n < 48000 * secs; n += 192) {
    for (int i = 0; i < 192; i++) {
      int l = (int)(amp * sin(2 * M_PI * 1000 * (n + i) / 48000.0) * 8388607), r = (int)(amp * sin(2 * M_PI * 440 * (n + i) / 48000.0) * 8388607);
      memcpy(p + 5 + i * 6, &l, 3); memcpy(p + 8 + i * 6, &r, 3);
    }
    sendto(s, p, sizeof p, 0, (void *)&a, sizeof a);
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    double ahead = (n + 192) / 48000.0 - ((t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9);
    if (ahead > 0.02) usleep((useconds_t)((ahead - 0.015) * 1e6));
  }
  return 0;
}
