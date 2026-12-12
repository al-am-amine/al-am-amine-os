/* Dev test: decode sbc_test.sbc with our decoder, compare with the reference. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../src/audio/sbc.h"
int main(void) {
  FILE *f = fopen("/data/local/tmp/sbc_test.sbc", "rb");
  static uint8_t buf[1 << 22];
  int n = fread(buf, 1, sizeof buf, f);
  fclose(f);
  FILE *r = fopen("/data/local/tmp/sbc_ref.raw", "rb");
  static int16_t ref[1 << 21];
  int nr = fread(ref, 2, sizeof ref / 2, r) / 2;
  fclose(r);
  sbc_t s;
  sbc_reset(&s);
  static float out[1 << 21];
  int pos = 0, tot = 0;
  while (pos < n) {
    int fr;
    int used = sbc_decode(&s, buf + pos, n - pos, out + tot * 2, &fr);
    if (used <= 0) break;
    pos += used;
    tot += fr;
  }
  double es = 0, ee = 0, maxe = 0;
  int cnt = tot < nr ? tot : nr;
  for (int i = 0; i < cnt * 2; i++) {
    double a = ref[i] / 32768.0, b = out[i], e = a - b;
    es += a * a; ee += e * e;
    if (fabs(e) > maxe) maxe = fabs(e);
  }
  FILE *o = fopen("/data/local/tmp/sbc_orig.raw", "rb");
  static int16_t org[1 << 21];
  int no = fread(org, 2, sizeof org / 2, o) / 2;
  fclose(o);
  /* the codec delays by 73 (8 subbands) or 37 (4) samples */
  int best_d = 0; double best = -1e9, bestr = -1e9;
  for (int d = 0; d < 200; d++) {
    double a2 = 0, em = 0, er = 0;
    for (int i = 4000; i < cnt - 4000 && i + d < cnt && i < no; i++)
      for (int c = 0; c < 2; c++) {
        double a = org[i * 2 + c] / 32768.0, m = out[(i + d) * 2 + c], rr = ref[(i + d) * 2 + c] / 32768.0;
        a2 += a * a; em += (a - m) * (a - m); er += (a - rr) * (a - rr);
      }
    double sm = 10 * log10(a2 / (em + 1e-30)), sr = 10 * log10(a2 / (er + 1e-30));
    if (sm > best) { best = sm; bestr = sr; best_d = d; }
  }
  printf("vs original (delay %d): mine %.2f dB  reference %.2f dB\n", best_d, best, bestr);
  printf("frames %d ref %d crc_err %u  mine-vs-ref SNR %.1f dB  max err %.1f LSB\n", tot, nr, s.crc_errors, 10 * log10(es / (ee + 1e-30)), maxe * 32768);
  return 0;
}
