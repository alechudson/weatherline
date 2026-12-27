#include "face.h"
#include "layout.h"

#define FACE_VERSION 5
#define FACE_HEADER_BYTES 44
#define FACE_HOUR_BYTES 9
#define FACE_DAY_BYTES 8
#define FACE_MAX_HOURS 144
#define FACE_MAX_DAYS 6
#define FACE_MAX_SUNS 8
#define FACE_CHUNK 240
#define FACE_LEN_KEY 1
#define FACE_DATA_KEY 2
// Frame chunks use keys from FACE_DATA_KEY upward. These sit clear of them.
#define FACE_TOP_KEY 100
#define FACE_PREFS_KEY 101
#define FACE_NO_ROW 127
#define FACE_NO_DIR 15
#define FACE_NO_SPEED 255
#define FACE_NO_DEG -32768
#define FACE_NO_FEELS -128
#define FACE_NO_HUMIDITY 255
#define FACE_NO_UV 15
#define FACE_NO_FREEZE 255

// Header flags byte (byte 2).
#define FACE_LIGHT_FLAG 0x10
#define FACE_MONO_FLAG 0x20
#define FACE_BT_ALERT_FLAG 0x40
#define FACE_FEELS_CHART_FLAG 0x80

// Top-row slot choices (packed in frame byte 41 and MESSAGE_KEY_TOPLINE).
#define SLOT_WIND 0
#define SLOT_UPDATED 1
#define SLOT_STEPS 2
#define SLOT_FEELS 3
#define SLOT_HUMIDITY 4
#define SLOT_UV 5
#define SLOT_SUN 6
#define SLOT_OFF 7
#define SLOT_COUNT 8

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
#define FACE_LARGE_SCREEN 1
#else
#define FACE_LARGE_SCREEN 0
#endif

#if defined(PBL_ROUND)
#define TIME_CLEAR_X (LAYOUT.time.x)
#define TIME_CLEAR_Y (LAYOUT.time.y)
#define TIME_CLEAR_W (LAYOUT.time.w)
#define TIME_CLEAR_H (LAYOUT.time.h + 2)
#elif defined(PBL_PLATFORM_EMERY)
// Leaves x < 22 untouched so the Bluetooth rune on the left edge never overlaps the time clear,
// and clears through y = 205 (above LAYOUT.meta.y = 206) so FONT_TIME_72's bottom row is erased.
#define TIME_CLEAR_X 22
#define TIME_CLEAR_Y (LAYOUT.time.y - 1)
#define TIME_CLEAR_W (200 - TIME_CLEAR_X)
#define TIME_CLEAR_H (LAYOUT.time.h + 4)
#else
// 144x168 rectangular screens: leaves x < 20 untouched for the left-edge Bluetooth rune.
#define TIME_CLEAR_X 20
#define TIME_CLEAR_Y (LAYOUT.time.y)
#define TIME_CLEAR_W (144 - TIME_CLEAR_X)
#define TIME_CLEAR_H (LAYOUT.time.h + 2)
#endif

#if defined(PBL_PLATFORM_GABBRO)
#define ROUND_W 260
#elif defined(PBL_PLATFORM_CHALK)
#define ROUND_W 180
#endif

// Chart bounding box including the 5px radius of the now ring at the left/right edges
// and the 2px mono night bar beneath the precipitation lane. On round displays the chart
// bleeds edge-to-edge to the circular bezel ring.
#if defined(PBL_ROUND)
#define CHART_X 0
#define CHART_Y (LAYOUT.cloud.y)
#define CHART_W ROUND_W
#define CHART_H (LAYOUT.precip.y + LAYOUT.precip.h + 2 - LAYOUT.cloud.y)
#define BLEED_X0 0
#define BLEED_X1 ROUND_W
#else
#define CHART_X (LAYOUT.plot.x - 5)
#define CHART_Y (LAYOUT.cloud.y)
#define CHART_W (LAYOUT.plot.w + 10)
#define CHART_H (LAYOUT.precip.y + LAYOUT.precip.h + 2 - LAYOUT.cloud.y)
#define BLEED_X0 (LAYOUT.plot.x)
#define BLEED_X1 (LAYOUT.plot.x + LAYOUT.plot.w)
#endif

// Keep cloud_h and wind_h as plain bytes so field_at_step() can stride across them.
typedef struct {
  uint8_t temp_y : 7;
  uint8_t night : 1;
  uint8_t prev_y;
  uint8_t cloud_h;
  uint8_t wind_h;
  uint8_t rain_h : 4;
  uint8_t snow_h : 4;
  uint8_t wind_dir : 4;
  uint8_t uv : 4;
  int8_t deg;
  int8_t feels_deg;
  uint8_t wind_speed;
  uint8_t humidity;
} FaceHour;

typedef struct {
  uint8_t x;
  uint8_t span;
  int16_t max_deg;
  int16_t min_deg;
  uint8_t wday;
  uint8_t mday;
} FaceDay;

typedef struct {
  bool ok;
  bool light;
  bool mono;
  bool scenic;
  bool plain_time;
  bool metric;
  bool bt_alert;
  bool feels_chart;
  uint8_t theme;
  uint8_t top_left;
  uint8_t top_center;
  uint8_t hour_count;
  uint8_t day_count;
  uint8_t sun_count;
  uint8_t refresh_min;
  uint8_t freeze_y;
  int8_t current_feels;
  uint32_t fetched_at;
  uint32_t window_start;
  uint32_t window_end;
  int32_t utc_offset;
  int16_t current_deg;
  char place[16];
  FaceHour hours[FACE_MAX_HOURS];
  FaceDay days[FACE_MAX_DAYS];
  uint32_t sun_events[FACE_MAX_SUNS];
} Face;

// Where one day's labels go: its name and high along the top of the chart, its low along the
// bottom. Precomputed when a frame arrives so paint never re-measures them.
typedef struct {
  char name[6];
  char max[8];
  char min[8];
  GSize name_size;
  GSize max_size;
  GSize min_size;
  int x;
  int max_x;
  bool show_max;
  bool show_min;
} DayLabel;

typedef struct {
  GColor bg;
  GColor text;
  GColor time_min;
  GColor muted;
  GColor grid;
  GColor warmer;
  GColor colder;
  GColor wash;
  GColor rain;
  GColor snow;
  GColor now;
  GColor sky_cloud;
  GColor cloud_back;
  GColor sky_night;
  GColor twilight;
  GColor cloud_rim;
  GColor wind;
  GColor wind_barb;
  GColor bezel_track;
  // The signature accent: the now marker, clock colon, clear-sky sun, and AM/PM.
  GColor accent;
  // The temperature line's color by how warm it is: freezing, cool, mild, warm and hot.
  GColor thermal[5];
  // Mono has no hue to tell colder from warmer, so colder is drawn as stripes, and the line
  // grows thicker as it warms instead of changing color.
  bool striped_colder;
  bool thermal_width;
  // Mono marks night with a thin bar under the chart instead of a band behind it.
  bool night_bar;
} Theme;

typedef struct {
  uint32_t a;
  uint32_t b;
  int len;
} BlobHash;

static Face s_face;
// Kept apart from the frame so preferences survive before the first forecast, and a restart.
static uint8_t s_top_left = SLOT_STEPS;
static uint8_t s_top_center = SLOT_WIND;
static bool s_bt_alert = false;
// Hashes of the stored frame and its static-chart bytes so duplicate frames skip flash writes
// and header-only updates (place name, top slots, BT alert) keep the chart cache intact.
static BlobHash s_blob_hash;
static BlobHash s_chart_hash;

// Precomputed per-frame geometry and labels, and an 8-bit cache of the static chart.
static int16_t s_col_mid[FACE_MAX_HOURS];
static DayLabel s_day_labels[FACE_MAX_DAYS];
static GBitmap *s_chart_cache;
static bool s_chart_cache_valid;
static GSize s_am_size;
static GSize s_pm_size;

// Partial-redraw state so minute ticks only repaint regions that actually changed.
static uint8_t s_dirty = FACE_DIRTY_ALL;
static int s_last_now_px = -2;
static int s_last_temp_now = FACE_NO_DEG;
static bool s_last_temp_stale = false;
static int s_last_feels_now = FACE_NO_FEELS;
static int s_last_hour_now = -2;
static int s_last_sun_idx = -2;
static int s_last_steps = -2;
#if defined(PBL_HEALTH)
static bool s_health_checked = false;
static bool s_health_avail = false;
#endif
static uint8_t s_last_charge_pct = 255;
static bool s_last_charging = false;
static int8_t s_last_bt = -1;
static bool s_last_24h = false;
#if !defined(PBL_PLATFORM_APLITE)
static bool s_quick_view = false;
#endif

uint8_t face_platform_code(void) {
  return FACE_PLATFORM;
}

static const char *WEEKDAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

#define COLOR_DEF(name) {.argb = GColor##name##ARGB8}

#if defined(PBL_BW)
// 1-bit black-and-white displays (aplite, diorite, flint) support Dark (also used for Mono,
// Blueprint, Dusk) and Light (also used for Paper). Both use thermal line width, a night bar
// below the chart, and patterned fronts so every element stays crisp without color.
static const Theme THEMES[2] = {
  // 0: Dark / Mono.
  {
    .bg = COLOR_DEF(Black),
    .text = COLOR_DEF(White),
    .time_min = COLOR_DEF(White),
    .muted = COLOR_DEF(White),
    .grid = COLOR_DEF(White),
    .warmer = COLOR_DEF(White),
    .colder = COLOR_DEF(White),
    .wash = COLOR_DEF(White),
    .rain = COLOR_DEF(White),
    .snow = COLOR_DEF(White),
    .now = COLOR_DEF(White),
    .sky_cloud = COLOR_DEF(LightGray),
    .cloud_back = COLOR_DEF(White),
    .sky_night = COLOR_DEF(White),
    .twilight = COLOR_DEF(White),
    .cloud_rim = COLOR_DEF(White),
    .wind = COLOR_DEF(White),
    .wind_barb = COLOR_DEF(White),
    .bezel_track = COLOR_DEF(White),
    .accent = COLOR_DEF(White),
    .thermal = {
      COLOR_DEF(White),
      COLOR_DEF(White),
      COLOR_DEF(White),
      COLOR_DEF(White),
      COLOR_DEF(White),
    },
    .striped_colder = true,
    .thermal_width = true,
    .night_bar = true,
  },
  // 1: Light / Paper.
  {
    .bg = COLOR_DEF(White),
    .text = COLOR_DEF(Black),
    .time_min = COLOR_DEF(Black),
    .muted = COLOR_DEF(Black),
    .grid = COLOR_DEF(Black),
    .warmer = COLOR_DEF(Black),
    .colder = COLOR_DEF(Black),
    .wash = COLOR_DEF(Black),
    .rain = COLOR_DEF(Black),
    .snow = COLOR_DEF(Black),
    .now = COLOR_DEF(Black),
    .sky_cloud = COLOR_DEF(LightGray),
    .cloud_back = COLOR_DEF(Black),
    .sky_night = COLOR_DEF(Black),
    .twilight = COLOR_DEF(Black),
    .cloud_rim = COLOR_DEF(Black),
    .wind = COLOR_DEF(Black),
    .wind_barb = COLOR_DEF(Black),
    .bezel_track = COLOR_DEF(Black),
    .accent = COLOR_DEF(Black),
    .thermal = {
      COLOR_DEF(Black),
      COLOR_DEF(Black),
      COLOR_DEF(Black),
      COLOR_DEF(Black),
      COLOR_DEF(Black),
    },
    .striped_colder = true,
    .thermal_width = true,
    .night_bar = true,
  },
};

#undef COLOR_DEF

