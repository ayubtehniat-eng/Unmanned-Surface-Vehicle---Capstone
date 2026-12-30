/* compass.c - LSM303AGR compass driver. Register values are from the
 * LSM303AGR datasheet (ST DocID027765). */
#include "compass.h"
#include <math.h>
#include <string.h>

#define MAG_ADDR       (0x1E << 1)   /* HAL wants the address shifted left by 1 */
#define ACC_ADDR       (0x19 << 1)
#define AUTO_INC       0x80          /* read several registers in one go */
#define TIMEOUT_MS     10

/* Magnetometer registers */
#define MAG_WHO_AM_I   0x4F          /* always reads 0x40 */
#define MAG_CFG_A      0x60
#define MAG_CFG_B      0x61
#define MAG_CFG_C      0x62
#define MAG_OUT_X_L    0x68
#define MAG_MG_PER_LSB 1.5f

/* Accelerometer registers */
#define ACC_WHO_AM_I   0x0F          /* always reads 0x33 */
#define ACC_CTRL1      0x20
#define ACC_CTRL4      0x23
#define ACC_OUT_X_L    0x28
#define ACC_G_PER_LSB  (0.0039f / 64.0f)   /* 10-bit value in the top bits */

/* The last 2 KB page of the 256 KB flash holds the saved calibration */
#define CAL_PAGE       0x0803F800U
#define CAL_MAGIC      0x434D5033U   /* marks the page as ours; change it to forget old ones */
/* How far (in mG) each axis must sweep before a calibration is accepted.
   Turning flat sweeps X and Y; tilting about 45 degrees each way sweeps Z. */
static const float CAL_MIN_RANGE[3] = { 600.0f, 600.0f, 400.0f };

#define RAD_TO_DEG     57.29578f

static I2C_HandleTypeDef *bus;
static float  cal_min[3], cal_max[3];
static double sum_ata[4][4], sum_atb[4], sum_bb;   /* running totals for the fit */
static int    cal_n;

static HAL_StatusTypeDef write_reg(uint8_t dev, uint8_t reg, uint8_t value)
{
    return HAL_I2C_Mem_Write(bus, dev, reg, I2C_MEMADD_SIZE_8BIT, &value, 1, TIMEOUT_MS);
}

/* Read X, Y, Z: six bytes, low byte first */
static HAL_StatusTypeDef read_xyz(uint8_t dev, uint8_t reg, float scale, float out[3])
{
    uint8_t b[6];
    HAL_StatusTypeDef st = HAL_I2C_Mem_Read(bus, dev, reg | AUTO_INC,
                                            I2C_MEMADD_SIZE_8BIT, b, 6, TIMEOUT_MS);
    if (st != HAL_OK) return st;
    for (int i = 0; i < 3; i++)
        out[i] = (int16_t)((b[2 * i + 1] << 8) | b[2 * i]) * scale;
    return HAL_OK;
}

HAL_StatusTypeDef Compass_Init(I2C_HandleTypeDef *hi2c)
{
    uint8_t mag_id = 0, acc_id = 0;
    bus = hi2c;

    /* Ask both sensors who they are before trusting anything they say */
    HAL_I2C_Mem_Read(bus, MAG_ADDR, MAG_WHO_AM_I, I2C_MEMADD_SIZE_8BIT, &mag_id, 1, TIMEOUT_MS);
    HAL_I2C_Mem_Read(bus, ACC_ADDR, ACC_WHO_AM_I, I2C_MEMADD_SIZE_8BIT, &acc_id, 1, TIMEOUT_MS);
    if (mag_id != 0x40 || acc_id != 0x33) return HAL_ERROR;

    /* Magnetometer: 50 readings/s, continuous, temperature compensation on */
    if (write_reg(MAG_ADDR, MAG_CFG_A, 0x88) != HAL_OK) return HAL_ERROR;
    /* cancel the sensor's own offset, low-pass filter on */
    if (write_reg(MAG_ADDR, MAG_CFG_B, 0x03) != HAL_OK) return HAL_ERROR;
    /* never mix the low byte of one reading with the high byte of the next */
    if (write_reg(MAG_ADDR, MAG_CFG_C, 0x10) != HAL_OK) return HAL_ERROR;

    /* Accelerometer: 100 readings/s, all axes, +/-2 g */
    if (write_reg(ACC_ADDR, ACC_CTRL1, 0x57) != HAL_OK) return HAL_ERROR;
    if (write_reg(ACC_ADDR, ACC_CTRL4, 0x80) != HAL_OK) return HAL_ERROR;

    HAL_Delay(100);   /* time for the first readings */
    return HAL_OK;
}

