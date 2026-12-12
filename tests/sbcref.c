/* Dev test (not shipped): encode a test signal with the phone's own BlueZ SBC
 * library and decode it with the same library, as a reference for our decoder. */
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { unsigned long flags; uint8_t frequency, blocks, subbands, mode, allocation, bitpool, endian; void *priv, *priv_alloc_base; } sbc_t;
int main(int argc, char **argv) {
  if (argc < 7) { fprintf(stderr, "sbcref freq blocks subbands mode alloc bitpool\n"); return 2; }
  void *h = dlopen("/system/lib/hw/audio.a2dp.default.so", RTLD_NOW);
  if (!h) { fprintf(stderr, "dlopen %s\n", dlerror()); return 1; }
  int (*init)(sbc_t *, unsigned long) = dlsym(h, "sbc_init");
  int (*enc)(sbc_t *, const void *, size_t, void *, size_t, int *) = dlsym(h, "sbc_encode");
  int (*dec)(sbc_t *, const void *, size_t, void *, size_t, int *) = dlsym(h, "sbc_decode");
  int (*codesize)(sbc_t *) = dlsym(h, "sbc_get_codesize");
  sbc_t e, d;
  memset(&e, 0, sizeof e);
  init(&e, 0);
  e.frequency = atoi(argv[1]); e.blocks = atoi(argv[2]); e.subbands = atoi(argv[3]); e.mode = atoi(argv[4]); e.allocation = atoi(argv[5]); e.bitpool = atoi(argv[6]);
  memset(&d, 0, sizeof d);
  init(&d, 0);
  int rate = (int[]){16000, 32000, 44100, 48000}[e.frequency];
  int n = rate * 2;
  int16_t *pcm = malloc(n * 4);
  unsigned s = 1;
  for (int i = 0; i < n; i++) {
    double t = (double)i / rate;
    double f = 50 * pow(400.0, t / 2.0); /* 50 Hz .. 20 kHz sweep */
    double l = 0.45 * sin(2 * M_PI * 50 * 2 * (pow(400.0, t / 2.0) - 1) / log(400.0)) ;
    s = s * 1103515245 + 12345;
    double r = 0.3 * sin(2 * M_PI * 1000 * t) + 0.1 * ((int)(s >> 16 & 0x7fff) / 16384.0 - 1);
    (void)f;
    pcm[2 * i] = (int16_t)(l * 32767);
    pcm[2 * i + 1] = (int16_t)(r * 32767);
  }
  FILE *fo = fopen("/data/local/tmp/sbc_orig.raw", "wb"), *fs = fopen("/data/local/tmp/sbc_test.sbc", "wb"), *fr = fopen("/data/local/tmp/sbc_ref.raw", "wb");
  int cs = codesize(&e);
  fwrite(pcm, 4, n, fo);
  for (int off = 0; off + cs <= n * 4; off += cs) {
    uint8_t fr_[512];
    int w = 0;
    int used = enc(&e, (uint8_t *)pcm + off, cs, fr_, sizeof fr_, &w);
    if (used <= 0 || w <= 0) break;
    fwrite(fr_, 1, w, fs);
    int16_t out[1024];
    int got = 0;
    if (dec(&d, fr_, w, out, sizeof out, &got) > 0) fwrite(out, 1, got, fr);
  }
  fclose(fo); fclose(fs); fclose(fr);
  printf("rate %d codesize %d ok\n", rate, cs);
  return 0;
}