static const Theme *current_theme(void) {
  return s_face.light ? &THEMES[1] : &THEMES[0];
}
#else
// Six palettes tuned for Pebble's reflective 64-color panel (after SDK color correction):
// 0 Dark, 1 Light, 2 Mono, 3 Paper (warm almanac print), 4 Blueprint (cyanotype), 5 Dusk.
static const Theme THEMES[6] = {
  // 0: Dark (also used until the first forecast arrives).
  {
    .bg = COLOR_DEF(Black),
    .text = COLOR_DEF(White),
    .time_min = COLOR_DEF(LightGray),
    .muted = COLOR_DEF(LightGray),
    .grid = COLOR_DEF(DarkGray),
    .warmer = COLOR_DEF(ChromeYellow),
    .colder = COLOR_DEF(PictonBlue),
    .wash = COLOR_DEF(CobaltBlue),
    .rain = COLOR_DEF(VividCerulean),
    .snow = COLOR_DEF(White),
    .now = COLOR_DEF(White),
    .sky_cloud = COLOR_DEF(LightGray),
    .cloud_back = COLOR_DEF(DarkGray),
    .sky_night = COLOR_DEF(OxfordBlue),
    .twilight = COLOR_DEF(WindsorTan),
    .cloud_rim = COLOR_DEF(White),
    .wind = COLOR_DEF(DarkGray),
    .wind_barb = COLOR_DEF(White),
    .bezel_track = COLOR_DEF(DarkGray),
    .accent = COLOR_DEF(ChromeYellow),
    .thermal = {
      COLOR_DEF(PictonBlue),
      COLOR_DEF(Cyan),
      COLOR_DEF(White),
      COLOR_DEF(ChromeYellow),
      COLOR_DEF(SunsetOrange),
    },
    .striped_colder = false,
    .thermal_width = false,
    .night_bar = false,
  },
  // 1: Light.
  {
    .bg = COLOR_DEF(White),
    .text = COLOR_DEF(Black),
    .time_min = COLOR_DEF(DarkGray),
    .muted = COLOR_DEF(DarkGray),
    .grid = COLOR_DEF(LightGray),
    .warmer = COLOR_DEF(Orange),
    .colder = COLOR_DEF(BlueMoon),
    .wash = COLOR_DEF(BabyBlueEyes),
    .rain = COLOR_DEF(Blue),
    .snow = COLOR_DEF(DarkGray),
    .now = COLOR_DEF(Black),
    .sky_cloud = COLOR_DEF(LightGray),
    .cloud_back = COLOR_DEF(DarkGray),
    .sky_night = COLOR_DEF(BabyBlueEyes),
    .twilight = COLOR_DEF(Rajah),
    .cloud_rim = COLOR_DEF(DarkGray),
    .wind = COLOR_DEF(LightGray),
    .wind_barb = COLOR_DEF(Black),
    .bezel_track = COLOR_DEF(LightGray),
    .accent = COLOR_DEF(Orange),
    .thermal = {
      COLOR_DEF(DukeBlue),
      COLOR_DEF(BlueMoon),
      COLOR_DEF(Black),
      COLOR_DEF(WindsorTan),
      COLOR_DEF(Red),
    },
    .striped_colder = false,
    .thermal_width = false,
    .night_bar = false,
  },
  // 2: Mono — brightness carries the meaning: warmer is a bright checker, colder dim stripes,
  // and night a light bar under the chart.
  {
    .bg = COLOR_DEF(Black),
    .text = COLOR_DEF(White),
    .time_min = COLOR_DEF(LightGray),
    .muted = COLOR_DEF(LightGray),
    .grid = COLOR_DEF(DarkGray),
    .warmer = COLOR_DEF(White),
    .colder = COLOR_DEF(LightGray),
    .wash = COLOR_DEF(DarkGray),
    .rain = COLOR_DEF(LightGray),
    .snow = COLOR_DEF(White),
    .now = COLOR_DEF(White),
    .sky_cloud = COLOR_DEF(LightGray),
    .cloud_back = COLOR_DEF(DarkGray),
    .sky_night = COLOR_DEF(LightGray),
    .twilight = COLOR_DEF(LightGray),
    .cloud_rim = COLOR_DEF(White),
    .wind = COLOR_DEF(DarkGray),
    .wind_barb = COLOR_DEF(White),
    .bezel_track = COLOR_DEF(DarkGray),
    .accent = COLOR_DEF(White),
    .thermal = {
      COLOR_DEF(White),
      COLOR_DEF(White),
      COLOR_DEF(White),
      COLOR_DEF(White),
      COLOR_DEF(White),
    },
    .striped_colder = true,
    .thermal_width = true,
    .night_bar = true,
  },
  // 3: Paper — warm cream almanac print with deep ink and vermilion/cobalt accents.
  {
    .bg = COLOR_DEF(PastelYellow),
    .text = COLOR_DEF(Black),
    .time_min = COLOR_DEF(OxfordBlue),
    .muted = COLOR_DEF(DarkGray),
    .grid = COLOR_DEF(LightGray),
    .warmer = COLOR_DEF(Orange),
    .colder = COLOR_DEF(CobaltBlue),
    .wash = COLOR_DEF(Rajah),
    .rain = COLOR_DEF(CobaltBlue),
    .snow = COLOR_DEF(DarkGray),
    .now = COLOR_DEF(Black),
    .sky_cloud = COLOR_DEF(White),
    .cloud_back = COLOR_DEF(LightGray),
    .sky_night = COLOR_DEF(BabyBlueEyes),
    .twilight = COLOR_DEF(Rajah),
    .cloud_rim = COLOR_DEF(DarkGray),
    .wind = COLOR_DEF(LightGray),
    .wind_barb = COLOR_DEF(OxfordBlue),
    .bezel_track = COLOR_DEF(LightGray),
    .accent = COLOR_DEF(Orange),
    .thermal = {
      COLOR_DEF(DukeBlue),
      COLOR_DEF(CobaltBlue),
      COLOR_DEF(Black),
      COLOR_DEF(WindsorTan),
      COLOR_DEF(Red),
    },
    .striped_colder = false,
    .thermal_width = false,
    .night_bar = false,
  },
  // 4: Blueprint — full cyanotype navy canvas with crisp white linework and gold highlights.
  {
    .bg = COLOR_DEF(OxfordBlue),
    .text = COLOR_DEF(White),
    .time_min = COLOR_DEF(Celeste),
    .muted = COLOR_DEF(BabyBlueEyes),
    .grid = COLOR_DEF(CobaltBlue),
    .warmer = COLOR_DEF(ChromeYellow),
    .colder = COLOR_DEF(Cyan),
    .wash = COLOR_DEF(CobaltBlue),
    .rain = COLOR_DEF(Cyan),
    .snow = COLOR_DEF(White),
    .now = COLOR_DEF(White),
    .sky_cloud = COLOR_DEF(BabyBlueEyes),
    .cloud_back = COLOR_DEF(CobaltBlue),
    .sky_night = COLOR_DEF(Black),
    .twilight = COLOR_DEF(WindsorTan),
    .cloud_rim = COLOR_DEF(White),
    .wind = COLOR_DEF(CobaltBlue),
    .wind_barb = COLOR_DEF(White),
    .bezel_track = COLOR_DEF(CobaltBlue),
    .accent = COLOR_DEF(ChromeYellow),
    .thermal = {
      COLOR_DEF(Cyan),
      COLOR_DEF(Celeste),
      COLOR_DEF(White),
      COLOR_DEF(ChromeYellow),
      COLOR_DEF(SunsetOrange),
    },
    .striped_colder = false,
    .thermal_width = false,
    .night_bar = false,
  },
  // 5: Dusk — deep plum twilight bands with coral and lavender accents.
  {
    .bg = COLOR_DEF(Black),
    .text = COLOR_DEF(White),
    .time_min = COLOR_DEF(Melon),
    .muted = COLOR_DEF(LightGray),
    .grid = COLOR_DEF(Purple),
    .warmer = COLOR_DEF(SunsetOrange),
    .colder = COLOR_DEF(RichBrilliantLavender),
    .wash = COLOR_DEF(Purple),
    .rain = COLOR_DEF(Celeste),
    .snow = COLOR_DEF(White),
    .now = COLOR_DEF(White),
    .sky_cloud = COLOR_DEF(LightGray),
    .cloud_back = COLOR_DEF(Purple),
    .sky_night = COLOR_DEF(ImperialPurple),
    .twilight = COLOR_DEF(SunsetOrange),
    .cloud_rim = COLOR_DEF(White),
    .wind = COLOR_DEF(Purple),
    .wind_barb = COLOR_DEF(White),
    .bezel_track = COLOR_DEF(Purple),
    .accent = COLOR_DEF(SunsetOrange),
    .thermal = {
      COLOR_DEF(Celeste),
      COLOR_DEF(RichBrilliantLavender),
      COLOR_DEF(White),
      COLOR_DEF(Rajah),
      COLOR_DEF(SunsetOrange),
    },
    .striped_colder = false,
    .thermal_width = false,
    .night_bar = false,
  },
};

#undef COLOR_DEF

static const Theme *current_theme(void) {
  return &THEMES[s_face.theme < ARRAY_LENGTH(THEMES) ? s_face.theme : 0];
}
#endif

static uint32_t read_u32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t read_i32(const uint8_t *p) {
  return (int32_t)read_u32(p);
}

static int16_t read_i16(const uint8_t *p) {
  return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static int column_x(int i, int n, int plot_w) {
  return (i * plot_w) / n;
}

static int column_w(int i, int n, int plot_w) {
  return ((i + 1) * plot_w) / n - column_x(i, n, plot_w);
}

static int column_mid(int i, int n, int plot_w) {
  return column_x(i, n, plot_w) + column_w(i, n, plot_w) / 2;
}

static void hash_update(BlobHash *h, const uint8_t *data, int len) {
  int i;
  for (i = 0; i < len; i++) {
    uint8_t c = data[i];
    h->a = (h->a ^ c) * 16777619u;
    h->b = ((h->b << 5) + h->b) ^ c;
  }
  h->len += len;
}

static BlobHash hash_blob(const uint8_t *data, int len) {
  BlobHash h = {.a = 2166136261u, .b = 5381u, .len = 0};
  hash_update(&h, data, len);
  return h;
}

// Hashes only the bytes that affect `prepare_frame()` and `draw_static_chart()`.
static BlobHash hash_chart(const uint8_t *data) {
  BlobHash h = {.a = 2166136261u, .b = 5381u, .len = 0};
  uint8_t flags = data[2] & (0x0F | FACE_LIGHT_FLAG | FACE_MONO_FLAG);
  uint8_t hour_count = data[3];
  uint8_t day_count = data[22];
  uint8_t freeze_y = data[40];
  uint8_t style_meta = data[42] & 0xB0;
  hash_update(&h, &flags, 1);
  hash_update(&h, &hour_count, 1);
  hash_update(&h, data + 8, 4);   // window_start
  hash_update(&h, data + 16, 4);  // utc_offset
  hash_update(&h, &day_count, 1);
  hash_update(&h, &freeze_y, 1);
  hash_update(&h, &style_meta, 1);
  int body_len = (int)hour_count * FACE_HOUR_BYTES + (int)day_count * FACE_DAY_BYTES;
  hash_update(&h, data + FACE_HEADER_BYTES, body_len);
  return h;
}

static bool hash_eq(BlobHash x, BlobHash y) {
  return x.len == y.len && x.a == y.a && x.b == y.b;
}

static void prepare_frame(void);

static bool validate_frame(const uint8_t *data, int len) {
  if (!data || len < FACE_HEADER_BYTES || len > FACE_MAX_BYTES) return false;
  if (data[0] != FACE_VERSION || data[1] != FACE_PLATFORM) return false;
  uint8_t hour_count = data[3];
  uint8_t day_count = data[22];
  uint8_t sun_count = data[42] & 0x0F;
  if (hour_count == 0 || hour_count > FACE_MAX_HOURS || day_count > FACE_MAX_DAYS
      || sun_count > FACE_MAX_SUNS) {
    return false;
  }
  int expect = FACE_HEADER_BYTES + (int)hour_count * FACE_HOUR_BYTES
               + (int)day_count * FACE_DAY_BYTES + (int)sun_count * 4;
  return expect == len;
}

static void unpack_valid(Face *face, const uint8_t *data) {
  memset(face, 0, sizeof(*face));
  uint8_t hour_count = data[3];
  uint8_t day_count = data[22];
  uint8_t refresh_min = data[23];
  uint8_t freeze_y = data[40];
  uint8_t slots = data[41];
  uint8_t sun_meta = data[42];
  uint8_t sun_count = sun_meta & 0x0F;
  uint8_t ext_theme = (sun_meta >> 4) & 0x03;

  face->ok = true;
  face->light = (data[2] & FACE_LIGHT_FLAG) != 0;
  face->mono = !face->light && (data[2] & FACE_MONO_FLAG) != 0;
  face->plain_time = (sun_meta & 0x40) != 0;
  face->scenic = (sun_meta & 0x80) != 0;
  if (ext_theme >= 1 && ext_theme <= 3) {
    face->theme = (uint8_t)(ext_theme + 2);
  } else {
    face->theme = face->light ? 1 : (face->mono ? 2 : 0);
  }
  face->metric = (data[2] & 0x0F) == 2;
  face->bt_alert = (data[2] & FACE_BT_ALERT_FLAG) != 0;
  face->feels_chart = (data[2] & FACE_FEELS_CHART_FLAG) != 0;
  uint8_t center = slots & 0x0F;
  uint8_t left = (slots >> 4) & 0x0F;
  face->top_center = center < SLOT_COUNT ? center : SLOT_WIND;
  face->top_left = left < SLOT_COUNT ? left : SLOT_STEPS;
  face->hour_count = hour_count;
  face->day_count = day_count;
  face->sun_count = sun_count;
  face->refresh_min = refresh_min ? refresh_min : 60;
  face->freeze_y = freeze_y;
  face->current_feels = (int8_t)data[43];
  face->fetched_at = read_u32(data + 4);
  face->window_start = read_u32(data + 8);
  face->window_end = read_u32(data + 12);
  face->utc_offset = read_i32(data + 16);
  face->current_deg = read_i16(data + 20);
  memcpy(face->place, data + 24, 16);
  face->place[15] = 0;

  const uint8_t *p = data + FACE_HEADER_BYTES;
  int i;
  for (i = 0; i < hour_count; i++) {
    uint8_t b0 = p[0];
    uint8_t b1 = p[1];
    uint8_t precip = p[4];
    uint8_t sky = p[5];
    uint8_t wind = p[6];
    face->hours[i].temp_y = b0 & 0x7F;
    face->hours[i].prev_y = b1 & 0x7F;
    face->hours[i].deg = (int8_t)p[2];
    face->hours[i].wind_speed = p[3];
    face->hours[i].rain_h = precip & 0x0F;
    face->hours[i].snow_h = (precip >> 4) & 0x0F;
    face->hours[i].cloud_h = sky & 0x1F;
    face->hours[i].night = (sky >> 5) & 1;
    face->hours[i].wind_h = wind & 0x0F;
    face->hours[i].wind_dir = (wind >> 4) & 0x0F;
    face->hours[i].feels_deg = (int8_t)p[7];
    face->hours[i].humidity = p[8];
    face->hours[i].uv = ((sky >> 6) & 3) | (((b0 >> 7) & 1) << 2) | (((b1 >> 7) & 1) << 3);
    p += FACE_HOUR_BYTES;
  }
  for (i = 0; i < day_count; i++) {
    face->days[i].x = p[0];
    face->days[i].span = p[1];
    face->days[i].max_deg = read_i16(p + 2);
    face->days[i].min_deg = read_i16(p + 4);
    face->days[i].wday = p[6];
    face->days[i].mday = p[7];
    p += FACE_DAY_BYTES;
  }
  for (i = 0; i < sun_count; i++) {
    face->sun_events[i] = read_u32(p);
    p += 4;
  }
}

// Chunks land before the length, so a reboot mid-write keeps the previous frame.
// Unchanged chunks are skipped so header-only updates (place name, top slots) avoid NOR flash wear.
static void save_bytes(const uint8_t *data, int len) {
  uint8_t existing[FACE_CHUNK];
  int off = 0;
  uint32_t key = FACE_DATA_KEY;
  while (off < len) {
    int n = len - off;
    if (n > FACE_CHUNK) n = FACE_CHUNK;
    if (persist_read_data(key, existing, (size_t)n) != n ||
        memcmp(existing, data + off, (size_t)n) != 0) {
      int wrote = persist_write_data(key, data + off, (size_t)n);
      if (wrote < 0) return;
    }
    key += 1;
    off += n;
  }
  if (!persist_exists(FACE_LEN_KEY) || persist_read_int(FACE_LEN_KEY) != len) {
    persist_write_int(FACE_LEN_KEY, len);
  }
}

static int pack_prefs(uint8_t center, uint8_t left, bool bt_alert) {
  return (int)(center & 0x0F) | ((int)(left & 0x0F) << 4) | (bt_alert ? 0x100 : 0);
}

// Writes preferences only when they change. Defaults stay unwritten so a fresh install
// does not touch flash unnecessarily.
static uint8_t apply_prefs(uint8_t center, uint8_t left, bool bt_alert) {
  if (center >= SLOT_COUNT) center = SLOT_WIND;
  if (left >= SLOT_COUNT) left = SLOT_STEPS;
  uint8_t dirty = 0;
  if (s_top_center != center) dirty |= FACE_DIRTY_TOP_CENTER;
  if (s_top_left != left) dirty |= FACE_DIRTY_STEPS;
  s_top_center = center;
  s_top_left = left;
  s_bt_alert = bt_alert;
  int packed = pack_prefs(center, left, bt_alert);
  int def = pack_prefs(SLOT_WIND, SLOT_STEPS, false);
  bool known = persist_exists(FACE_PREFS_KEY);
  if ((!known && packed == def) || (known && persist_read_int(FACE_PREFS_KEY) == packed)) {
    return dirty;
  }
  persist_write_int(FACE_PREFS_KEY, packed);
  return dirty;
}

bool face_has_frame(void) {
  return s_face.ok;
}

bool face_bt_alert_enabled(void) {
  return s_bt_alert;
}

static bool slot_frame_changed(uint8_t slot, bool chart_changed, bool fetched_changed,
                               bool feels_changed, bool sun_changed) {
  switch (slot) {
    case SLOT_WIND:
    case SLOT_HUMIDITY:
    case SLOT_UV:
      return chart_changed;
    case SLOT_UPDATED:
      return fetched_changed;
    case SLOT_FEELS:
      return chart_changed || fetched_changed || feels_changed;
    case SLOT_SUN:
      return sun_changed;
    default:
      return false;
  }
}

uint8_t face_set_frame(const uint8_t *data, int len) {
  if (!validate_frame(data, len)) return 0;
  BlobHash h = hash_blob(data, len);
  if (s_face.ok && hash_eq(h, s_blob_hash)) return 0;

  bool prev_ok = s_face.ok;
  uint8_t prev_theme = s_face.theme;
  bool prev_scenic = s_face.scenic;
  bool prev_plain_time = s_face.plain_time;
  uint32_t prev_fetched_at = s_face.fetched_at;
  uint32_t prev_window_end = s_face.window_end;
  int16_t prev_current_deg = s_face.current_deg;
  int8_t prev_current_feels = s_face.current_feels;
  uint8_t prev_sun_count = s_face.sun_count;
  uint32_t prev_sun_events[FACE_MAX_SUNS];
  if (prev_sun_count > 0) {
    memcpy(prev_sun_events, s_face.sun_events, prev_sun_count * sizeof(uint32_t));
  }
  char prev_place[sizeof(s_face.place)];
  memcpy(prev_place, s_face.place, sizeof(prev_place));

  unpack_valid(&s_face, data);

  bool full = !prev_ok || s_face.theme != prev_theme || s_face.scenic != prev_scenic;
  uint8_t pref_dirty = apply_prefs(s_face.top_center, s_face.top_left, s_face.bt_alert);
  bool meta_changed = full || strncmp(prev_place, s_face.place, sizeof(s_face.place)) != 0;
  BlobHash ch = hash_chart(data);
  bool chart_changed = !prev_ok || !hash_eq(ch, s_chart_hash);
  if (chart_changed) {
    prepare_frame();
    s_chart_cache_valid = false;
    s_chart_hash = ch;
  }
  save_bytes(data, len);
  s_blob_hash = h;

  if (full) return FACE_DIRTY_ALL;
  bool fetched_changed = prev_fetched_at != s_face.fetched_at;
  bool now_changed = chart_changed || fetched_changed
                     || prev_window_end != s_face.window_end
                     || prev_current_deg != s_face.current_deg;
  bool sun_changed = prev_sun_count != s_face.sun_count
                     || (s_face.sun_count > 0
                         && memcmp(prev_sun_events, s_face.sun_events,
                                   s_face.sun_count * sizeof(uint32_t)) != 0);
  bool feels_changed = prev_current_feels != s_face.current_feels;

  uint8_t mask = pref_dirty;
  if (s_face.plain_time != prev_plain_time) mask |= FACE_DIRTY_TIME;
  if (now_changed) mask |= FACE_DIRTY_CHART;
  if (meta_changed) mask |= FACE_DIRTY_META;
  if (slot_frame_changed(s_top_left, chart_changed, fetched_changed, feels_changed, sun_changed)) {
    mask |= FACE_DIRTY_STEPS;
  }
  if (slot_frame_changed(s_top_center, chart_changed, fetched_changed, feels_changed,
                         sun_changed)) {
    mask |= FACE_DIRTY_TOP_CENTER;
  }
  return mask;
}

uint8_t face_set_prefs(int packed) {
  uint8_t center = (uint8_t)(packed & 0x0F);
  uint8_t left = (uint8_t)((packed >> 4) & 0x0F);
  bool bt_alert = (packed & 0x100) != 0;
  return apply_prefs(center, left, bt_alert);
}

void face_load(void) {
  if (persist_exists(FACE_PREFS_KEY)) {
    int packed = persist_read_int(FACE_PREFS_KEY);
    uint8_t center = (uint8_t)(packed & 0x0F);
    uint8_t left = (uint8_t)((packed >> 4) & 0x0F);
    s_top_center = center < SLOT_COUNT ? center : SLOT_WIND;
    s_top_left = left < SLOT_COUNT ? left : SLOT_STEPS;
    s_bt_alert = (packed & 0x100) != 0;
  } else if (persist_exists(FACE_TOP_KEY)) {
    s_top_center = persist_read_bool(FACE_TOP_KEY) ? SLOT_UPDATED : SLOT_WIND;
  }
  if (!persist_exists(FACE_LEN_KEY)) return;
  int len = persist_read_int(FACE_LEN_KEY);
  if (len <= 0 || len > FACE_MAX_BYTES) return;
  uint8_t *buf = malloc((size_t)len);
  if (!buf) return;
  int off = 0;
  uint32_t key = FACE_DATA_KEY;
  while (off < len) {
    int n = len - off;
    if (n > FACE_CHUNK) n = FACE_CHUNK;
    int got = persist_read_data(key, buf + off, (size_t)n);
    if (got != n) {
      free(buf);
      return;
    }
    key += 1;
    off += n;
  }
  if (!validate_frame(buf, len)) {
    free(buf);
    return;
  }
  unpack_valid(&s_face, buf);
  s_blob_hash = hash_blob(buf, len);
  s_chart_hash = hash_chart(buf);
  free(buf);
  if (!persist_exists(FACE_PREFS_KEY) && !persist_exists(FACE_TOP_KEY)) {
    s_top_center = s_face.top_center;
    s_top_left = s_face.top_left;
    s_bt_alert = s_face.bt_alert;
  }
  prepare_frame();
  s_chart_cache_valid = false;
}

static void fill_rect(GContext *ctx, int x, int y, int w, int h, GColor color) {
  if (w <= 0 || h <= 0) return;
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, GRect(x, y, w, h), 0, GCornerNone);
}

