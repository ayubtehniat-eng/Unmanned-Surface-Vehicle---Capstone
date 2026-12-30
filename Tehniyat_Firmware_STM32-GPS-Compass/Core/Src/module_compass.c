/* I2C done in software, so SCL and SDA can be swapped without rewiring.
   Register values follow the ArduPilot drivers for the same chips. */
#include "main.h"
#include "module_compass.h"

volatile ModuleCompass_t module_compass = { .magic = 0x4D4F4433 };

static uint32_t scl, sda;             /* pin masks on port A */

static void half(void) { for (volatile int i = 0; i < 12; i++) { } }   /* about 6 us */
static void lo(uint32_t p) { GPIOA->BRR = p; }
static void hi(uint32_t p) { GPIOA->BSRR = p; }      /* open drain: lets the line go high */
static int  in(uint32_t p) { return (GPIOA->IDR & p) != 0; }

static void clock_up(void)
{
  hi(scl);
  for (int i = 0; i < 50 && !in(scl); i++) half();   /* the chip may hold the clock */
  half();
}
static void start(void) { hi(sda); clock_up(); lo(sda); half(); lo(scl); half(); }
static void stop(void)  { lo(sda); half(); clock_up(); hi(sda); half(); }

static int put(uint8_t b)             /* returns 1 if the chip answered */
{
  for (int i = 0; i < 8; i++, b <<= 1)
  {
    if (b & 0x80) hi(sda); else lo(sda);
    half(); clock_up(); lo(scl);
  }
  hi(sda); half(); clock_up();
  int ok = !in(sda);
  lo(scl); half();
  return ok;
}
static uint8_t get(int more)
{
  uint8_t b = 0;
  hi(sda);
  for (int i = 0; i < 8; i++) { half(); clock_up(); b = (uint8_t)(b << 1 | in(sda)); lo(scl); }
  if (more) lo(sda); else hi(sda);
  half(); clock_up(); lo(scl); hi(sda); half();
  return b;
}
static int answers(uint8_t a) { start(); int ok = put(a << 1); stop(); return ok; }
static int wr(uint8_t a, uint8_t reg, uint8_t v)
{
  start(); int ok = put(a << 1) && put(reg) && put(v); stop(); return ok;
}
static int rd(uint8_t a, uint8_t reg, uint8_t *b, int n)
{
  start();
  int ok = put(a << 1) && put(reg);
  if (ok) { start(); ok = put(a << 1 | 1); }
  if (ok) for (int i = 0; i < n; i++) b[i] = get(i < n - 1);
  stop();
  return ok;
}

static void pins(uint32_t mode, uint32_t pull)
{
  GPIO_InitTypeDef p = { .Pin = GPIO_PIN_9 | GPIO_PIN_10, .Mode = mode, .Pull = pull,
                         .Speed = GPIO_SPEED_FREQ_LOW };
  HAL_GPIO_Init(GPIOA, &p);
}

/* Identify the chip at this address and start it. Returns the chip number or 0. */
static uint32_t begin(uint8_t a)
{
  uint8_t b[3] = { 0 };
  if (a == 0x1E && rd(a, 0x0A, b, 3) && b[0] == 'H' && b[1] == '4' && b[2] == '3')
    return wr(a, 0x00, 0x18) && wr(a, 0x01, 0x20) && wr(a, 0x02, 0x01) ? 1 : 0;
  if (a == 0x0D && rd(a, 0x00, b, 1) && rd(a, 0x0D, b, 1) && b[0] == 0xFF)
    return wr(a, 0x0B, 0x01) && wr(a, 0x20, 0x40) && wr(a, 0x21, 0x01) && wr(a, 0x09, 0x19) ? 2 : 0;
  if (a >= 0x0C && a <= 0x0F && a != 0x0D && wr(a, 0x0B, 0x01))
  {
    HAL_Delay(10);
    if (rd(a, 0x00, b, 1) && b[0] == 0x10)
      return wr(a, 0x41, 0x24) && wr(a, 0x42, 0xC0) && wr(a, 0x0A, 0x01) ? 3 : 0;
  }
  if (a == 0x2C && rd(a, 0x00, b, 1) && b[0] == 0x80)
    return wr(a, 0x29, 0x06) && wr(a, 0x0A, 0x0B) && wr(a, 0x0B, 0x08) ? 4 : 0;
  return 0;
}