static float dot(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

/* Heading of the board's front, the side with the red LED LD3.
 * That is our +Y direction.
 *
 * field x up = east  (always flat, whatever the tilt)
 * up x east  = north (also flat)
 * Then measure how much "front" points along each of them. */
static float heading_deg(const float mag[3], const float up[3])
{
    const float front[3] = { 0.0f, 1.0f, 0.0f };
    float east[3], north[3];

    cross(mag, up, east);
    cross(up, east, north);
    /* north comes out longer than east by the length of "up": even it out */
    float up_len = sqrtf(dot(up, up));

    float h = atan2f(dot(front, east) * up_len, dot(front, north)) * RAD_TO_DEG
              + DECLINATION_DEG;
    if (h < 0.0f)    h += 360.0f;
    if (h >= 360.0f) h -= 360.0f;
    return h;
}

HAL_StatusTypeDef Compass_Read(Compass_t *c, const CompassCal_t *cal)
{
    if (read_xyz(MAG_ADDR, MAG_OUT_X_L, MAG_MG_PER_LSB, c->mag_raw) != HAL_OK) return HAL_ERROR;
    if (read_xyz(ACC_ADDR, ACC_OUT_X_L, ACC_G_PER_LSB, c->acc) != HAL_OK) return HAL_ERROR;

    /* On this board both sensors count X towards the printed W. The datasheet
       drawing suggests otherwise; we found it by comparing with a phone at 81
       and 350 degrees and by tilting the board every way. Flip X, so that
       X = E, Y = N, Z = up. */
    c->mag_raw[0] = -c->mag_raw[0];
    c->acc[0]     = -c->acc[0];

    for (int i = 0; i < 3; i++)
        c->mag[i] = c->mag_raw[i] - cal->offset[i];

    c->heading = heading_deg(c->mag, c->acc);
    return HAL_OK;
}

/* ---------------- Calibration ----------------
 * Earth's field has a fixed strength R, so while the board turns, the
 * readings (x, y, z) all lie on a ball of radius R. Metal and magnets on the
 * board shift the centre of that ball away from zero. We find the centre
 * (a, b, c) and subtract it from every reading afterwards.
 *
 * Every reading satisfies  (x-a)^2 + (y-b)^2 + (z-c)^2 = R^2, which is
 *     2x*a + 2y*b + 2z*c + d = x^2 + y^2 + z^2,   d = R^2 - a^2 - b^2 - c^2
 * That is linear in a, b, c, d, so ordinary least squares solves it. */
void Compass_CalStart(void)
{
    for (int i = 0; i < 3; i++) { cal_min[i] = 1e9f; cal_max[i] = -1e9f; }
    memset(sum_ata, 0, sizeof(sum_ata));
    memset(sum_atb, 0, sizeof(sum_atb));
    sum_bb = 0;
    cal_n  = 0;
}

void Compass_CalAdd(const float m[3])
{
    /* in gauss, to keep the totals a sensible size */
    double x = m[0] / 1000.0, y = m[1] / 1000.0, z = m[2] / 1000.0;
    double row[4] = { 2 * x, 2 * y, 2 * z, 1 }, b = x * x + y * y + z * z;

    for (int i = 0; i < 3; i++)
    {
        if (m[i] < cal_min[i]) cal_min[i] = m[i];
        if (m[i] > cal_max[i]) cal_max[i] = m[i];
    }
    for (int i = 0; i < 4; i++)
    {
        for (int j = 0; j < 4; j++) sum_ata[i][j] += row[i] * row[j];
        sum_atb[i] += row[i] * b;
    }
    sum_bb += b * b;
    cal_n++;
}

HAL_StatusTypeDef Compass_CalFinish(CompassCal_t *cal)
{
    double a[4][5], s[4], r2, left, radius, error;

    for (int i = 0; i < 3; i++)
        if (cal_max[i] - cal_min[i] < CAL_MIN_RANGE[i]) return HAL_ERROR;

    /* Solve the 4 equations by elimination */
    for (int i = 0; i < 4; i++)
    {
        for (int j = 0; j < 4; j++) a[i][j] = sum_ata[i][j];
        a[i][4] = sum_atb[i];
    }
    for (int i = 0; i < 4; i++)
    {
        int best = i;
        for (int k = i + 1; k < 4; k++) if (fabs(a[k][i]) > fabs(a[best][i])) best = k;
        if (fabs(a[best][i]) < 1e-9) return HAL_ERROR;
        for (int j = 0; j < 5; j++) { double t = a[i][j]; a[i][j] = a[best][j]; a[best][j] = t; }
        for (int k = 0; k < 4; k++)
        {
            if (k == i) continue;
            double f = a[k][i] / a[i][i];
            for (int j = i; j < 5; j++) a[k][j] -= f * a[i][j];
        }
    }
    for (int i = 0; i < 4; i++) s[i] = a[i][4] / a[i][i];

    /* Believe it only if the ball has a sensible size (Earth's field is 250
       to 650 mG) and the readings sit on it to within 6 % */
    r2 = s[3] + s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
    if (r2 < 0.25 * 0.25 || r2 > 0.65 * 0.65) return HAL_ERROR;
    radius = sqrt(r2);
    left = sum_bb;
    for (int i = 0; i < 4; i++) left -= s[i] * sum_atb[i];
    error = sqrt((left > 0 ? left : 0) / cal_n) / (2 * radius);
    if (error > 0.06 * radius) return HAL_ERROR;

    for (int i = 0; i < 3; i++) cal->offset[i] = (float)(s[i] * 1000.0);
    return HAL_OK;
}

uint8_t Compass_CalLoad(CompassCal_t *cal)
{
    if (*(const uint32_t *)CAL_PAGE != CAL_MAGIC) return 0;
    memcpy(cal, (const void *)(CAL_PAGE + 4), sizeof(*cal));
    return 1;
}

HAL_StatusTypeDef Compass_CalSave(const CompassCal_t *cal)
{
    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_PAGES, .PageAddress = CAL_PAGE, .NbPages = 1
    };
    uint32_t words[sizeof(*cal) / 4], bad_page;
    HAL_StatusTypeDef st;

    memcpy(words, cal, sizeof(*cal));
    HAL_FLASH_Unlock();
    st = HAL_FLASHEx_Erase(&erase, &bad_page);
    for (uint32_t i = 0; st == HAL_OK && i < sizeof(*cal) / 4; i++)
        st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, CAL_PAGE + 4 + 4 * i, words[i]);
    if (st == HAL_OK)   /* the marker goes last, so a half-saved page is ignored */
        st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, CAL_PAGE, CAL_MAGIC);
    HAL_FLASH_Lock();
    return st;
}
