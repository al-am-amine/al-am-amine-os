/* measure framebuffer copy vs pan cost on the device */
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include "../src/gfx.h"
int main(void) {
  fb_t fb;
  if (fb_open(&fb)) return 1;
  struct fb_var_screeninfo v;
  ioctl(fb.fd, FBIOGET_VSCREENINFO, &v);
  printf("mode %dx%d virt %d bpp %d\n", v.xres, v.yres, v.yres_virtual, v.bits_per_pixel);
  uint64_t t0 = now_ms();
  for (int i = 0; i < 30; i++) memcpy(fb.mem + (size_t)(i & 1) * fb.h * fb.stride_px, fb.back, (size_t)fb.w * fb.h * 4);
  uint64_t t1 = now_ms();
  printf("memcpy to fb: %.2f ms/frame\n", (t1 - t0) / 30.0);
  static uint32_t tmp[480 * 800];
  t0 = now_ms();
  for (int i = 0; i < 30; i++) memcpy(tmp, fb.back, sizeof tmp);
  t1 = now_ms();
  printf("memcpy ram->ram: %.2f ms/frame\n", (t1 - t0) / 30.0);
  for (int mode = 0; mode < 2; mode++) {
    t0 = now_ms();
    for (int i = 0; i < 30; i++) {
      v.yoffset = (i & 1) * fb.h;
      v.activate = mode ? FB_ACTIVATE_NOW : FB_ACTIVATE_VBL;
      ioctl(fb.fd, FBIOPAN_DISPLAY, &v);
    }
    t1 = now_ms();
    printf("pan %s: %.2f ms\n", mode ? "NOW" : "VBL", (t1 - t0) / 30.0);
  }
  return 0;
}