static int local_seconds(int hour_index) {
  return (int)(((int64_t)s_face.window_start + (int64_t)hour_index * 3600 + s_face.utc_offset) % 86400);
}

static GSize text_size(const char *text, GFont font) {
  return graphics_text_layout_get_content_size(
      text, font, GRect(0, 0, 400, 30), GTextOverflowModeWordWrap, GTextAlignmentLeft);
}

static void draw_text(GContext *ctx, const char *text, GFont font, GRect box,
                      GTextAlignment align, GColor color) {
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, text, font, box, GTextOverflowModeTrailingEllipsis, align, NULL);
}

// The color behind the chart at screen column x: the night backdrop or the background.
static GColor backdrop_at(const Theme *t, int x) {
  int n = s_face.hour_count;
  int px = x - LAYOUT.plot.x;
  if (n == 0 || px < 0 || px >= LAYOUT.plot.w) return t->bg;
  int i = (px * n) / LAYOUT.plot.w;
  while (i > 0 && column_x(i, n, LAYOUT.plot.w) > px) i -= 1;
  while (i < n - 1 && column_x(i + 1, n, LAYOUT.plot.w) <= px) i += 1;
  return s_face.hours[i].night && !t->night_bar ? t->sky_night : t->bg;
}

// Text that sits on the chart gets a one-pixel halo in whatever color is behind it.
static void draw_halo_text(GContext *ctx, const Theme *t, const char *text, GFont font,
                           int x, int y, GSize size, GColor color) {
  static const int8_t OFFSETS[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
  GColor halo = backdrop_at(t, x + size.w / 2);
  graphics_context_set_text_color(ctx, halo);
  int k;
  for (k = 0; k < 4; k++) {
    graphics_draw_text(ctx, text, font,
                       GRect(x + OFFSETS[k][0], y + OFFSETS[k][1], size.w, size.h),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  }
  draw_text(ctx, text, font, GRect(x, y, size.w, size.h), GTextAlignmentLeft, color);
}

// Vertically centers one line of text in a box.
static void draw_fitted(GContext *ctx, const char *text, GFont font, GRect box,
                        GTextAlignment align, GColor color) {
  if (!text || !text[0] || box.size.w <= 0 || box.size.h <= 0) return;
  GSize size = graphics_text_layout_get_content_size(
      text, font, GRect(0, 0, 400, box.size.h), GTextOverflowModeWordWrap, GTextAlignmentLeft);
  if (size.h > 0 && size.h < box.size.h) {
    box.origin.y += (box.size.h - size.h) / 2;
    box.size.h = size.h;
  }
  draw_text(ctx, text, font, box, align, color);
}

// ---- Chart ----

// Night hours get a dark backdrop that runs from the sky lane down through the rain lane.
#if defined(PBL_COLOR)
#define NIGHT_FADE 3

// Dusk and dawn transition over 3 columns: a whisper of golden-hour twilight on the daylight
// edge, a half-and-half blend in the middle, and 75% night stepping into the solid band.
static void draw_night_fade_fb(GBitmap *fb, GRect fb_bounds, uint8_t night_col, uint8_t twi_col,
                               int x, int top, int bottom, int cols, int dir) {
  if (cols <= 0) return;
  int y0 = top < fb_bounds.origin.y ? fb_bounds.origin.y : top;
  int y1 = bottom > fb_bounds.origin.y + fb_bounds.size.h
           ? fb_bounds.origin.y + fb_bounds.size.h : bottom;
  int y;
  for (y = y0; y < y1; y++) {
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, y);
    int k;
    for (k = 0; k < cols; k++) {
      int cx = x + dir * k;
      if (cx < info.min_x || cx > info.max_x) continue;
      if (k == 0) {
        if (((cx | y) & 1) == 0) {
          info.data[cx] = ((y & 2) == 0) ? twi_col : night_col;
        }
      } else if (k == 1) {
        if (((cx + y) & 1) == 0) {
          info.data[cx] = night_col;
        } else if ((y & 3) == 0) {
          info.data[cx] = twi_col;
        }
      } else {
        if (((cx & y) & 1) == 0) info.data[cx] = night_col;
      }
    }
  }
}

static void draw_night_fade_ctx(GContext *ctx, GColor night_col, GColor twi_col, int x, int top,
                                int bottom, int cols, int dir) {
  if (cols <= 0) return;
  int k;
  for (k = 0; k < cols; k++) {
    int cx = x + dir * k;
    int y;
    for (y = top; y < bottom; y++) {
      if (k == 0) {
        if (((cx | y) & 1) == 0) {
          graphics_context_set_stroke_color(ctx, ((y & 2) == 0) ? twi_col : night_col);
          graphics_draw_pixel(ctx, GPoint(cx, y));
        }
      } else if (k == 1) {
        if (((cx + y) & 1) == 0) {
          graphics_context_set_stroke_color(ctx, night_col);
          graphics_draw_pixel(ctx, GPoint(cx, y));
        } else if ((y & 3) == 0) {
          graphics_context_set_stroke_color(ctx, twi_col);
          graphics_draw_pixel(ctx, GPoint(cx, y));
        }
      } else {
        if (((cx & y) & 1) == 0) {
          graphics_context_set_stroke_color(ctx, night_col);
          graphics_draw_pixel(ctx, GPoint(cx, y));
        }
      }
    }
  }
}
#endif

static void draw_night(GContext *ctx, const Theme *t) {
  int n = s_face.hour_count;
  int w = LAYOUT.plot.w;
  int bottom = LAYOUT.precip.y + LAYOUT.precip.h;
#if defined(PBL_COLOR)
  int top = LAYOUT.cloud.y;
  bool any_fade = false;
#endif
  int i = 0;
  while (i < n) {
    if (!s_face.hours[i].night) {
      i += 1;
      continue;
    }
    int j = i;
    while (j < n && s_face.hours[j].night) j += 1;
    int x0 = column_x(i, n, w);
    int x1 = column_x(j, n, w);
    int sx0 = x0 == 0 ? BLEED_X0 : LAYOUT.plot.x + x0;
    int sx1 = x1 == w ? BLEED_X1 : LAYOUT.plot.x + x1;
    if (t->night_bar) {
      fill_rect(ctx, sx0, bottom, sx1 - sx0, 2, t->sky_night);
    } else {
#if defined(PBL_COLOR)
      // Dusk and dawn fade over a few columns instead of starting with a hard edge. The
      // chart's own sides stay square (or bleed cleanly to the circular bezel).
      int fade_l = x0 > 0 ? NIGHT_FADE : 0;
      int fade_r = x1 < w ? NIGHT_FADE : 0;
      if (fade_l + fade_r > x1 - x0) fade_l = fade_r = 0;
      fill_rect(ctx, sx0 + fade_l, top, sx1 - sx0 - fade_l - fade_r, bottom - top, t->sky_night);
      if (fade_l || fade_r) any_fade = true;
#endif
    }
    i = j;
  }
#if defined(PBL_COLOR)
  if (!any_fade) return;

  // Draw all dusk/dawn fade edges under a single framebuffer capture.
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  GRect fb_bounds = fb ? gbitmap_get_bounds(fb) : GRectZero;
  uint8_t night_col = t->sky_night.argb;
  uint8_t twi_col = t->twilight.argb;
  i = 0;
  while (i < n) {
    if (!s_face.hours[i].night) {
      i += 1;
      continue;
    }
    int j = i;
    while (j < n && s_face.hours[j].night) j += 1;
    int x0 = column_x(i, n, w);
    int x1 = column_x(j, n, w);
    int fade_l = x0 > 0 ? NIGHT_FADE : 0;
    int fade_r = x1 < w ? NIGHT_FADE : 0;
    if (fade_l + fade_r <= x1 - x0) {
      if (fb) {
        draw_night_fade_fb(fb, fb_bounds, night_col, twi_col, LAYOUT.plot.x + x0, top, bottom,
                           fade_l, 1);
        draw_night_fade_fb(fb, fb_bounds, night_col, twi_col, LAYOUT.plot.x + x1 - 1, top, bottom,
                           fade_r, -1);
      } else {
        draw_night_fade_ctx(ctx, t->sky_night, t->twilight, LAYOUT.plot.x + x0, top, bottom,
                            fade_l, 1);
        draw_night_fade_ctx(ctx, t->sky_night, t->twilight, LAYOUT.plot.x + x1 - 1, top, bottom,
                            fade_r, -1);
      }
    }
    i = j;
  }
  if (fb) graphics_release_frame_buffer(ctx, fb);
#endif
}

// Advances `*idx` monotonically as px walks left to right, giving O(w + n) interpolation.
static int field_at_step(int px, int *idx, const uint8_t *base, int stride) {
  int n = s_face.hour_count;
  int i = *idx;
  while (i < n - 1 && px >= s_col_mid[i + 1]) i += 1;
  *idx = i;
  int a = base[i * stride];
  int mid = s_col_mid[i];
  if (i >= n - 1 || px <= mid) return a;
  int b = base[(i + 1) * stride];
  int next = s_col_mid[i + 1];
  if (next <= mid) return a;
  return a + ((b - a) * (px - mid)) / (next - mid);
}

// 5x5 crescent moon and 7x7 sun for clear stretches in the sky lane.
static const int8_t MOON_MARK[][2] = {
  {1, -2}, {0, -2},
  {-1, -1}, {-2, -1},
  {-2, 0},
  {-1, 1}, {-2, 1},
  {0, 2}, {1, 2}
};

static const int8_t SUN_GLYPH[][2] = {
  {0, -3},
  {-2, -2}, {2, -2},
  {-1, -1}, {0, -1}, {1, -1},
  {-3, 0}, {-1, 0}, {0, 0}, {1, 0}, {3, 0},
  {-1, 1}, {0, 1}, {1, 1},
  {-2, 2}, {2, 2},
  {0, 3}
};

static void draw_celestial(GContext *ctx, const Theme *t) {
  int n = s_face.hour_count;
  if (n == 0) return;
  int w = LAYOUT.plot.w;
  int top = LAYOUT.cloud.y;
  int lane = LAYOUT.cloud.h;
  int cy = top + lane / 2;
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_width(ctx, 1);

  // Clear night runs get pinpoint stars and a small crescent moon.
  int i = 0;
  while (i < n) {
    if (!s_face.hours[i].night || s_face.hours[i].cloud_h > 2) {
      i += 1;
      continue;
    }
    int j = i;
    while (j < n && s_face.hours[j].night && s_face.hours[j].cloud_h <= 2) j += 1;
    int x0 = LAYOUT.plot.x + column_x(i, n, w);
    int x1 = LAYOUT.plot.x + column_x(j, n, w);
    int span = x1 - x0;
    int mx = x0 + span / 2;
    int star_x0 = (i == 0 ? BLEED_X0 : x0) + 3;
    int star_x1 = (j == n ? BLEED_X1 : x1) - 3;
    graphics_context_set_stroke_color(ctx, t->muted);
    // Scatter deterministic 1px stars across the clear night stretch, away from the moon.
    int sx;
    for (sx = star_x0; sx < star_x1; sx += 7) {
      if (span >= 14 && sx >= mx - 4 && sx <= mx + 4) continue;
      int hash = (sx * 37 + i * 19) & 0x7F;
      int sy = top + 1 + (hash % (lane > 4 ? lane - 3 : 1));
      graphics_draw_pixel(ctx, GPoint(sx, sy));
    }
    if (span >= 14 && lane >= 8) {
      graphics_context_set_stroke_color(ctx, t->text);
      int k;
      for (k = 0; k < (int)ARRAY_LENGTH(MOON_MARK); k++) {
        graphics_draw_pixel(ctx, GPoint(mx + MOON_MARK[k][0], cy + MOON_MARK[k][1]));
      }
    }
    i = j;
  }

  // Clear daytime stretches show a small sun near midday.
  for (i = 0; i < n; i++) {
    if (s_face.hours[i].night || s_face.hours[i].cloud_h > 3) continue;
    int secs = local_seconds(i);
    if (secs < 0 || secs / 3600 != 12) continue;
    int sx = LAYOUT.plot.x + s_col_mid[i];
    if (sx < LAYOUT.plot.x + 4 || sx > LAYOUT.plot.x + w - 5) continue;
    graphics_context_set_stroke_color(ctx, t->accent);
    int k;
    for (k = 0; k < (int)ARRAY_LENGTH(SUN_GLYPH); k++) {
      graphics_draw_pixel(ctx, GPoint(sx + SUN_GLYPH[k][0], cy + SUN_GLYPH[k][1]));
    }
  }
}

// Clouds are a layered bank of puffs sitting on the lane floor. Each puff grows with the cover
// under it, so thin cloud is a low ripple and overcast fills the lane.
static void draw_clouds(GContext *ctx, const Theme *t) {
  if (s_face.hour_count == 0) return;
  int w = LAYOUT.plot.w;
  int lane = LAYOUT.cloud.h;
  int floor_y = LAYOUT.cloud.y + lane;
  int max_r = lane / 2;
  int step = 5;
  // Puff sizes cycle through this pattern so the top edge billows instead of running flat.
  static const int8_t BILLOW[] = {0, -2, -1, -3, 0, -1, -2};
  int pass;
  graphics_context_set_antialiased(ctx, true);
#if defined(PBL_COLOR)
  // Pass -1 adds a soft darker cloud bank slightly offset behind the foreground puffs.
  int start_pass = -1;
#else
  int start_pass = 0;
#endif
  for (pass = start_pass; pass < 2; pass++) {
    int sx;
    int k = 0;
    int idx = 0;
    GColor col = pass < 0 ? t->cloud_back : (pass == 0 ? t->cloud_rim : t->sky_cloud);
    graphics_context_set_fill_color(ctx, col);
    for (sx = BLEED_X0; sx < BLEED_X1; sx += step, k++) {
      int px = sx - LAYOUT.plot.x;
      if (px < 0) px = 0;
      else if (px >= w) px = w - 1;
      int c = field_at_step(px, &idx, &s_face.hours[0].cloud_h, sizeof(FaceHour));
      int r = (c * max_r + lane / 2) / lane;
      if (r >= 3) r += BILLOW[k % (int)ARRAY_LENGTH(BILLOW)];
      if (r < 2) continue;
      int ox = pass < 0 ? 2 : 0;
      int oy = pass < 0 ? -1 : 0;
      // Keep each puff inside the chart's bleed width.
      int x = sx + ox;
      if (x < BLEED_X0 + r) x = BLEED_X0 + r;
      if (x > BLEED_X1 - 1 - r) x = BLEED_X1 - 1 - r;
      int y = floor_y - r + oy;
      if (y - r < LAYOUT.cloud.y) y = LAYOUT.cloud.y + r;
      int rr = pass <= 0 ? r : r - 1;
      if (rr < 1) continue;
      graphics_fill_circle(ctx, GPoint(x, y), (uint16_t)rr);
      // Square off the bottom half so the bank sits flat on the floor.
      int left = x - rr;
      int right = x + rr;
      if (left < BLEED_X0) left = BLEED_X0;
      if (right > BLEED_X1 - 1) right = BLEED_X1 - 1;
      if (pass != 0 && right >= left) {
        graphics_fill_rect(ctx, GRect(left, y, right - left + 1, floor_y - y), 0, GCornerNone);
      }
    }
  }
}

// Clear sky shows stars/moon at night and a noon sun by day; clouds layer naturally on top.
static void draw_sky(GContext *ctx, const Theme *t) {
  draw_celestial(ctx, t);
  draw_clouds(ctx, t);
}

// Fixed-point Catmull-Rom interpolation across 4 hourly temperature rows (u in 0..256).
static int catmull_rom(int p0, int p1, int p2, int p3, int u) {
  int32_t u2 = ((int32_t)u * u) >> 8;
  int32_t u3 = (u2 * u) >> 8;
  int32_t a0 = 2 * p1;
  int32_t a1 = -p0 + p2;
  int32_t a2 = 2 * p0 - 5 * p1 + 4 * p2 - p3;
  int32_t a3 = -p0 + 3 * p1 - 3 * p2 + p3;
  int y = (int)((a0 * 256 + a1 * u + a2 * u2 + a3 * u3 + 256) >> 9);
  if (y < 0) y = 0;
  if (y > LAYOUT.plot.h - 1) y = LAYOUT.plot.h - 1;
  return y;
}

// Row of the line at pixel column px, advancing `*idx` monotonically. Today's curve uses
// Catmull-Rom smoothing; yesterday's reference edge interpolates linearly.
static int row_at_step(int px, int *idx, bool prev, bool *known) {
  int n = s_face.hour_count;
  int i = *idx;
  while (i < n - 1 && px >= s_col_mid[i + 1]) i += 1;
  *idx = i;
  int a = prev ? s_face.hours[i].prev_y : s_face.hours[i].temp_y;
  if (prev && a == FACE_NO_ROW) {
    *known = false;
    return 0;
  }
  *known = true;
  int mid = s_col_mid[i];
  if (i >= n - 1 || px <= mid) return a;
  int b = prev ? s_face.hours[i + 1].prev_y : s_face.hours[i + 1].temp_y;
  if (prev && b == FACE_NO_ROW) return a;
  int next = s_col_mid[i + 1];
  if (next <= mid) return a;
  if (prev) return a + ((b - a) * (px - mid)) / (next - mid);
  int p0 = s_face.hours[i > 0 ? i - 1 : i].temp_y;
  int p3 = s_face.hours[i + 2 < n ? i + 2 : i + 1].temp_y;
  int u = ((px - mid) * 256) / (next - mid);
  return catmull_rom(p0, a, b, p3, u);
}

static int row_at(int px, bool prev, bool *known) {
  int idx = 0;
  return row_at_step(px, &idx, prev, known);
}

static inline void fb_put_pixel(GBitmapDataRowInfo row, int x, uint8_t color) {
#if defined(PBL_BW)
  uint8_t mask = (uint8_t)(1u << (x & 7));
  if (color == GColorWhiteARGB8) {
    row.data[x >> 3] |= mask;
  } else {
    row.data[x >> 3] &= (uint8_t)~mask;
  }
#else
  row.data[x] = color;
#endif
}

// Delicate dithered horizon wash beneath the temperature curve so the line reads as a landscape.
static __attribute__((noinline)) void draw_horizon_wash(GContext *ctx, const Theme *t) {
  if (s_face.hour_count == 0) return;
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return;
  GRect fb_bounds = gbitmap_get_bounds(fb);
#if !defined(PBL_ROUND)
  uint8_t *fb_data = gbitmap_get_data(fb);
  uint16_t fb_stride = gbitmap_get_bytes_per_row(fb);
  int fb_x0 = fb_bounds.origin.x;
  int fb_x1 = fb_bounds.origin.x + fb_bounds.size.w - 1;
#endif
  int fb_y0 = fb_bounds.origin.y;
  int fb_y1 = fb_bounds.origin.y + fb_bounds.size.h;
#if defined(PBL_BW)
  int depth = 10;
#elif FACE_LARGE_SCREEN
  int depth = 18;
#else
  int depth = 14;
#endif
  uint8_t color = t->wash.argb;
  int plot_h = LAYOUT.plot.h;
  int x;
  int idx = 0;
  for (x = BLEED_X0; x < BLEED_X1; x++) {
    int px = x - LAYOUT.plot.x;
    if (px < 0) px = 0;
    else if (px >= LAYOUT.plot.w) px = LAYOUT.plot.w - 1;
    bool known;
    int line_y = row_at_step(px, &idx, false, &known);
    int y_end = line_y + depth;
    if (y_end > plot_h) y_end = plot_h;
    int y;
    for (y = line_y + 2; y < y_end; y++) {
      int sy = LAYOUT.plot.y + y;
      if (sy < fb_y0 || sy >= fb_y1) continue;
      bool on;
#if defined(PBL_BW)
      // Airy 12.5% woodblock stipple on 1-bit screens so low-temp labels stay razor sharp.
      on = (sy & 1) == 0 && ((x & 3) == ((sy & 2) ? 2 : 0));
#else
      int d = y - line_y;
      if (d <= depth / 2) {
        on = ((x & 1) == 0) && ((sy & 1) == 0);
      } else {
        on = (sy & 1) == 0 && ((x & 3) == ((sy & 2) ? 2 : 0));
      }
#endif
      if (!on) continue;
#if defined(PBL_ROUND)
      GBitmapDataRowInfo row = gbitmap_get_data_row_info(fb, sy);
      if (x >= row.min_x && x <= row.max_x) fb_put_pixel(row, x, color);
#else
      if (x >= fb_x0 && x <= fb_x1) {
        GBitmapDataRowInfo row = {.data = fb_data + sy * fb_stride, .min_x = fb_x0, .max_x = fb_x1};
        fb_put_pixel(row, x, color);
      }
#endif
    }
  }
  graphics_release_frame_buffer(ctx, fb);
}

// Shade between today and yesterday at the same hour: warm where today is warmer, cool where colder.
// Marked noinline so its local row cache never inflates face_paint()'s stack frame while
// PebbleOS text layout calls run on 2KB-stack platforms.
static __attribute__((noinline)) void draw_fronts(GContext *ctx, const Theme *t) {
  if (s_face.hour_count == 0) return;
  int px;
  int idx = 0;
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (fb) {
    GRect fb_bounds = gbitmap_get_bounds(fb);
    int plot_h = LAYOUT.plot.h;
#if defined(PBL_ROUND)
    GBitmapDataRowInfo rows[80];
    if (plot_h > (int)ARRAY_LENGTH(rows)) plot_h = (int)ARRAY_LENGTH(rows);
    int ry;
    for (ry = 0; ry < plot_h; ry++) {
      int sy = LAYOUT.plot.y + ry;
      if (sy >= fb_bounds.origin.y && sy < fb_bounds.origin.y + fb_bounds.size.h) {
        rows[ry] = gbitmap_get_data_row_info(fb, sy);
      } else {
        rows[ry].data = NULL;
        rows[ry].min_x = 1;
        rows[ry].max_x = 0;
      }
    }
#else
    uint8_t *fb_data = gbitmap_get_data(fb);
    uint16_t fb_stride = gbitmap_get_bytes_per_row(fb);
    int fb_y0 = fb_bounds.origin.y;
    int fb_y1 = fb_bounds.origin.y + fb_bounds.size.h;
    int fb_x0 = fb_bounds.origin.x;
    int fb_x1 = fb_bounds.origin.x + fb_bounds.size.w - 1;
#endif
    for (px = BLEED_X0; px < BLEED_X1; px++) {
      int x = px;
      int cpx = x - LAYOUT.plot.x;
      if (cpx < 0) cpx = 0;
      else if (cpx >= LAYOUT.plot.w) cpx = LAYOUT.plot.w - 1;
      bool known_now;
      bool known_prev;
      int now_y = row_at_step(cpx, &idx, false, &known_now);
      int prev_y = row_at_step(cpx, &idx, true, &known_prev);
      if (!known_prev) continue;
      int y0;
      int y1;
      bool striped = false;
      uint8_t color;
      if (prev_y > now_y + 1) {
        color = t->warmer.argb;
        y0 = now_y;
        y1 = prev_y;
      } else if (now_y > prev_y + 1) {
        color = t->colder.argb;
        y0 = prev_y;
        y1 = now_y;
        striped = t->striped_colder;
      } else {
        continue;
      }
      if (y0 < -1) y0 = -1;
      if (y1 > plot_h) y1 = plot_h;
      int y;
      int step = 1;
      y = y0 + 1;
#if defined(PBL_BW)
      step = 2;
      if (striped) {
        // Every other row: crisp horizontal scanlines for colder fronts.
        if ((LAYOUT.plot.y + y) & 1) y += 1;
      } else {
        // 50% checkerboard for warmer fronts so it contrasts cleanly against the solid line.
        if (((x + LAYOUT.plot.y + y) & 1) != 0) y += 1;
      }
#else
      if (striped || (x & 1) != 0) {
        // Every other screen row (`(LAYOUT.plot.y + y) & 1 == 0`).
        step = 2;
        if ((LAYOUT.plot.y + y) & 1) y += 1;
      }
#endif
      for (; y < y1; y += step) {
#if defined(PBL_ROUND)
        if (rows[y].data && x >= rows[y].min_x && x <= rows[y].max_x) {
          fb_put_pixel(rows[y], x, color);
        }
#else
        int sy = LAYOUT.plot.y + y;
        if (sy >= fb_y0 && sy < fb_y1 && x >= fb_x0 && x <= fb_x1) {
          GBitmapDataRowInfo row = {.data = fb_data + sy * fb_stride, .min_x = fb_x0, .max_x = fb_x1};
          fb_put_pixel(row, x, color);
        }
#endif
      }
    }
    graphics_release_frame_buffer(ctx, fb);
    return;
  }

  graphics_context_set_antialiased(ctx, false);
  for (px = BLEED_X0; px < BLEED_X1; px++) {
    int x = px;
    int cpx = x - LAYOUT.plot.x;
    if (cpx < 0) cpx = 0;
    else if (cpx >= LAYOUT.plot.w) cpx = LAYOUT.plot.w - 1;
    bool known_now;
    bool known_prev;
    int now_y = row_at_step(cpx, &idx, false, &known_now);
    int prev_y = row_at_step(cpx, &idx, true, &known_prev);
    if (!known_prev) continue;
    int y0;
    int y1;
    bool striped = false;
    if (prev_y > now_y + 1) {
      graphics_context_set_stroke_color(ctx, t->warmer);
      y0 = now_y;
      y1 = prev_y;
    } else if (now_y > prev_y + 1) {
      graphics_context_set_stroke_color(ctx, t->colder);
      y0 = prev_y;
      y1 = now_y;
      striped = t->striped_colder;
    } else {
      continue;
    }
    // Three pixels of every four: dense enough to hold its color on the reflective panel,
    // open enough that the line stays on top.
    int y;
    if (striped) {
      // Every other row, so colder reads as horizontal lines rather than a checker.
      for (y = y0 + 1; y < y1; y++) {
        if (((LAYOUT.plot.y + y) & 1) == 0) graphics_draw_pixel(ctx, GPoint(x, LAYOUT.plot.y + y));
      }
      continue;
    }
    for (y = y0 + 1; y < y1; y++) {
      int sy = LAYOUT.plot.y + y;
#if defined(PBL_BW)
      if (((x + sy) & 1) == 0) graphics_draw_pixel(ctx, GPoint(x, sy));
#else
      if ((x & sy & 1) == 0) graphics_draw_pixel(ctx, GPoint(x, sy));
#endif
    }
  }
}

// Which of the five thermal bands a temperature falls in, judged in Fahrenheit: freezing
// below 32, cool below 50, mild below 70, warm below 85, and hot from there.
static int thermal_band(int deg) {
  int f = s_face.metric ? (deg * 9) / 5 + 32 : deg;
  if (f < 32) return 0;
  if (f < 50) return 1;
  if (f < 70) return 2;
  if (f < 85) return 3;
  return 4;
}

// The line takes its color from how warm each stretch is (or, in mono, its width).
static void set_thermal_stroke_band(GContext *ctx, const Theme *t, int band) {
  graphics_context_set_stroke_color(ctx, t->thermal[band]);
  if (t->thermal_width) {
    graphics_context_set_stroke_width(ctx, band == 0 ? 2 : (band >= 3 ? 4 : 3));
  } else {
    graphics_context_set_stroke_width(ctx, 3);
  }
}

static void draw_line(GContext *ctx, const Theme *t) {
  int n = s_face.hour_count;
  int i;
  if (n < 2) return;
  graphics_context_set_antialiased(ctx, true);
  int prev_band = -1;
#if defined(PBL_ROUND)
  {
    int first_band = thermal_band(s_face.hours[0].deg);
    set_thermal_stroke_band(ctx, t, first_band);
    prev_band = first_band;
    int fy = LAYOUT.plot.y + s_face.hours[0].temp_y;
    graphics_draw_line(ctx, GPoint(BLEED_X0, fy), GPoint(LAYOUT.plot.x + s_col_mid[0], fy));
  }
#endif
  for (i = 0; i < n - 1; i++) {
    int band = thermal_band((s_face.hours[i].deg + s_face.hours[i + 1].deg) / 2);
    if (band != prev_band) {
      set_thermal_stroke_band(ctx, t, band);
      prev_band = band;
    }
    int x0 = s_col_mid[i];
    int x1 = s_col_mid[i + 1];
    int p0 = s_face.hours[i > 0 ? i - 1 : i].temp_y;
    int p1 = s_face.hours[i].temp_y;
    int p2 = s_face.hours[i + 1].temp_y;
    int p3 = s_face.hours[i + 2 < n ? i + 2 : i + 1].temp_y;
    int steps = (x1 - x0 >= 4) ? 4 : 1;
    int lx = LAYOUT.plot.x + x0;
    int ly = LAYOUT.plot.y + p1;
    int s;
    for (s = 1; s <= steps; s++) {
      int nx = LAYOUT.plot.x + x0 + ((x1 - x0) * s) / steps;
      int ny = LAYOUT.plot.y + (s == steps ? p2 : catmull_rom(p0, p1, p2, p3, (s * 256) / steps));
      graphics_draw_line(ctx, GPoint(lx, ly), GPoint(nx, ny));
      lx = nx;
      ly = ny;
    }
  }
#if defined(PBL_ROUND)
  {
    int last_band = thermal_band(s_face.hours[n - 1].deg);
    if (last_band != prev_band) set_thermal_stroke_band(ctx, t, last_band);
    int ly = LAYOUT.plot.y + s_face.hours[n - 1].temp_y;
    graphics_draw_line(ctx, GPoint(LAYOUT.plot.x + s_col_mid[n - 1], ly), GPoint(BLEED_X1 - 1, ly));
  }
#endif
  graphics_context_set_stroke_width(ctx, 1);
}

// The hour of the forecast that contains now, or -1 when now is outside the window.
static int hour_now(time_t now) {
  int64_t now64 = (int64_t)now;
  int64_t start = (int64_t)s_face.window_start;
  if (!s_face.ok || s_face.hour_count == 0 || now64 < start) return -1;
  int64_t i = (now64 - start) / 3600;
  return i < s_face.hour_count ? (int)i : -1;
}

static bool reading_fresh(time_t now) {
  int64_t now64 = (int64_t)now;
  int64_t fetched = (int64_t)s_face.fetched_at;
  return now64 >= fetched - 600 && now64 - fetched <= 3600;
}

// The temperature to show now: the phone's reading while it is under an hour old, then the
// forecast for the current hour, so the face stays right when the phone stops refreshing.
// Only when now has run past the whole forecast is the old reading shown, grayed.
static int temp_now(time_t now, bool *stale) {
  *stale = false;
  if (!s_face.ok) return FACE_NO_DEG;
  if (s_face.current_deg != FACE_NO_DEG && reading_fresh(now)) return s_face.current_deg;
  int i = hour_now(now);
  if (i >= 0) return s_face.hours[i].deg;
  *stale = true;
  return s_face.current_deg;
}

// The x of now on the chart, or -1 when now is outside the forecast window.
static int now_px(time_t now) {
  if (!s_face.ok || s_face.window_end <= s_face.window_start) return -1;
  int64_t now64 = (int64_t)now;
  if (now64 < (int64_t)s_face.window_start || now64 >= (int64_t)s_face.window_end) return -1;
  int64_t span = (int64_t)s_face.window_end - (int64_t)s_face.window_start;
  return (int)(((now64 - (int64_t)s_face.window_start) * LAYOUT.plot.w) / span);
}

// Whether day `i`'s name, cut to `name_len` letters, fits beside its high in the column.
static bool day_name_fits(int i, int name_len) {
  FaceDay day = s_face.days[i];
  if (day.wday > 6) return true;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont bold = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  char name[6];
  char max[8];
  snprintf(name, sizeof(name), "%.*s", name_len, WEEKDAYS[day.wday]);
  snprintf(max, sizeof(max), "%d", day.max_deg);
  return text_size(name, font).w + 2 + text_size(max, bold).w <= day.span - 3;
}

// With several days on screen every day is named alike: in full when all of them fit, else
// cut to two letters or one, else not at all. Dropping only the names that do not fit would
// leave a high beside the day before's label, where it reads as that day's.
static int day_name_len(void) {
  if (s_face.day_count <= 1) return 0;
  int len;
  for (len = 3; len > 0; len--) {
    int i;
    for (i = 0; i < s_face.day_count; i++) {
      if (!day_name_fits(i, len)) break;
    }
    if (i == s_face.day_count) return len;
  }
  return 0;
}

static void layout_day_label(int i, int name_len, DayLabel *out) {
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont bold = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  FaceDay day = s_face.days[i];
  int span = day.span - 3;
  int gap = 2;
  memset(out, 0, sizeof(*out));
  snprintf(out->max, sizeof(out->max), "%d", day.max_deg);
  snprintf(out->min, sizeof(out->min), "%d", day.min_deg);
  out->max_size = text_size(out->max, bold);
  out->min_size = text_size(out->min, bold);
  // Names are in a quieter color than the highs.
  if (name_len > 0 && day.wday <= 6) {
    snprintf(out->name, sizeof(out->name), "%.*s", name_len, WEEKDAYS[day.wday]);
    out->name_size = text_size(out->name, font);
  }
  out->x = LAYOUT.plot.x + day.x + 3;
  out->max_x = out->name_size.w > 0 ? out->x + out->name_size.w + gap : out->x;
  out->show_max = out->max_size.w > 0 && out->max_x + out->max_size.w <= out->x + span;
  out->show_min = out->min_size.w > 0 && out->min_size.w <= span;
}

static void prepare_frame(void) {
  int n = s_face.hour_count;
  int w = LAYOUT.plot.w;
  int i;
  for (i = 0; i < n; i++) {
    s_col_mid[i] = (int16_t)column_mid(i, n, w);
  }
  int name_len = day_name_len();
  for (i = 0; i < s_face.day_count; i++) {
    layout_day_label(i, name_len, &s_day_labels[i]);
  }
}

#define LABEL_TOP_Y (LAYOUT.plot.y - 3)

static int label_bottom_y(const DayLabel *label) {
  return LAYOUT.plot.y + LAYOUT.plot.h - label->min_size.h;
}

// Whether a rectangle touches any day label's ink, which sits about 4 to 14 pixels into
// each 14-point text box.
static bool hits_day_label(GRect r) {
  int i;
  for (i = 0; i < s_face.day_count; i++) {
    const DayLabel *label = &s_day_labels[i];
    int top_x1 = label->show_max ? label->max_x + label->max_size.w : label->x + label->name_size.w;
    if (top_x1 > label->x && r.origin.x < top_x1 + 1 && r.origin.x + r.size.w > label->x - 1 &&
        r.origin.y < LABEL_TOP_Y + 15 && r.origin.y + r.size.h > LABEL_TOP_Y + 3) {
      return true;
    }
    int by = label_bottom_y(label);
    if (label->show_min && r.origin.x < label->x + label->min_size.w + 1 &&
        r.origin.x + r.size.w > label->x - 1 && r.origin.y < by + 15 && r.origin.y + r.size.h > by + 3) {
      return true;
    }
  }
  return false;
}

static void draw_day_labels(GContext *ctx, const Theme *t) {
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  // Highs and lows are bold so they hold up against the night bands and shading.
  GFont bold = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  int i;
  for (i = 0; i < s_face.day_count; i++) {
    const DayLabel *label = &s_day_labels[i];
    if (label->name_size.w > 0) {
      draw_halo_text(ctx, t, label->name, font, label->x, LABEL_TOP_Y, label->name_size, t->muted);
    }
    if (label->show_max) {
      draw_halo_text(ctx, t, label->max, bold, label->max_x, LABEL_TOP_Y, label->max_size, t->text);
    }
    if (label->show_min) {
      draw_halo_text(ctx, t, label->min, bold, label->x, label_bottom_y(label), label->min_size,
                     t->text);
    }
  }
}

// The current temperature rides the line in a small tag at now, filled with the line's color
// there. It sits above the marker, or below it when the line runs near the top.
static void draw_now_tag(GContext *ctx, const Theme *t, int x, int y, time_t now) {
  bool stale;
  int deg = temp_now(now, &stale);
  if (deg == FACE_NO_DEG) return;
  char text[12];
  snprintf(text, sizeof(text), "%d\xc2\xb0", deg);
#if FACE_LARGE_SCREEN
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  GSize size = text_size(text, font);
  int pad_x = 4;
  int w = size.w + 8;
  int h = 15;
  int text_dy = -4;
  int text_h = 20;
#else
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  GSize size = text_size(text, font);
  int pad_x = 3;
  int w = size.w + 6;
  int h = 13;
  int text_dy = -2;
  int text_h = 16;
#endif
  // Try above the marker, then below, then to the right and left of it, and take the first
  // spot that stays in the chart and clear of the day labels.
  int cand_x[4] = {x - w / 2, x - w / 2, x + 9, x - 9 - w};
  int cand_y[4] = {y - 8 - h, y + 8, y - h / 2, y - h / 2};
  int tx = cand_x[0];
  int ty = cand_y[0];
  int k;
  for (k = 0; k < 4; k++) {
    int cx = cand_x[k];
    int cy = cand_y[k];
    if (cx < LAYOUT.plot.x) cx = LAYOUT.plot.x;
    if (cx + w > LAYOUT.plot.x + LAYOUT.plot.w) cx = LAYOUT.plot.x + LAYOUT.plot.w - w;
    if (cy < LAYOUT.plot.y - 2 || cy + h > LAYOUT.plot.y + LAYOUT.plot.h) continue;
    if (hits_day_label(GRect(cx, cy, w, h))) continue;
    tx = cx;
    ty = cy;
    break;
  }
  if (k == 4) {
    if (tx < LAYOUT.plot.x) tx = LAYOUT.plot.x;
    if (tx + w > LAYOUT.plot.x + LAYOUT.plot.w) tx = LAYOUT.plot.x + LAYOUT.plot.w - w;
    if (ty < LAYOUT.plot.y - 2) ty = y + 8;
  }
  GColor fill = stale ? t->muted : t->thermal[thermal_band(deg)];
  graphics_context_set_antialiased(ctx, true);
  // A ring in the background color keeps the tag apart from the line and shading behind it.
  graphics_context_set_fill_color(ctx, backdrop_at(t, tx + w / 2));
  graphics_fill_rect(ctx, GRect(tx - 1, ty - 1, w + 2, h + 2), 5, GCornersAll);
  graphics_context_set_fill_color(ctx, fill);
  graphics_fill_rect(ctx, GRect(tx, ty, w, h), 4, GCornersAll);
  draw_text(ctx, text, font, GRect(tx + pad_x, ty + text_dy, size.w + 2, text_h),
            GTextAlignmentLeft, t->bg);
}

// Gently veils past hours (left of `now`) with a 25% ordered dither in the background color
// so the upcoming forecast stands out visually without invalidating the static chart cache.
static __attribute__((noinline)) void fade_past(GContext *ctx, const Theme *t, int px) {
  if (px <= 1) return;
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return;
  GRect fb_bounds = gbitmap_get_bounds(fb);
#if !defined(PBL_ROUND)
  uint8_t *fb_data = gbitmap_get_data(fb);
  uint16_t fb_stride = gbitmap_get_bytes_per_row(fb);
  int fb_x0 = fb_bounds.origin.x;
  int fb_x1 = fb_bounds.origin.x + fb_bounds.size.w - 1;
#endif
  int fb_y0 = fb_bounds.origin.y;
  int fb_y1 = fb_bounds.origin.y + fb_bounds.size.h;
  int x_start = BLEED_X0;
  int x_end = LAYOUT.plot.x + px;
  int y_start = LAYOUT.cloud.y;
  int y_end = LAYOUT.precip.y + LAYOUT.precip.h;
  if (y_start < fb_y0) y_start = fb_y0;
  if (y_end > fb_y1) y_end = fb_y1;
  uint8_t bg = t->bg.argb;
  int y;
  for (y = y_start; y < y_end; y++) {
    if ((y & 1) == 0) continue;
#if defined(PBL_ROUND)
    GBitmapDataRowInfo row = gbitmap_get_data_row_info(fb, y);
    int x0 = x_start > row.min_x ? x_start : row.min_x;
    int x1 = x_end - 1 < row.max_x ? x_end - 1 : row.max_x;
#else
    GBitmapDataRowInfo row = {.data = fb_data + y * fb_stride, .min_x = fb_x0, .max_x = fb_x1};
    int x0 = x_start > fb_x0 ? x_start : fb_x0;
    int x1 = x_end - 1 < fb_x1 ? x_end - 1 : fb_x1;
#endif
    if ((x0 & 1) == 0) x0 += 1;
    int x;
    for (x = x0; x <= x1; x += 2) {
      fb_put_pixel(row, x, bg);
    }
  }
  graphics_release_frame_buffer(ctx, fb);
}

static void draw_now(GContext *ctx, const Theme *t, time_t now) {
  int px = now_px(now);
  if (px < 0) return;
  int x = LAYOUT.plot.x + px;
  int y0 = LAYOUT.cloud.y + LAYOUT.cloud.h;
  int y1 = LAYOUT.precip.y + LAYOUT.precip.h;
#if defined(PBL_BW)
  // On 1-bit displays, a dotted hairline keeps the now marker distinct from solid strokes.
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_color(ctx, t->muted);
  int ny;
  for (ny = y0; ny < y1; ny += 2) {
    graphics_draw_pixel(ctx, GPoint(x, ny));
  }
#else
  // A solid hairline in the muted tone: a dotted one breaks up on the reflective panel.
  fill_rect(ctx, x, y0, 1, y1 - y0, t->muted);
#endif
  bool known;
  int y = LAYOUT.plot.y + row_at(px, false, &known);
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, t->accent);
  graphics_fill_circle(ctx, GPoint(x, y), 5);
  graphics_context_set_fill_color(ctx, t->bg);
  graphics_fill_circle(ctx, GPoint(x, y), 2);
  draw_now_tag(ctx, t, x, y, now);
}