static void search(void)
{
  uint32_t lines = 0, seen = 0, order = 0;

  /* Is anything holding the lines high? A powered module does, through its own resistors. */
  pins(GPIO_MODE_INPUT, GPIO_PULLDOWN);
  HAL_Delay(1);
  if (in(GPIO_PIN_9))  lines |= 1;
  if (in(GPIO_PIN_10)) lines |= 2;
  hi(GPIO_PIN_9 | GPIO_PIN_10);
  pins(GPIO_MODE_OUTPUT_OD, lines == 3 ? GPIO_NOPULL : GPIO_PULLUP);

  module_compass.chip = 0;
  for (uint32_t o = 1; o <= 2 && !module_compass.chip; o++)
  {
    int n = 0;
    uint32_t found = 0;
    scl = o == 1 ? GPIO_PIN_9 : GPIO_PIN_10;
    sda = o == 1 ? GPIO_PIN_10 : GPIO_PIN_9;
    for (int i = 0; i < 9; i++) { lo(scl); half(); clock_up(); }   /* free a stuck chip */
    stop();
    if (!in(sda) || !in(scl)) continue;                            /* line held low */
    for (uint8_t a = 0x08; a < 0x78; a++)
    {
      if (!answers(a)) continue;
      if (n < 4) found |= (uint32_t)a << (8 * n);
      n++;
      uint32_t c = module_compass.chip ? 0 : begin(a);
      if (c) { module_compass.chip = c; module_compass.address = a; }
    }
    if (n && n <= 4) { seen = found; order = o; }
  }
  if (!module_compass.chip && seen) module_compass.chip = 9;
  module_compass.lines = lines;
  module_compass.seen = seen;
  module_compass.order = order;
  module_compass.scans++;
}

static int16_t le(const uint8_t *b) { return (int16_t)(b[1] << 8 | b[0]); }
static int16_t be(const uint8_t *b) { return (int16_t)(b[0] << 8 | b[1]); }

/* Read the values twice and take them only if both agree. For the HMC5883L also read
   its gain just before them and its ID just after: this shows the chip and we are in step.
   (This module's chip returns 0x01 for the first setting, whatever we write, so skip it.) */
static int read_checked(uint32_t chip, uint8_t a, uint8_t reg, uint8_t *b)
{
  uint8_t c[12];
  if (chip == 1)
  {
    if (!rd(a, 0x00, c, 12) || c[1] != 0x20 || c[10] != 'H' || c[11] != '4') return 0;
    for (int i = 0; i < 6; i++) b[i] = c[3 + i];
  }
  else if (!rd(a, reg, b, 6)) return 0;
  if (!rd(a, reg, c, 6)) return 0;
  for (int i = 0; i < 6; i++) if (b[i] != c[i]) return 0;
  return 1;
}

void ModuleCompass_Poll(void)
{
  static uint32_t last_search, last_read, fails;
  uint32_t now = HAL_GetTick(), chip = module_compass.chip;
  uint8_t a = (uint8_t)module_compass.address, b[6];
  float x, y, z, k;
  int ok;

  if (chip == 0 || chip == 9)
  {
    if (module_compass.scans && now - last_search < 2000) return;
    search();
    last_search = HAL_GetTick();
    fails = 0;
    return;
  }
  if (now - last_read < 40) return;           /* 25 readings per second */
  last_read = now;

  /* The HMC5883L measures once each time it is asked, so we never read it while it is
     changing its values. -4096 is its way of saying the field is too strong. */
  if (chip == 1)      { ok = read_checked(chip, a, 0x03, b); wr(a, 0x02, 0x01); x = be(b); z = be(b + 2); y = be(b + 4); k = 1000.0f / 1090; }
  else if (chip == 2) { ok = read_checked(chip, a, 0x00, b); x = le(b); y = le(b + 2); z = le(b + 4); k = 1000.0f / 3000; }
  else if (chip == 3) { ok = read_checked(chip, a, 0x03, b); wr(a, 0x0A, 0x01);
                        x = le(b); y = le(b + 2); z = -le(b + 4); k = 3.0f; }
  else                { ok = read_checked(chip, a, 0x01, b); x = le(b); y = le(b + 2); z = le(b + 4); k = 1000.0f / 3750; }

  if (!ok) { module_compass.rejected++; if (++fails > 10) module_compass.chip = 0; return; }   /* gone: search again */
  fails = 0;
  if (chip == 1 && (x == -4096 || y == -4096 || z == -4096)) return;
  module_compass.mag[0] = x * k;
  module_compass.mag[1] = y * k;
  module_compass.mag[2] = z * k;
  module_compass.count++;
}
