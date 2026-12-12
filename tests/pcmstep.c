/* Dev test: apply hw constraints one at a time and report which one the driver rejects. */
#include <errno.h>
#include <fcntl.h>
#include <sound/asound.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#define IV(p, x) (&(p)->intervals[(x) - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL])
#define MK(p, x) (&(p)->masks[(x) - SNDRV_PCM_HW_PARAM_FIRST_MASK])
int main(void) {
  int fd = open("/dev/snd/pcmC0D0p", O_RDWR);
  struct snd_pcm_hw_params p; memset(&p, 0, sizeof p);
  for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_MASK - SNDRV_PCM_HW_PARAM_FIRST_MASK; i++) memset(&p.masks[i], 0xff, sizeof p.masks[i]);
  for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; i++) p.intervals[i].max = ~0u;
  p.rmask = ~0u; p.info = ~0u;
  printf("base %d\n", ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p));
  struct snd_mask *m = MK(&p, SNDRV_PCM_HW_PARAM_ACCESS); printf("access mask %x\n", m->bits[0]);
  memset(m, 0, sizeof *m); m->bits[0] = 1u << SNDRV_PCM_ACCESS_RW_INTERLEAVED; p.rmask = ~0u;
  printf("access %d\n", ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p));
  m = MK(&p, SNDRV_PCM_HW_PARAM_FORMAT); memset(m, 0, sizeof *m); m->bits[0] = 1u << SNDRV_PCM_FORMAT_S16_LE; p.rmask = ~0u;
  printf("format %d\n", ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p));
  m = MK(&p, SNDRV_PCM_HW_PARAM_SUBFORMAT); printf("sub mask %x\n", m->bits[0]);
  struct snd_interval *r = IV(&p, SNDRV_PCM_HW_PARAM_CHANNELS); r->min = r->max = 2; p.rmask = ~0u;
  printf("ch %d\n", ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p));
  r = IV(&p, SNDRV_PCM_HW_PARAM_RATE); r->min = r->max = 48000; p.rmask = ~0u;
  printf("rate %d\n", ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p));
  r = IV(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE); printf("period range %u..%u\n", r->min, r->max); r->min = r->max = 960; p.rmask = ~0u;
  printf("period %d %s\n", ioctl(fd, SNDRV_PCM_IOCTL_HW_REFINE, &p), strerror(errno));
  r = IV(&p, SNDRV_PCM_HW_PARAM_PERIODS); printf("periods range %u..%u\n", r->min, r->max);
  r = IV(&p, SNDRV_PCM_HW_PARAM_PERIOD_BYTES); printf("pbytes range %u..%u\n", r->min, r->max);
  return 0;
}