static void draw_hour_labels(GContext *ctx, const Theme *t) {
  if (s_face.hour_count == 0 || s_face.hour_count > 24) return;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  bool h24 = clock_is_24h_style();
  int n = s_face.hour_count;
  int i;
  for (i = 0; i < n; i++) {
    int hour = local_seconds(i) / 3600;
    if (local_seconds(i) < 0 || (hour != 6 && hour != 12 && hour != 18)) continue;
    char text[6];
    if (h24) {
      snprintf(text, sizeof(text), "%d", hour);
    } else {
      snprintf(text, sizeof(text), "%d%s", hour == 12 ? 12 : hour % 12, hour < 12 ? "a" : "p");
    }
    GSize size = text_size(text, font);
    int x = LAYOUT.plot.x + s_col_mid[i] - size.w / 2;
    draw_halo_text(ctx, t, text, font, x, LAYOUT.plot.y + LAYOUT.plot.h - size.h, size, t->muted);
  }
}

// Barbs go every few hours: the smallest step that divides a day and leaves room between them.
static int wind_step_hours(void) {
  static const int STEPS[] = {1, 2, 3, 4, 6, 8, 12, 24};
  int n = s_face.hour_count;
  int k;
  for (k = 0; k < (int)ARRAY_LENGTH(STEPS); k++) {
    if (STEPS[k] * LAYOUT.plot.w >= 17 * n) return STEPS[k];
  }
  return 24;
}

