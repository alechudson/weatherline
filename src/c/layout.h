#pragma once

#include <stdint.h>

typedef struct {
  int16_t x;
  int16_t y;
  int16_t w;
  int16_t h;
} Rect;

typedef struct {
  Rect steps;
  Rect windnow;
  Rect battery;
  Rect time;
  Rect meta;
  Rect cloud;
  Rect plot;
  Rect wind;
  Rect precip;
  int16_t bt_x;
  int16_t bt_y;
  int16_t bt_r;
} Layout;

#if defined(PBL_PLATFORM_GABBRO)
#define FACE_PLATFORM 2
static const Layout LAYOUT = {
  .steps = {50, 36, 48, 16},
  .windnow = {98, 36, 60, 16},
  .battery = {158, 36, 52, 16},
  .time = {64, 200, 132, 34},
  .meta = {40, 174, 180, 19},
  .cloud = {32, 55, 196, 15},
  .plot = {22, 71, 216, 68},
  .wind = {22, 140, 216, 13},
  .precip = {22, 154, 216, 15},
  .bt_x = 130,
  .bt_y = 22,
  .bt_r = 4,
};
#elif defined(PBL_PLATFORM_CHALK)
#define FACE_PLATFORM 4
static const Layout LAYOUT = {
  .steps = {37, 23, 30, 14},
  .windnow = {67, 23, 36, 14},
  .battery = {103, 23, 40, 14},
  .time = {47, 140, 86, 24},
  .meta = {26, 120, 128, 15},
  .cloud = {22, 38, 136, 11},
  .plot = {15, 50, 150, 43},
  .wind = {15, 94, 150, 11},
  .precip = {15, 106, 150, 11},
  .bt_x = 90,
  .bt_y = 11,
  .bt_r = 3,
};
#elif defined(PBL_PLATFORM_EMERY)
#define FACE_PLATFORM 1
static const Layout LAYOUT = {
  .steps = {10, 1, 60, 16},
  .windnow = {70, 1, 60, 16},
  .battery = {130, 1, 60, 16},
  .time = {0, 147, 200, 52},
  .meta = {10, 206, 180, 19},
  .cloud = {10, 20, 180, 16},
  .plot = {10, 37, 180, 74},
  .wind = {10, 112, 180, 14},
  .precip = {10, 127, 180, 15},
  .bt_x = 14,
  .bt_y = 173,
  .bt_r = 4,
};
#else
#define FACE_PLATFORM 3
static const Layout LAYOUT = {
  .steps = {2, 0, 44, 15},
  .windnow = {46, 0, 48, 15},
  .battery = {94, 0, 48, 15},
  .time = {0, 113, 144, 34},
  .meta = {4, 152, 136, 15},
  .cloud = {5, 17, 134, 12},
  .plot = {5, 30, 134, 52},
  .wind = {5, 83, 134, 12},
  .precip = {5, 96, 134, 12},
  .bt_x = 11,
  .bt_y = 130,
  .bt_r = 4,
};
#endif
