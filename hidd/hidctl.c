/* hidctl "<command line>" : talk to pocket-hidd over @pocket-hid */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: hidctl 'STATUS'\n"); return 2; }
  int s = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un a = {0};
  a.sun_family = AF_UNIX;
  const char *n = "pocket-hid";
  memcpy(a.sun_path + 1, n, strlen(n));
  if (connect(s, (struct sockaddr *)&a, offsetof(struct sockaddr_un, sun_path) + 1 + strlen(n)) < 0) { perror("connect"); return 1; }
  char line[4096];
  if (argc > 2 && !strcmp(argv[1], "TYPE")) {           /* hidctl TYPE "text" -> hex encode */
    int k = snprintf(line, sizeof line, "TYPE ");
    for (const unsigned char *p = (const unsigned char *)argv[2]; *p && k < (int)sizeof line - 4; p++) k += sprintf(line + k, "%02x", *p);
    line[k++] = '\n'; line[k] = 0;
  } else snprintf(line, sizeof line, "%s\n", argv[1]);
  write(s, line, strlen(line));
  char r[256]; int m = read(s, r, sizeof r - 1);
  if (m > 0) { r[m] = 0; fputs(r, stdout); }
  return 0;
}