// ---- Wind barbs ----
//
// A barb's staff points to where the wind comes from, and the feathers at its far end give the
// speed in knots: a half feather is 5, a full one 10 and a filled pennant 50. Calm is a small
// ring. Directions snap to eight compass points so every stroke is horizontal, vertical or a
// true diagonal, which lands on whole pixels with no antialiasing blur.

#define BARB_MAX_PX 80

typedef struct {
  int8_t x;
  int8_t y;
} BarbPx;

typedef struct {
  BarbPx px[BARB_MAX_PX];
  int count;
} Barb;

// Unit steps for N, NE, E, SE, S, SW, W and NW, with y growing downward.
static const int8_t DIR8[8][2] = {
  {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}
};

static void barb_put(Barb *b, int x, int y) {
  int k;
  for (k = 0; k < b->count; k++) {
    if (b->px[k].x == x && b->px[k].y == y) return;
  }
  if (b->count < BARB_MAX_PX) {
    b->px[b->count].x = (int8_t)x;
    b->px[b->count].y = (int8_t)y;
    b->count += 1;
  }
}

static void barb_line(Barb *b, int x0, int y0, int x1, int y1) {
  int dx = x1 > x0 ? x1 - x0 : x0 - x1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0;
  int sx = x0 < x1 ? 1 : -1;
  int sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  while (true) {
    barb_put(b, x0, y0);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

// Builds a barb around the origin for compass octant 0..7 (N, NE, E, SE, S, SW, W, NW).
static void build_barb(Barb *b, int oct, int knots) {
  b->count = 0;
  int k5 = ((knots + 2) / 5) * 5;
  if (k5 < 5) {
    static const int8_t RING[12][2] = {
      {-1, -2}, {0, -2}, {1, -2}, {2, -1}, {2, 0}, {2, 1},
      {1, 2}, {0, 2}, {-1, 2}, {-2, 1}, {-2, 0}, {-2, -1}
    };
    int k;
    for (k = 0; k < 12; k++) barb_put(b, RING[k][0], RING[k][1]);
    return;
  }
  if (k5 > 95) k5 = 95;
  oct &= 7;
  const int8_t *sv = DIR8[oct];
  // Feathers sit on the left of the staff as seen looking downwind and slant toward its tip,
  // about 63 degrees off a straight staff and 72 off a diagonal one, near the 70 used on
  // weather maps. Both slopes are 2:1, which steps cleanly across whole pixels.
  const int8_t *pv = DIR8[(oct + 2) % 8];
  bool staff_diag = (oct & 1) != 0;
  int staff = staff_diag ? 6 : 8;
  int fx = staff_diag ? 3 * pv[0] + sv[0] : 4 * pv[0] + 2 * sv[0];
  int fy = staff_diag ? 3 * pv[1] + sv[1] : 4 * pv[1] + 2 * sv[1];
  int hx = fx / 2;
  int hy = fy / 2;
  int gap = 2;
  barb_line(b, 0, 0, sv[0] * staff, sv[1] * staff);
  int pos = staff;
  int n50 = k5 / 50;
  int n10 = (k5 % 50) / 10;
  int n5 = (k5 % 10) ? 1 : 0;
  // A lone half feather sits one step in from the tip, so it is not mistaken for a full one.
  if (n50 == 0 && n10 == 0) pos -= gap;
  int k;
  for (k = 0; k < n50 && pos >= gap; k++) {
    int tx = sv[0] * pos + fx;
    int ty = sv[1] * pos + fy;
    int j;
    for (j = 0; j <= gap; j++) barb_line(b, sv[0] * (pos - j), sv[1] * (pos - j), tx, ty);
    pos -= gap + 1;
  }
  for (k = 0; k < n10 && pos >= 1; k++) {
    barb_line(b, sv[0] * pos, sv[1] * pos, sv[0] * pos + fx, sv[1] * pos + fy);
    pos -= gap;
  }
  if (n5 && pos >= 1) {
    barb_line(b, sv[0] * pos, sv[1] * pos, sv[0] * pos + hx, sv[1] * pos + hy);
  }
}

// Draws a barb with its bounding box centered on (cx, cy).
static __attribute__((noinline)) void draw_barb(GContext *ctx, int cx, int cy, int oct, int knots,
                                                GColor color) {
  Barb b;
  build_barb(&b, oct, knots);
  if (b.count == 0) return;
  int minx = b.px[0].x, maxx = b.px[0].x, miny = b.px[0].y, maxy = b.px[0].y;
  int k;
  for (k = 1; k < b.count; k++) {
    if (b.px[k].x < minx) minx = b.px[k].x;
    if (b.px[k].x > maxx) maxx = b.px[k].x;
    if (b.px[k].y < miny) miny = b.px[k].y;
    if (b.px[k].y > maxy) maxy = b.px[k].y;
  }
  int ox = cx - (minx + maxx) / 2;
  int oy = cy - (miny + maxy) / 2;
  graphics_context_set_stroke_color(ctx, color);
  for (k = 0; k < b.count; k++) graphics_draw_pixel(ctx, GPoint(ox + b.px[k].x, oy + b.px[k].y));
}

// Knots from the hour's speed, which is mph with Fahrenheit and km/h with Celsius.
static int hour_knots(const FaceHour *hour) {
  if (hour->wind_speed == FACE_NO_SPEED) return -1;
  if (s_face.metric) return (hour->wind_speed * 54 + 50) / 100;
  return (hour->wind_speed * 869 + 500) / 1000;
}

// The wind lane: speed is a soft area rising from the floor, and barbs every few hours give
// direction and speed.
static void draw_wind(GContext *ctx, const Theme *t) {
  int n = s_face.hour_count;
  if (n == 0) return;
  int w = LAYOUT.plot.w;
  int top = LAYOUT.wind.y;
  int floor_y = LAYOUT.wind.y + LAYOUT.wind.h;
  int px;
  int idx = 0;
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_width(ctx, 1);
  // A plain area with no edge line, so nothing crosses the barbs drawn over it.
  graphics_context_set_stroke_color(ctx, t->wind);
  for (px = BLEED_X0; px < BLEED_X1; px++) {
    int x = px;
    int cpx = x - LAYOUT.plot.x;
    if (cpx < 0) cpx = 0;
    else if (cpx >= w) cpx = w - 1;
    int h = field_at_step(cpx, &idx, &s_face.hours[0].wind_h, sizeof(FaceHour));
    if (h <= 0) continue;
    if (h > LAYOUT.wind.h) h = LAYOUT.wind.h;
#if defined(PBL_BW)
    // On 1-bit displays, stipple the wind area at 25% density so solid barbs read clearly over it.
    if ((x & 1) == 0) {
      int wy;
      for (wy = floor_y - h; wy < floor_y; wy++) {
        if ((wy & 1) == 0) graphics_draw_pixel(ctx, GPoint(x, wy));
      }
    }
#else
    graphics_draw_line(ctx, GPoint(x, floor_y - h), GPoint(x, floor_y - 1));
#endif
  }

  int step = wind_step_hours();
  int cy = top + LAYOUT.wind.h / 2;
  int i;
  for (i = 0; i < n; i++) {
    int secs = local_seconds(i);
    if (secs < 0 || (secs / 3600) % step != step / 2) continue;
    FaceHour hour = s_face.hours[i];
    int knots = hour_knots(&hour);
    if (hour.wind_dir == FACE_NO_DIR || knots < 0) continue;
    draw_barb(ctx, LAYOUT.plot.x + s_col_mid[i], cy, hour.wind_dir, knots, t->wind_barb);
  }
}

// Rain is a bar per hour rising from the baseline; snow is a stack of flakes above any rain.
static void draw_precip(GContext *ctx, const Theme *t) {
  int n = s_face.hour_count;
  int w = LAYOUT.plot.w;
  int base = LAYOUT.precip.y + LAYOUT.precip.h;
  int i;
  fill_rect(ctx, BLEED_X0, base - 1, BLEED_X1 - BLEED_X0, 1, t->grid);
  for (i = 0; i < n; i++) {
    int x = LAYOUT.plot.x + column_x(i, n, w);
    int cw = column_w(i, n, w);
    if (cw >= 4) cw -= 1;
    // A full bar stops two rows short of the lane top, leaving a gap under the wind lane.
    int rain = s_face.hours[i].rain_h;
    if (rain > LAYOUT.precip.h - 2) rain = LAYOUT.precip.h - 2;
    int snow = s_face.hours[i].snow_h;
    if (rain > 0) {
      int rx = x;
      int rw = cw;
#if defined(PBL_ROUND)
      if (i == 0) {
        rw += rx - BLEED_X0;
        rx = BLEED_X0;
      } else if (i == n - 1) {
        rw = BLEED_X1 - rx;
      }
#endif
      fill_rect(ctx, rx, base - rain, rw, rain, t->rain);
    }
    if (snow > 0) {
      int top = base - rain;
      int y;
      for (y = top - 2; y > top - snow - 1 && y >= LAYOUT.precip.y + 2; y -= 3) {
        fill_rect(ctx, x + cw / 2 - 1, y, 2, 2, t->snow);
      }
    }
  }
}

// Faint dotted reference hairline at 32°F / 0°C when the visible range crosses freezing.
static void draw_freezing_line(GContext *ctx, const Theme *t) {
  if (s_face.freeze_y == FACE_NO_FREEZE || s_face.freeze_y >= LAYOUT.plot.h) return;
  int y = LAYOUT.plot.y + s_face.freeze_y;
  int x;
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_color(ctx, t->muted);
  for (x = BLEED_X0; x < BLEED_X1; x += 4) {
    graphics_draw_pixel(ctx, GPoint(x, y));
  }
}

#if !defined(PBL_ROUND)
// Softens the four outer corners of the chart card on rectangular displays.
static void round_chart_corners(GContext *ctx, const Theme *t) {
  int x0 = LAYOUT.plot.x;
  int x1 = LAYOUT.plot.x + LAYOUT.plot.w - 1;
  int y0 = LAYOUT.cloud.y;
  int y1 = LAYOUT.precip.y + LAYOUT.precip.h - 1;
  static const int8_t TRIM[2] = {2, 1};
  int r;
  for (r = 0; r < 2; r++) {
    int w = TRIM[r];
    fill_rect(ctx, x0, y0 + r, w, 1, t->bg);
    fill_rect(ctx, x1 - w + 1, y0 + r, w, 1, t->bg);
    fill_rect(ctx, x0, y1 - r, w, 1, t->bg);
    fill_rect(ctx, x1 - w + 1, y1 - r, w, 1, t->bg);
  }
}
#endif

static void draw_static_chart(GContext *ctx, const Theme *t) {
  draw_night(ctx, t);
  draw_horizon_wash(ctx, t);
  draw_sky(ctx, t);
  draw_fronts(ctx, t);
  draw_freezing_line(ctx, t);
  draw_line(ctx, t);
  if (!s_face.scenic) draw_wind(ctx, t);
  draw_precip(ctx, t);
#if !defined(PBL_ROUND)
  round_chart_corners(ctx, t);
#endif
}

#if !defined(PBL_PLATFORM_APLITE)
static void capture_chart_cache(GContext *ctx, const Theme *t) {
  if (!s_chart_cache) return;
  GBitmap *fb = graphics_capture_frame_buffer(ctx);
  if (!fb) return;
  GRect fb_bounds = gbitmap_get_bounds(fb);
  uint8_t *dst = gbitmap_get_data(s_chart_cache);
  uint16_t dst_stride = gbitmap_get_bytes_per_row(s_chart_cache);
  int row;
#if defined(PBL_BW)
  uint8_t bg_byte = gcolor_equal(t->bg, GColorWhite) ? 0xFF : 0x00;
  int row_bytes = (CHART_W + 7) / 8;
  for (row = 0; row < CHART_H; row++) {
    uint8_t *dst_row = dst + row * dst_stride;
    int sy = CHART_Y + row;
    if (sy < fb_bounds.origin.y || sy >= fb_bounds.origin.y + fb_bounds.size.h) {
      memset(dst_row, bg_byte, (size_t)row_bytes);
      continue;
    }
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, sy);
    memcpy(dst_row, info.data + (CHART_X >> 3), (size_t)row_bytes);
  }
#else
  for (row = 0; row < CHART_H; row++) {
    uint8_t *dst_row = dst + row * dst_stride;
    int sy = CHART_Y + row;
    if (sy < fb_bounds.origin.y || sy >= fb_bounds.origin.y + fb_bounds.size.h) {
      memset(dst_row, t->bg.argb, (size_t)CHART_W);
      continue;
    }
    GBitmapDataRowInfo info = gbitmap_get_data_row_info(fb, sy);
    int x0 = CHART_X;
    int x1 = CHART_X + CHART_W - 1;
    if (x0 < info.min_x) {
      memset(dst_row, t->bg.argb, (size_t)(info.min_x - x0));
      x0 = info.min_x;
    }
    if (x1 > info.max_x) {
      if (info.max_x + 1 < CHART_X + CHART_W) {
        memset(dst_row + (info.max_x + 1 - CHART_X), t->bg.argb,
               (size_t)(CHART_X + CHART_W - (info.max_x + 1)));
      }
      x1 = info.max_x;
    }
    if (x1 >= x0) {
      memcpy(dst_row + (x0 - CHART_X), info.data + x0, (size_t)(x1 - x0 + 1));
    }
  }
#endif
  graphics_release_frame_buffer(ctx, fb);
  s_chart_cache_valid = true;
}
#endif

static __attribute__((noinline)) void draw_chart(GContext *ctx, const Theme *t, time_t now,
                                                 bool cleared) {
  if (s_chart_cache && s_chart_cache_valid) {
    graphics_draw_bitmap_in_rect(ctx, s_chart_cache, GRect(CHART_X, CHART_Y, CHART_W, CHART_H));
  } else {
    if (!cleared) fill_rect(ctx, CHART_X, CHART_Y, CHART_W, CHART_H, t->bg);
    draw_static_chart(ctx, t);
#if !defined(PBL_PLATFORM_APLITE)
    capture_chart_cache(ctx, t);
#endif
  }
  int px = now_px(now);
  if (px >= 0) fade_past(ctx, t, px);
  draw_day_labels(ctx, t);
  draw_hour_labels(ctx, t);
  draw_now(ctx, t, now);
}

static void draw_waiting(GContext *ctx, const Theme *t) {
#if FACE_LARGE_SCREEN
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  int box_h = 44;
  int pad = 12;
#else
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  int box_h = 34;
  int pad = 6;
#endif
  draw_text(ctx, "Waiting for the forecast from your phone", font,
            GRect(LAYOUT.plot.x + pad, LAYOUT.plot.y + (LAYOUT.plot.h - box_h) / 2,
                  LAYOUT.plot.w - 2 * pad, box_h),
            GTextAlignmentCenter, t->muted);
}

// ---- Header ----

static GFont s_time_font;

// Rows of empty space above the digits in each time font's text box.
#if defined(PBL_PLATFORM_EMERY)
#define TIME_TOP_PAD 19
#define TIME_AMPM_PAD 6
#elif defined(PBL_PLATFORM_CHALK)
#define TIME_TOP_PAD 10
#define TIME_AMPM_PAD 4
#else
#define TIME_TOP_PAD 14
#define TIME_AMPM_PAD 6
#endif

void face_init(void) {
#if defined(PBL_PLATFORM_EMERY)
  s_time_font = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_TIME_72));
