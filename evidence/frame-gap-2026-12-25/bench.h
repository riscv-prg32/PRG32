/* Temporary measurement build: a timed test game in place of the cartridge. */
#define BENCH_FRAMES 100
#define BENCH_SKIP 10
#define BENCH_SCENES 5
static const char *bench_name[BENCH_SCENES] = {
  "redraw", "redraw+own_present", "all_rows", "all_rows+own_present", "one_sprite"};
static int bench_scene, bench_frame;
static int64_t bench_draw_end, bench_last_update;
static uint32_t bench_gap[BENCH_FRAMES], bench_period[BENCH_FRAMES], bench_draw_us[BENCH_FRAMES];
static void bench_stat(const char *what, uint32_t *v) {
  int n = BENCH_FRAMES - BENCH_SKIP; v += BENCH_SKIP; uint64_t sum = 0;
  for (int i = 1; i < n; ++i) { uint32_t x = v[i]; int j = i; while (j > 0 && v[j-1] > x) { v[j] = v[j-1]; --j; } v[j] = x; }
  for (int i = 0; i < n; ++i) sum += v[i];
  printf(" %s mean=%lu p50=%lu p95=%lu max=%lu", what, (unsigned long)(sum / n), (unsigned long)v[n/2], (unsigned long)v[n*95/100], (unsigned long)v[n-1]);
}
static int bench_init(void) { return 0; }
static int bench_update(void) {
  int64_t now = esp_timer_get_time();
  if (bench_frame > 0) { bench_gap[bench_frame-1] = now - bench_draw_end; bench_period[bench_frame-1] = now - bench_last_update; }
  if (bench_frame == BENCH_FRAMES) {
    printf("BENCH %s", bench_name[bench_scene]);
    bench_stat("gap", bench_gap); bench_stat("period", bench_period); bench_stat("draw", bench_draw_us); printf("\n");
    bench_frame = 0; bench_scene = (bench_scene + 1) % BENCH_SCENES;
  }
  bench_last_update = esp_timer_get_time();
  return 0;
}
static int bench_draw(void) {
  int64_t start = esp_timer_get_time();
  int f = bench_frame;
  if (bench_scene < 2) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    for (int i = 0; i < 40; ++i) prg32_gfx_rect(i * 8, (i * 37) % 200, 6, 3, PRG32_COLOR_GREEN);
    prg32_gfx_text8(4, 4, "SCORE 00042", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_rect(20 + f * 2, 90, 16, 16, PRG32_COLOR_RED);
  } else if (bench_scene < 4) {
    for (int y = 0; y < PRG32_GAME_H; ++y) prg32_gfx_rect_indexed(0, y, PRG32_GAME_W, 1, (uint8_t)(y + f));
  } else {
    if (f == 0) prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(18 + f * 2, 90, 16, 16, PRG32_COLOR_BLACK);
    prg32_gfx_rect(20 + f * 2, 90, 16, 16, PRG32_COLOR_RED);
  }
  if (bench_scene == 1 || bench_scene == 3) prg32_gfx_present();
  bench_draw_end = esp_timer_get_time();
  bench_draw_us[f] = bench_draw_end - start;
  bench_frame++;
  return 0;
}
#define prg32_cart_call_init bench_init
#define prg32_cart_call_update bench_update
#define prg32_cart_call_draw bench_draw
#define prg32_cart_is_loaded() 1
#define prg32_cart_generation() 1u
