#pragma once
#include "gfx.h"
/* AL-AM-AMINE mark centred at (cx,cy), outer radius r. t: draw-on 0..1, glow: 0..1.
 * Writes straight into fb->back (no clip/offset): use on full frames or cached surfaces. */
void logo_draw(fb_t *fb, int cx, int cy, int r, float t, float glow);