#elif defined(PBL_PLATFORM_CHALK)
  s_time_font = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_TIME_36));
#else
  s_time_font = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_TIME_48));
#endif
  GFont small = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  s_am_size = text_size("AM", small);
  s_pm_size = text_size("PM", small);
#if !defined(PBL_PLATFORM_APLITE)
  s_chart_cache = gbitmap_create_blank(
      GSize(CHART_W, CHART_H),
      PBL_IF_BW_ELSE(GBitmapFormat1Bit, GBitmapFormat8Bit));
#else
  s_chart_cache = NULL;
#endif
  s_chart_cache_valid = false;
  s_last_24h = clock_is_24h_style();
}

void face_deinit(void) {
  if (s_chart_cache) gbitmap_destroy(s_chart_cache);
  s_chart_cache = NULL;
  s_chart_cache_valid = false;
  if (s_time_font) fonts_unload_custom_font(s_time_font);
  s_time_font = NULL;
}

static __attribute__((noinline)) void draw_time_at(GContext *ctx, const Theme *t, struct tm *local,
                                                   int box_y, bool h24) {
  char hour_str[4];
  char hc_str[5];
  char min_str[4];
  char text[8];
  const char *ampm = NULL;
  GSize am_size = GSizeZero;
  if (h24) {
    snprintf(hour_str, sizeof(hour_str), "%02d", local->tm_hour);
  } else {
    int hour = local->tm_hour % 12;
    if (hour == 0) hour = 12;
    snprintf(hour_str, sizeof(hour_str), "%d", hour);
    if (local->tm_hour < 12) {
      ampm = "AM";
      am_size = s_am_size;
    } else {
      ampm = "PM";
      am_size = s_pm_size;
    }
  }
  snprintf(hc_str, sizeof(hc_str), "%s:", hour_str);
  snprintf(min_str, sizeof(min_str), "%02d", local->tm_min);
  snprintf(text, sizeof(text), "%s:%s", hour_str, min_str);

  GFont time_font = s_time_font ? s_time_font : fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
  GSize time_size = graphics_text_layout_get_content_size(
      text, time_font, GRect(0, 0, 300, 100), GTextOverflowModeWordWrap, GTextAlignmentLeft);
  int gap = ampm ? 3 : 0;
  // Center the digits; AM or PM hangs off to the right without pushing them over, when it fits.
  int x = LAYOUT.time.x + (LAYOUT.time.w - time_size.w) / 2;
  if (ampm && x + time_size.w + gap + am_size.w > LAYOUT.time.x + LAYOUT.time.w) {
    x = LAYOUT.time.x + (LAYOUT.time.w - (time_size.w + gap + am_size.w)) / 2;
  }
  // The font's box has empty space above the digits; the layout's time box is the digits.
  int y = box_y - TIME_TOP_PAD;
#if defined(PBL_COLOR)
  if (s_face.plain_time) {
    draw_text(ctx, text, time_font, GRect(x, y, time_size.w + 4, time_size.h + 4),
              GTextAlignmentLeft, t->text);
  } else {
    // Two-tone time styling: bold hours, accent colon, softer minutes.
    GSize h_size = graphics_text_layout_get_content_size(
        hour_str, time_font, GRect(0, 0, 150, 100), GTextOverflowModeWordWrap, GTextAlignmentLeft);
    GSize hc_size = graphics_text_layout_get_content_size(
        hc_str, time_font, GRect(0, 0, 150, 100), GTextOverflowModeWordWrap, GTextAlignmentLeft);
    draw_text(ctx, hour_str, time_font, GRect(x, y, h_size.w + 4, time_size.h + 4),
              GTextAlignmentLeft, t->text);
    draw_text(ctx, ":", time_font, GRect(x + h_size.w, y, hc_size.w - h_size.w + 4, time_size.h + 4),
              GTextAlignmentLeft, t->accent);
    draw_text(ctx, min_str, time_font,
              GRect(x + hc_size.w, y, time_size.w - hc_size.w + 4, time_size.h + 4),
              GTextAlignmentLeft, t->time_min);
  }
#else
  (void)hc_str;
  draw_text(ctx, text, time_font, GRect(x, y, time_size.w + 4, time_size.h + 4), GTextAlignmentLeft,
            t->text);
#endif
  if (ampm) {
    GFont small = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    draw_text(ctx, ampm, small,
              GRect(x + time_size.w + gap, box_y + LAYOUT.time.h - am_size.h - TIME_AMPM_PAD,
                    am_size.w, am_size.h),
              GTextAlignmentLeft, t->accent);
  }
}

