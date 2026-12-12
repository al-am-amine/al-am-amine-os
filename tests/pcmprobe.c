/* Dev probe: which rates/formats does card0 playback accept? */
#include <fcntl.h>
#include <sound/asound.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void any(struct snd_pcm_hw_params *p) {
  memset(p, 0, sizeof *p);
  for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_MASK - SNDRV_PCM_HW_PARAM_FIRST_MASK; i++) memset(&p->masks[i], 0xff, sizeof p->masks[i]);
  for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; i++) { p->intervals[i].min = 0; p->intervals[i].max = ~0u; }
  p->rmask = ~0u; p->info = ~0u;
}
int main(int argc, char **argv) {
  const char *dev = argc > 1 ? argv[1] : "/dev/snd/pcmC0D0p";
  int fd = open(dev, O_RDWR);
  if (fd < 0) { perror(dev); return 1; }
  struct snd_pcm_hw_params p;
  any(&p);
  if (ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p)) { perror("refine"); return 1; }
  struct snd_interval *r = &p.intervals[SNDRV_PCM_HW_PARAM_RATE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
  struct snd_interval *c = &p.intervals[SNDRV_PCM_HW_PARAM_CHANNELS - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
  struct snd_interval *ps = &p.intervals[SNDRV_PCM_HW_PARAM_PERIOD_SIZE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
  struct snd_interval *bs = &p.intervals[SNDRV_PCM_HW_PARAM_BUFFER_SIZE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
  unsigned fm = p.masks[SNDRV_PCM_HW_PARAM_FORMAT - SNDRV_PCM_HW_PARAM_FIRST_MASK].bits[0];
  printf("rate %u..%u  ch %u..%u  period %u..%u  buffer %u..%u  formats 0x%x (S16=%d S24=%d S32=%d)\n", r->min, r->max, c->min, c->max, ps->min, ps->max, bs->min, bs->max, fm,
         !!(fm & 1 << SNDRV_PCM_FORMAT_S16_LE), !!(fm & 1 << SNDRV_PCM_FORMAT_S24_LE), !!(fm & 1 << SNDRV_PCM_FORMAT_S32_LE));
  unsigned rates[] = {8000, 16000, 22050, 32000, 44100, 48000, 88200, 96000};
  for (int i = 0; i < 8; i++) {
    any(&p);
    p.intervals[SNDRV_PCM_HW_PARAM_RATE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min = rates[i];
    p.intervals[SNDRV_PCM_HW_PARAM_RATE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].max = rates[i];
    printf("  %u: %s\n", rates[i], ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p) ? "no" : "yes");
  }
  return 0;
}
