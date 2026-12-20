#pragma once
#include <stdint.h>

// AF index 0 disables mip filtering, 1 selects trilinear, 2..4 select 2/4/8x.
typedef struct {
    uint8_t af, smaa, ssao, rcas, dynamic, fsr, blur, soft, shadows;
} Graphics;
void graphics_init(void);
Graphics graphics_current(void);
enum { MENU_W = 640, MENU_H = 620 };
unsigned graphics_menu(uint32_t *pixels);