// One line under (or above on round screens) the time: the date and place, dropping the place when
// it does not fit. Shows the current temperature too when the chart is hidden (Quick View) or expired.
static __attribute__((noinline)) void draw_meta_at(GContext *ctx, const Theme *t, struct tm *local,
                                                   time_t now, int box_y, bool force_temp) {
  const char *wday = (local->tm_wday >= 0 && local->tm_wday <= 6) ? WEEKDAYS[local->tm_wday] : "";
#if FACE_LARGE_SCREEN
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
#else
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
#endif
  char date[16];
  char temp[16] = "";
  snprintf(date, sizeof(date), "%s %d", wday, local->tm_mday);
  if (s_face.ok && (force_temp || now_px(now) < 0)) {
    bool stale;
    int deg = temp_now(now, &stale);
    if (deg != FACE_NO_DEG) snprintf(temp, sizeof(temp), "%d\xc2\xb0  \xc2\xb7  ", deg);
  }
  char line[64];
  snprintf(line, sizeof(line), "%s%s  \xc2\xb7  %s", temp, date, s_face.place);
  if (!s_face.ok || !s_face.place[0] || text_size(line, font).w > LAYOUT.meta.w) {
    snprintf(line, sizeof(line), "%s%s", temp, date);
  }
  draw_fitted(ctx, line, font, GRect(LAYOUT.meta.x, box_y, LAYOUT.meta.w, LAYOUT.meta.h),
              GTextAlignmentCenter, t->muted);
}

// ---- Status row ----

static void format_grouped(char *out, int value) {
  char raw[12];
  int n = snprintf(raw, sizeof(raw), "%d", value);
  if (n <= 0) {
    out[0] = 0;
    return;
  }
  int commas = (n - 1) / 3;
  int m = n + commas;
  out[m] = 0;
  int group = 0;
  int j = m - 1;
  int i;
  for (i = n - 1; i >= 0; i--) {
    out[j--] = raw[i];
    group += 1;
    if (group == 3 && i > 0) {
      out[j--] = ',';
      group = 0;
    }
  }
}

static void draw_pixel_mark(GContext *ctx, const int8_t (*pts)[2], int count,
                            int ox, int oy, GColor color) {
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_width(ctx, 1);
  graphics_context_set_stroke_color(ctx, color);
  int i;
  for (i = 0; i < count; i++) {
    graphics_draw_pixel(ctx, GPoint(ox + pts[i][0], oy + pts[i][1]));
  }
}

// A clockwise refresh mark, arrowhead at the upper right. Centered on (4, 4).
static const int8_t UPDATED_MARK[][2] = {
  {3, 1}, {4, 1}, {5, 1},
  {2, 2}, {6, 2}, {7, 2},
  {1, 3}, {7, 3}, {8, 3},
  {1, 4}, {8, 4},
  {1, 5},
  {2, 6}, {7, 6},
  {3, 7}, {4, 7}, {5, 7}, {6, 7}
};

// 5x7 water droplet for humidity, centered on (2, 3).
static const int8_t DROP_MARK[][2] = {
  {2, 0},
  {1, 1}, {3, 1},
  {1, 2}, {3, 2},
  {0, 3}, {4, 3},
  {0, 4}, {4, 4},
  {0, 5}, {4, 5},
  {1, 6}, {2, 6}, {3, 6}
};

// 7x7 sunrise (up arrow over horizon) and sunset (down arrow over horizon), centered on (3, 3).
static const int8_t SUNRISE_MARK[][2] = {
  {3, 0},
  {2, 1}, {3, 1}, {4, 1},
  {1, 2}, {3, 2}, {5, 2},
  {3, 3},
  {3, 4},
  {0, 6}, {1, 6}, {2, 6}, {3, 6}, {4, 6}, {5, 6}, {6, 6}
};

static const int8_t SUNSET_MARK[][2] = {
  {3, 0},
  {3, 1},
  {1, 2}, {3, 2}, {5, 2},
  {2, 3}, {3, 3}, {4, 3},
  {3, 4},
  {0, 6}, {1, 6}, {2, 6}, {3, 6}, {4, 6}, {5, 6}, {6, 6}
};

static void format_clock(char *out, size_t cap, time_t ts) {
  struct tm when = *localtime(&ts);
  if (clock_is_24h_style()) {
    snprintf(out, cap, "%02d:%02d", when.tm_hour, when.tm_min);
  } else {
    int hour = when.tm_hour % 12;
    if (hour == 0) hour = 12;
    snprintf(out, cap, "%d:%02d", hour, when.tm_min);
  }
}

static int feels_now(time_t now) {
  if (!s_face.ok) return FACE_NO_FEELS;
  if (s_face.current_feels != FACE_NO_FEELS && reading_fresh(now)) return s_face.current_feels;
  int i = hour_now(now);
  if (i >= 0) return s_face.hours[i].feels_deg;
  return s_face.current_feels;
}

static int next_sun_index(time_t now) {
  if (!s_face.ok || s_face.sun_count == 0) return -1;
  uint32_t now32 = (uint32_t)now;
  int i;
  for (i = 0; i < s_face.sun_count; i++) {
    if ((s_face.sun_events[i] & ~1u) >= now32) return i;
  }
  return -1;
}

static int read_steps(time_t now) {
#if defined(PBL_HEALTH)
  if (!s_health_checked) {
    time_t start = time_start_of_today();
    time_t end = now;
    if (end <= start) end = start + 1;
    HealthServiceAccessibilityMask mask =
        health_service_metric_accessible(HealthMetricStepCount, start, end);
    s_health_avail = (mask & HealthServiceAccessibilityMaskAvailable) != 0;
    s_health_checked = true;
  }
  if (!s_health_avail) return -1;
  HealthValue steps = health_service_sum_today(HealthMetricStepCount);
  return steps >= 0 ? (int)steps : -1;
#else
  (void)now;
  return -1;
#endif
}

