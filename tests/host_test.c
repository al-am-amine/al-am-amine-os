/* Host unit tests (run on the build machine, no phone): `make check`.
 *   vault : round trip, wrong password, tamper detection, throttle file
 *   dsp   : exact gain, balance, transparent flat EQ, limiter ceiling */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/audio/dsp.h"
#include "../src/power.h"
#include "../src/audio/net.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include "../src/vault.h"

static int fails;
#define CHECK(c, msg)                                                                                                  \
  do {                                                                                                                 \
    if (c) printf("ok    %s\n", msg);                                                                                  \
    else { printf("FAIL  %s\n", msg); fails++; }                                                                       \
  } while (0)

static void test_vault(void) {
  char path[] = "/tmp/alm-vault-test.XXXXXX";
  int fd = mkstemp(path);
  close(fd);
  unlink(path);
  vault_init(path);
  CHECK(!vault_exists(), "vault: starts empty");
  CHECK(vault_create("correct horse battery staple") == 0, "vault: create");
  ventry_t *e = vault_add();
  snprintf(e->title, sizeof e->title, "example.org");
  snprintf(e->user, sizeof e->user, "alice");
  snprintf(e->pass, sizeof e->pass, "s3cr3t-Ü-密码");
  CHECK(vault_save() == 0, "vault: save");
  vault_lock();
  CHECK(V.n == 0 && !V.unlocked, "vault: lock wipes memory");

  CHECK(vault_unlock("wrong") == -1, "vault: wrong password rejected");
  CHECK(vault_unlock("correct horse battery staple") == 0, "vault: right password opens");
  CHECK(V.n == 1 && !strcmp(V.e[0].pass, "s3cr3t-Ü-密码") && !strcmp(V.e[0].user, "alice"), "vault: entry intact (UTF-8)");
  vault_lock();

  /* flip one ciphertext bit: Poly1305 must refuse it */
  FILE *f = fopen(path, "r+b");
  fseek(f, -5, SEEK_END);
  int c = fgetc(f);
  fseek(f, -5, SEEK_END);
  fputc(c ^ 1, f);
  fclose(f);
  CHECK(vault_unlock("correct horse battery staple") == -1, "vault: tampered file refused");

  char fail[160];
  snprintf(fail, sizeof fail, "%s.fail", path);
  CHECK(access(fail, F_OK) == 0, "vault: failed attempts are recorded");
  unlink(path);
  unlink(fail);
}

static double run_tone(const dsp_params_t *p, double amp, float peak[2]) {
  static float in[48000 * 2];
  static int16_t out[48000 * 2];
  for (int i = 0; i < 48000; i++) in[i * 2] = in[i * 2 + 1] = (float)(amp * sin(2 * M_PI * 1000 * i / 48000.0));
  dsp_set(p, 48000);
  for (int k = 0; k < 48000; k += 960) dsp_run(in + k * 2, out + k * 2, 960, peak); /* settle glides */
  dsp_run(in, out, 960, peak);
  return 0;
}

static void test_dsp(void) {
  dsp_params_t p;
  float pk[2];
  memset(&p, 0, sizeof p);

  p.volume_db = -20;
  run_tone(&p, 0.5, pk);
  CHECK(fabsf(pk[0] - 0.05f) < 0.0006f && fabsf(pk[1] - 0.05f) < 0.0006f, "dsp: -20 dB is exactly x0.1");

  p.volume_db = 0;
  run_tone(&p, 0.5, pk);
  CHECK(fabsf(pk[0] - 0.5f) < 0.002f, "dsp: flat chain is transparent");

  p.balance = -1;
  run_tone(&p, 0.5, pk);
  CHECK(pk[1] < 1e-4f && pk[0] > 0.49f, "dsp: balance hard left mutes right");
  p.balance = 0;

  p.preamp_db = 12;
  for (int i = 0; i < EQ_BANDS; i++) p.eq[i] = 12;
  run_tone(&p, 0.9, pk);
  CHECK(pk[0] <= 0.9661f && pk[0] > 0.9f, "dsp: limiter holds -0.3 dBFS with +24 dB of boost");

  memset(&p, 0, sizeof p);
  p.muted = 1;
  run_tone(&p, 0.9, pk);
  CHECK(pk[0] < 1e-4f, "dsp: mute is silent");
}

static void test_power(void) {
  int used, slept;
  uint64_t ms;
  pw_battery(100, 1);
  CHECK(!pw_discharge(100, &used, &ms, &slept), "power: no discharge count on a charger");
  pw_battery(80, 0);
  usleep(200000);
  pw_battery(79, 0); /* later readings never move the start */
  CHECK(pw_discharge(77, &used, &ms, &slept) && used == 3, "power: charge used since unplugging");
  CHECK(ms >= 190 && ms < 2000 && slept >= 0 && slept <= 100, "power: discharge time and sleep share");
  pw_battery(77, 1);
  CHECK(!pw_discharge(77, &used, &ms, &slept), "power: plugging in ends the count");
  int d = pw_deep_pct();
  CHECK(d >= 0 && d <= 100, "power: deep sleep share is a percentage");
}

static volatile int net_frames, net_rate;
static void net_sink(const float *pcm, int frames, int rate) {
  (void)pcm;
  net_frames += frames;
  net_rate = rate;
}
static void *net_thread(void *a) { (void)a; net_run(net_sink); return 0; }

static void scream_send(void) { /* one 16-bit stereo 48 kHz packet of silence to the receiver */
  uint8_t pkt[5 + 4 * 64] = {1, 16, 2, 3, 0};
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(4010);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  sendto(s, pkt, sizeof pkt, 0, (struct sockaddr *)&a, sizeof a);
  close(s);
}

static void test_net_audio(void) {
  pthread_t t;
  pthread_create(&t, 0, net_thread, 0);
  pthread_detach(t);
  usleep(100000);
  scream_send(); /* off: nobody listens */
  usleep(100000);
  CHECK(net_frames == 0, "wifi audio: nothing is heard while off");
  net_enable(1); /* must wake the receiver at once: it no longer polls */
  usleep(200000);
  scream_send();
  usleep(200000);
  CHECK(net_frames == 64 && net_rate == 48000, "wifi audio: a packet is heard once on");
  net_enable(0);
  usleep(200000);
  scream_send();
  usleep(200000);
  CHECK(net_frames == 64, "wifi audio: off again closes the socket");
  net_enable(1);
  usleep(200000);
  scream_send();
  usleep(200000);
  CHECK(net_frames == 128, "wifi audio: and on again listens");
  net_enable(0);
}

int main(void) {
  test_vault();
  test_dsp();
  test_power();
  test_net_audio();
  printf(fails ? "\n%d FAILED\n" : "\nall tests passed\n", fails);
  return fails != 0;
}
