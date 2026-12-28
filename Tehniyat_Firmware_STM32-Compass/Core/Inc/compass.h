/* compass.h - driver for the compass chip built into the STM32F3 Discovery.
 *
 * Chip: LSM303AGR. It holds two sensors that share one I2C bus (PB6, PB7):
 *   magnetometer  (address 0x1E)  measures the magnetic field -> which way is north
 *   accelerometer (address 0x19)  measures gravity            -> which way is up
 * We need both: "up" lets us correct the heading when the boat tilts.
 */
#ifndef COMPASS_H
#define COMPASS_H

#include "main.h"

/* Added to the magnetic heading to get true (map) north, in degrees.
   0 = plain magnetic north. Look up the value for your location later. */
#define DECLINATION_DEG  0.0f

/* Directions used everywhere in this program, as printed on the board:
     X = towards E (LD7),  Y = towards N (LD3, the front),  Z = up */

/* Calibration result: corrected = raw - offset, for each axis */
typedef struct {
    float offset[3];   /* mG */
} CompassCal_t;

typedef struct {
    float mag_raw[3];  /* magnetic field before calibration, mG     */
    float mag[3];      /* the same after calibration, mG            */
    float acc[3];      /* gravity, in g                             */
    float heading;     /* 0..360 deg clockwise, 0 = north           */
} Compass_t;

HAL_StatusTypeDef Compass_Init(I2C_HandleTypeDef *hi2c);
HAL_StatusTypeDef Compass_Read(Compass_t *c, const CompassCal_t *cal);

/* Calibration: Start, then Add for every reading while the board is turned
   and tilted, then Finish. Finish fails if it was not turned enough yet. */
void              Compass_CalStart(void);
void              Compass_CalAdd(const float mag_raw[3]);
HAL_StatusTypeDef Compass_CalFinish(CompassCal_t *cal);

/* Keep the calibration in flash so it survives power off */
uint8_t           Compass_CalLoad(CompassCal_t *cal);   /* 1 = found a saved one */
HAL_StatusTypeDef Compass_CalSave(const CompassCal_t *cal);

#endif