static void draw_slot_updated(GContext *ctx, const Theme *t, Rect box) {
  char text[8];
  const char *shown = "--:--";
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  if (s_face.ok && s_face.fetched_at > 0) {
    format_clock(text, sizeof(text), (time_t)s_face.fetched_at);
    shown = text;
  }
  GSize size = text_size(shown, font);
  int mark_w = 8;
  int gap = 3;
  if (mark_w + gap + size.w > box.w) gap = 1;
  if (mark_w + gap + size.w > box.w) {
    draw_fitted(ctx, shown, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
    return;
  }
  int left = box.x + (box.w - mark_w - gap - size.w) / 2;
  int cy = box.y + box.h / 2;
  draw_pixel_mark(ctx, UPDATED_MARK, (int)ARRAY_LENGTH(UPDATED_MARK), left - 1, cy - 4, t->muted);
  draw_text(ctx, shown, font,
            GRect(left + mark_w + gap, box.y - 1, size.w + 2, box.h + 2),
            GTextAlignmentLeft, t->muted);
}

static void draw_slot_wind(GContext *ctx, const Theme *t, Rect box, time_t now) {
  int i = hour_now(now);
  if (i < 0) return;
  FaceHour hour = s_face.hours[i];
  if (hour.wind_speed == FACE_NO_SPEED) return;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  char text[16];
  snprintf(text, sizeof(text), "%d %s", hour.wind_speed, s_face.metric ? "km/h" : "mph");
  bool arrow = hour.wind_dir != FACE_NO_DIR;
  int arrow_w = arrow ? 14 : 0;
  GSize size = text_size(text, font);
  if (arrow_w + size.w > box.w - 6) {
    snprintf(text, sizeof(text), "%d", hour.wind_speed);
    size = text_size(text, font);
  }
  if (arrow && arrow_w + size.w > box.w) {
    draw_fitted(ctx, text, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
    return;
  }
  int x = box.x + (box.w - arrow_w - size.w) / 2;
  if (arrow) {
    draw_barb(ctx, x + 5, box.y + box.h / 2 + 1, hour.wind_dir, hour_knots(&hour), t->muted);
  }
  draw_text(ctx, text, font,
            GRect(x + arrow_w, box.y - 1, size.w + 2, box.h + 2),
            GTextAlignmentLeft, t->muted);
}

static void draw_slot_steps(GContext *ctx, const Theme *t, Rect box, time_t now) {
  if (s_last_steps == -2) s_last_steps = read_steps(now);
  if (s_last_steps < 0) return;
  char number[16];
  char text[24];
  format_grouped(number, s_last_steps);
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  snprintf(text, sizeof(text), "%s steps", number);
  if (text_size(text, font).w > box.w) snprintf(text, sizeof(text), "%s", number);
  draw_fitted(ctx, text, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
}

static void draw_slot_feels(GContext *ctx, const Theme *t, Rect box, time_t now) {
  int deg = feels_now(now);
  if (deg == FACE_NO_FEELS) return;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  char text[16];
  snprintf(text, sizeof(text), "FL %d\xc2\xb0", deg);
  if (text_size(text, font).w > box.w) snprintf(text, sizeof(text), "%d\xc2\xb0", deg);
  draw_fitted(ctx, text, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
}

static void draw_slot_humidity(GContext *ctx, const Theme *t, Rect box, time_t now) {
  int i = hour_now(now);
  if (i < 0) return;
  uint8_t hum = s_face.hours[i].humidity;
  if (hum == FACE_NO_HUMIDITY) return;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  char text[8];
  snprintf(text, sizeof(text), "%u%%", (unsigned)hum);
  GSize size = text_size(text, font);
  int mark_w = 5;
  int gap = 3;
  if (mark_w + gap + size.w > box.w) gap = 1;
  if (mark_w + gap + size.w > box.w) {
    draw_fitted(ctx, text, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
    return;
  }
  int left = box.x + (box.w - mark_w - gap - size.w) / 2;
  int cy = box.y + box.h / 2;
  draw_pixel_mark(ctx, DROP_MARK, (int)ARRAY_LENGTH(DROP_MARK), left, cy - 3, t->muted);
  draw_text(ctx, text, font,
            GRect(left + mark_w + gap, box.y - 1, size.w + 2, box.h + 2),
            GTextAlignmentLeft, t->muted);
}

static void draw_slot_uv(GContext *ctx, const Theme *t, Rect box, time_t now) {
  int i = hour_now(now);
  if (i < 0) return;
  uint8_t uv = s_face.hours[i].uv;
  if (uv == FACE_NO_UV) return;
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  char text[10];
  snprintf(text, sizeof(text), "UV %u", (unsigned)uv);
  draw_fitted(ctx, text, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
}

static void draw_slot_sun(GContext *ctx, const Theme *t, Rect box, time_t now) {
  int idx = next_sun_index(now);
  if (idx < 0) return;
  uint32_t ev = s_face.sun_events[idx];
  bool is_rise = (ev & 1u) != 0;
  char text[8];
  format_clock(text, sizeof(text), (time_t)(ev & ~1u));
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GSize size = text_size(text, font);
  int mark_w = 7;
  int gap = 3;
  if (mark_w + gap + size.w > box.w) gap = 1;
  if (mark_w + gap + size.w > box.w) {
    draw_fitted(ctx, text, font, GRect(box.x, box.y, box.w, box.h), GTextAlignmentCenter, t->muted);
    return;
  }
  int left = box.x + (box.w - mark_w - gap - size.w) / 2;
  int cy = box.y + box.h / 2;
  if (is_rise) {
    draw_pixel_mark(ctx, SUNRISE_MARK, (int)ARRAY_LENGTH(SUNRISE_MARK), left, cy - 3, t->muted);
  } else {
    draw_pixel_mark(ctx, SUNSET_MARK, (int)ARRAY_LENGTH(SUNSET_MARK), left, cy - 3, t->muted);
  }
  draw_text(ctx, text, font,
            GRect(left + mark_w + gap, box.y - 1, size.w + 2, box.h + 2),
            GTextAlignmentLeft, t->muted);
}

static void draw_top_slot(GContext *ctx, const Theme *t, Rect box, uint8_t slot, time_t now) {
  switch (slot) {
    case SLOT_WIND:
      draw_slot_wind(ctx, t, box, now);
      break;
    case SLOT_UPDATED:
      draw_slot_updated(ctx, t, box);
      break;
    case SLOT_STEPS:
      draw_slot_steps(ctx, t, box, now);
      break;
    case SLOT_FEELS:
      draw_slot_feels(ctx, t, box, now);
      break;
    case SLOT_HUMIDITY:
      draw_slot_humidity(ctx, t, box, now);
      break;
    case SLOT_UV:
      draw_slot_uv(ctx, t, box, now);
      break;
    case SLOT_SUN:
      draw_slot_sun(ctx, t, box, now);
      break;
    default:
      break;
  }
}

#if FACE_LARGE_SCREEN
#define BATTERY_W 17
#define BATTERY_H 9
#define BATTERY_GAP 3
#elif defined(PBL_PLATFORM_CHALK)
#define BATTERY_W 12
#define BATTERY_H 8
#define BATTERY_GAP 2
#else
#define BATTERY_W 13
#define BATTERY_H 9
#define BATTERY_GAP 2
#endif

static void draw_battery(GContext *ctx, const Theme *t) {
  BatteryChargeState charge = battery_state_service_peek();
  s_last_charge_pct = charge.charge_percent;
  s_last_charging = charge.is_charging;
#if defined(PBL_COLOR)
  bool low = charge.charge_percent <= 20 && !charge.is_charging;
  GColor color = low ? GColorRed : t->muted;
  GColor level = charge.is_charging ? GColorIslamicGreen : (low ? GColorRed : t->text);
#else
  GColor color = t->muted;
  GColor level = t->text;
#endif
  char text[8];
  snprintf(text, sizeof(text), "%u%%", (unsigned)charge.charge_percent);
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GSize size = text_size(text, font);
  int gap = BATTERY_GAP;
  int total = BATTERY_W + 2 + gap + size.w;
  if (total > LAYOUT.battery.w) {
    snprintf(text, sizeof(text), "%u", (unsigned)charge.charge_percent);
    size = text_size(text, font);
    total = BATTERY_W + 2 + gap + size.w;
  }
  int x = LAYOUT.battery.x + (LAYOUT.battery.w - total) / 2;
  int y = LAYOUT.battery.y + (LAYOUT.battery.h - BATTERY_H) / 2 + 1;
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_width(ctx, 1);
  graphics_context_set_stroke_color(ctx, color);
  graphics_draw_rect(ctx, GRect(x, y, BATTERY_W, BATTERY_H));
  fill_rect(ctx, x + BATTERY_W, y + 2, 2, BATTERY_H - 4, color);
  int fill = ((BATTERY_W - 4) * charge.charge_percent + 50) / 100;
  if (fill < 1) fill = 1;
  fill_rect(ctx, x + 2, y + 2, fill, BATTERY_H - 4, level);
  draw_text(ctx, text, font,
            GRect(x + BATTERY_W + 2 + gap, LAYOUT.battery.y - 1, size.w, LAYOUT.battery.h),
            GTextAlignmentLeft, color);
}

// Nothing shows while the phone is connected; a Bluetooth rune shows when it is not.
static void draw_bluetooth_at(GContext *ctx, const Theme *t, int x, int y) {
  bool connected = bluetooth_connection_service_peek();
  s_last_bt = connected ? 1 : 0;
  if (connected) return;
  int h = LAYOUT.bt_r + 2;
  graphics_context_set_antialiased(ctx, false);
  graphics_context_set_stroke_width(ctx, 1);
#if defined(PBL_COLOR)
  (void)t;
  graphics_context_set_stroke_color(ctx, GColorRed);
#else
  graphics_context_set_stroke_color(ctx, t->text);
#endif
  graphics_draw_line(ctx, GPoint(x, y - h), GPoint(x, y + h));
  graphics_draw_line(ctx, GPoint(x, y - h), GPoint(x + h / 2 + 1, y - h / 2));
  graphics_draw_line(ctx, GPoint(x + h / 2 + 1, y - h / 2), GPoint(x - h / 2 - 1, y + h / 2));
  graphics_draw_line(ctx, GPoint(x, y + h), GPoint(x + h / 2 + 1, y + h / 2));
  graphics_draw_line(ctx, GPoint(x + h / 2 + 1, y + h / 2), GPoint(x - h / 2 - 1, y - h / 2));
}

bool face_needs_refresh(time_t now, uint32_t grace_sec) {
  if (!s_face.ok) return true;
#if !defined(PBL_PLATFORM_APLITE)
  // Skip overnight Bluetooth wakeups during Quiet Time while the cached forecast covers now.
  if (quiet_time_is_active() && hour_now(now) >= 0) return false;
#endif
  int64_t interval =
      (int64_t)(s_face.refresh_min ? s_face.refresh_min : 60) * 60 + (int64_t)grace_sec;
  int64_t age = (int64_t)now - (int64_t)s_face.fetched_at;
  return age < -600 || age >= interval;
}

static bool slot_uses_hour(uint8_t slot) {
  return slot == SLOT_WIND || slot == SLOT_HUMIDITY || slot == SLOT_UV;
}

static bool slot_needs_tick(uint8_t slot, bool hour_changed, bool feels_changed, bool sun_changed,
                            bool steps_changed) {
  switch (slot) {
    case SLOT_STEPS:
      return steps_changed;
    case SLOT_WIND:
    case SLOT_HUMIDITY:
    case SLOT_UV:
      return hour_changed;
    case SLOT_FEELS:
      return feels_changed;
    case SLOT_SUN:
      return sun_changed;
    default:
      return false;
  }
}

uint8_t face_tick_dirty(time_t now, TimeUnits units_changed) {
  uint8_t mask = FACE_DIRTY_TIME;
  bool h24 = clock_is_24h_style();
  if (h24 != s_last_24h) {
    s_chart_cache_valid = false;
    return FACE_DIRTY_ALL;
  }
  if (units_changed & DAY_UNIT) {
#if defined(PBL_HEALTH)
    s_health_checked = false;
#endif
    mask |= FACE_DIRTY_META;
  }
  bool hour_changed = false;
  bool feels_changed = false;
  bool sun_changed = false;
  if (s_face.ok) {
    int px = now_px(now);
    bool stale = false;
    int deg = temp_now(now, &stale);
    if (px != s_last_now_px || deg != s_last_temp_now || stale != s_last_temp_stale) {
      mask |= FACE_DIRTY_CHART;
      if ((px < 0) != (s_last_now_px < 0)) mask |= FACE_DIRTY_META;
    }
    if (slot_uses_hour(s_top_left) || slot_uses_hour(s_top_center)) {
      hour_changed = hour_now(now) != s_last_hour_now;
    }
    if (s_top_left == SLOT_FEELS || s_top_center == SLOT_FEELS) {
      feels_changed = feels_now(now) != s_last_feels_now;
    }
    if (s_top_left == SLOT_SUN || s_top_center == SLOT_SUN) {
      sun_changed = next_sun_index(now) != s_last_sun_idx;
    }
  }
  bool steps_changed = false;
  if (s_top_left == SLOT_STEPS || s_top_center == SLOT_STEPS) {
    int steps = read_steps(now);
    if (steps != s_last_steps) {
      s_last_steps = steps;
      steps_changed = true;
    }
  }
  if (slot_needs_tick(s_top_left, hour_changed, feels_changed, sun_changed, steps_changed)) {
    mask |= FACE_DIRTY_STEPS;
  }
  if (slot_needs_tick(s_top_center, hour_changed, feels_changed, sun_changed, steps_changed)) {
    mask |= FACE_DIRTY_TOP_CENTER;
  }
  return mask;
}

bool face_battery_changed(BatteryChargeState charge) {
  return charge.charge_percent != s_last_charge_pct || charge.is_charging != s_last_charging;
}

bool face_bluetooth_changed(bool connected) {
  return s_last_bt != (connected ? 1 : 0);
}

void face_invalidate_all(void) {
#if defined(PBL_HEALTH)
  s_health_checked = false;
#endif
  s_last_steps = -2;
  if (clock_is_24h_style() != s_last_24h) s_chart_cache_valid = false;
}

void face_mark_dirty(uint8_t mask) {
  s_dirty |= mask;
}

#if defined(PBL_ROUND)
// Whisper-thin perimeter battery arc around round dials (Gabbro & Chalk) so the composition
// embraces the circular bezel — and frames the full-bleed chart cleanly inside the rim.
static __attribute__((noinline)) void draw_bezel_arc(GContext *ctx, const Theme *t, GRect bounds) {
  BatteryChargeState charge = battery_state_service_peek();
  s_last_charge_pct = charge.charge_percent;
  s_last_charging = charge.is_charging;
  graphics_context_set_antialiased(ctx, true);
  // Mask the outer rim (including outermost equator pixels) to bg so edge-to-edge chart layers
  // never leak outside the bezel ring and keep a crisp 1px breathing gap inside the battery arc.
  graphics_context_set_fill_color(ctx, t->bg);
  graphics_fill_radial(ctx, grect_inset(bounds, GEdgeInsets(-2)), GOvalScaleModeFitCircle, 7, 0,
                       TRIG_MAX_ANGLE);
  GRect ring = grect_inset(bounds, GEdgeInsets(2));
  graphics_context_set_fill_color(ctx, t->bezel_track);
  graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 2, 0, TRIG_MAX_ANGLE);
  bool low = charge.charge_percent <= 20 && !charge.is_charging;
  GColor fill = charge.is_charging ? GColorIslamicGreen : (low ? GColorRed : t->accent);
  int32_t sweep = (TRIG_MAX_ANGLE * (int32_t)charge.charge_percent) / 100;
  if (sweep > 0) {
    graphics_context_set_fill_color(ctx, fill);
    graphics_fill_radial(ctx, ring, GOvalScaleModeFitCircle, 2, 0, sweep);
  }
}
#endif

#if !defined(PBL_PLATFORM_APLITE)
static void draw_quick_view(GContext *ctx, const Theme *t, GRect bounds, GRect area,
                            struct tm *local, time_t now, bool h24) {
  // Always clear the full window (not just the unobstructed area) because the window uses
  // GColorClear for partial repaints; leaving the obstructed region uncleared exposes stale
  // graphics or PebbleOS's initial 0xFF white framebuffer beneath/behind Quick View.
  fill_rect(ctx, bounds.origin.x, bounds.origin.y, bounds.size.w, bounds.size.h, t->bg);
  if (area.size.h <= 0) return;
  draw_top_slot(ctx, t, LAYOUT.steps, s_top_left, now);
  draw_top_slot(ctx, t, LAYOUT.windnow, s_top_center, now);
  draw_battery(ctx, t);
  int top_y = LAYOUT.battery.y + LAYOUT.battery.h + 4;
  int avail_h = (area.origin.y + area.size.h) - top_y;
  int qv_gap = FACE_LARGE_SCREEN ? 8 : 6;
  int block_h = LAYOUT.time.h + qv_gap + LAYOUT.meta.h;
  int time_y = top_y + (avail_h - block_h) / 2;
  if (time_y < top_y) time_y = top_y;
  int meta_y = time_y + LAYOUT.time.h + qv_gap;
  draw_time_at(ctx, t, local, time_y, h24);
  if (meta_y + LAYOUT.meta.h <= area.origin.y + area.size.h + 2) {
    draw_meta_at(ctx, t, local, now, meta_y, true);
  }
#if defined(PBL_ROUND)
  draw_bluetooth_at(ctx, t, LAYOUT.bt_x, LAYOUT.bt_y);
  draw_bezel_arc(ctx, t, bounds);
#else
  draw_bluetooth_at(ctx, t, LAYOUT.bt_x, time_y + LAYOUT.time.h / 2);
#endif
}
#endif

static void record_slot_state(time_t now, uint8_t slot) {
  if (slot_uses_hour(slot)) s_last_hour_now = hour_now(now);
  if (slot == SLOT_FEELS) s_last_feels_now = feels_now(now);
  if (slot == SLOT_SUN) s_last_sun_idx = next_sun_index(now);
}

void face_paint(Layer *layer, GContext *ctx) {
  const Theme *t = current_theme();
  GRect bounds = layer_get_bounds(layer);
  uint8_t dirty = s_dirty;
  s_dirty = 0;
  time_t now = time(NULL);
  struct tm local = *localtime(&now);
  bool h24 = clock_is_24h_style();
  bool style_changed = h24 != s_last_24h;
  if (style_changed) s_chart_cache_valid = false;

#if !defined(PBL_PLATFORM_APLITE)
  GRect unobstructed = layer_get_unobstructed_bounds(layer);
  if (unobstructed.size.h < bounds.size.h) {
    s_quick_view = true;
    draw_quick_view(ctx, t, bounds, unobstructed, &local, now, h24);
    record_slot_state(now, s_top_left);
    record_slot_state(now, s_top_center);
    s_last_24h = h24;
    return;
  }
  bool full = (dirty == 0 || dirty == FACE_DIRTY_ALL || s_quick_view || style_changed);
  s_quick_view = false;
#else
  bool full = (dirty == 0 || dirty == FACE_DIRTY_ALL || style_changed);
#endif
  if (full) {
    dirty = FACE_DIRTY_ALL;
    fill_rect(ctx, bounds.origin.x, bounds.origin.y, bounds.size.w, bounds.size.h, t->bg);
  }
  if (dirty & FACE_DIRTY_CHART) {
    if (s_face.ok) {
      draw_chart(ctx, t, now, full);
    } else {
      if (!full) fill_rect(ctx, CHART_X, CHART_Y, CHART_W, CHART_H, t->bg);
      draw_waiting(ctx, t);
    }
    s_last_now_px = now_px(now);
    s_last_temp_now = temp_now(now, &s_last_temp_stale);
  }
  if (dirty & FACE_DIRTY_TIME) {
    if (!full) fill_rect(ctx, TIME_CLEAR_X, TIME_CLEAR_Y, TIME_CLEAR_W, TIME_CLEAR_H, t->bg);
    draw_time_at(ctx, t, &local, LAYOUT.time.y, h24);
  }
  if (dirty & FACE_DIRTY_META) {
    if (!full) fill_rect(ctx, LAYOUT.meta.x, LAYOUT.meta.y, LAYOUT.meta.w, LAYOUT.meta.h, t->bg);
    draw_meta_at(ctx, t, &local, now, LAYOUT.meta.y, false);
  }
  if ((dirty & FACE_DIRTY_STEPS) && !s_face.scenic) {
    if (!full) {
      fill_rect(ctx, LAYOUT.steps.x, LAYOUT.steps.y - 1, LAYOUT.steps.w, LAYOUT.steps.h + 2, t->bg);
    }
    draw_top_slot(ctx, t, LAYOUT.steps, s_top_left, now);
    record_slot_state(now, s_top_left);
  }
  if (dirty & FACE_DIRTY_BATTERY) {
    if (!s_face.scenic) {
      if (!full) {
        fill_rect(ctx, LAYOUT.battery.x, LAYOUT.battery.y - 1, LAYOUT.battery.w,
                  LAYOUT.battery.h + 2, t->bg);
      }
      draw_battery(ctx, t);
    }
  }
#if defined(PBL_ROUND)
  if (dirty & (FACE_DIRTY_BATTERY | FACE_DIRTY_CHART)) {
    draw_bezel_arc(ctx, t, bounds);
  }
#endif
  if ((dirty & FACE_DIRTY_TOP_CENTER) && !s_face.scenic) {
    if (!full) {
      fill_rect(ctx, LAYOUT.windnow.x, LAYOUT.windnow.y - 1, LAYOUT.windnow.w, LAYOUT.windnow.h + 2,
                t->bg);
    }
    draw_top_slot(ctx, t, LAYOUT.windnow, s_top_center, now);
    record_slot_state(now, s_top_center);
  }
  if (dirty & FACE_DIRTY_BT) {
    int h = LAYOUT.bt_r + 2;
    if (!full) fill_rect(ctx, LAYOUT.bt_x - h, LAYOUT.bt_y - h, 2 * h + 1, 2 * h + 1, t->bg);
    draw_bluetooth_at(ctx, t, LAYOUT.bt_x, LAYOUT.bt_y);
  }
  s_last_24h = h24;
}
